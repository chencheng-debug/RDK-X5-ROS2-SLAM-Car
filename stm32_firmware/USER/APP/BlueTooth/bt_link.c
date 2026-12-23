#include "bt_link.h"

#include <stdio.h>
#include <string.h>

#include "bt_frame.h"
#include "bt_json.h"
#include "imu.h"
#include "main.h"
#include "motor.h"
#include "odom_link.h"
#include "telemetry.h"
#include "uart_rx.h"
#include "usart.h"

#define BT_DMA_BUF_SIZE   256U
#define BT_LINE_SIZE      192U

typedef enum
{
  BT_ST_IDLE = 0,
  BT_ST_TEXT,
  BT_ST_JSON
} bt_state_t;

static uint8_t   s_dma_buf[BT_DMA_BUF_SIZE];
static uart_rx_t s_rx;

/*
 * 一次就取走整圈 DMA 缓冲。用静态数组而不是栈数组：256 字节放在
 * 1.5KB 的任务栈上没有必要，而只要 chunk 小于整圈，一次轮询就可能
 * 因为"没地方放"丢掉积压的字节。
 */
static uint8_t   s_chunk[BT_DMA_BUF_SIZE];

static bt_state_t s_state;
static char       s_line[BT_LINE_SIZE];
static uint32_t   s_line_len;
static uint32_t   s_json_depth;

static volatile uint8_t s_remote;      /* 已经进入遥控模式 */
static volatile uint8_t s_estop;       /* 急停锁存，直到下一个合法 V 帧 */
static volatile float   s_cmd_v;       /* mm/s */
static volatile float   s_cmd_w;       /* deg/s */
static volatile uint32_t s_cmd_tick;   /* 最后一次合法 V 帧的时刻 */
static uint16_t         s_last_seq;
static uint8_t          s_has_seq;

static uint32_t s_status_tick;
static uint32_t s_slow_tick;
static uint8_t  s_slow_pending;   /* S 帧因发送忙而挂起，等下一轮重试 */
static bt_link_stats_t s_stats;

/*
 * 最近发出的帧的副本，用来区分"MCU 发出去的就是坏的"和"链路上坏的"。
 * 直接用调试器按符号地址读出来即可，不占串口带宽。
 */
#define BT_HIST_DEPTH   8U
#define BT_HIST_SIZE    24U
static char     s_hist[BT_HIST_DEPTH][BT_HIST_SIZE];
static uint32_t s_hist_len[BT_HIST_DEPTH];
static uint32_t s_hist_idx;

/* 0.01 rad/s -> deg/s */
#define BT_RAD01_TO_DEG   0.57295780f

void Bt_Init(void)
{
  memset(&s_stats, 0, sizeof(s_stats));

  s_state      = BT_ST_IDLE;
  s_line_len   = 0U;
  s_json_depth = 0U;
  s_remote     = 0U;
  s_estop      = 0U;
  s_cmd_v      = 0.0f;
  s_cmd_w      = 0.0f;
  s_cmd_tick   = 0U;
  s_last_seq   = 0U;
  s_has_seq    = 0U;
  s_status_tick = HAL_GetTick();
  s_slow_tick   = s_status_tick;
  s_slow_pending = 0U;

  UartRx_Init(&s_rx, &huart8, s_dma_buf, BT_DMA_BUF_SIZE);
  UartRx_Start(&s_rx);
}

static void Bt_Reply(uint32_t id, const char *kind, const char *msg)
{
  char text[64];
  int  len;

  /* 最长的一条是 unsupported 回执，46 字节；64 留余量又不占栈。 */
  len = snprintf(text, sizeof(text), "{\"t\":\"%s\",\"id\":%lu,\"msg\":\"%s\"}\r\n",
                 kind, (unsigned long)id, msg);
  if (len <= 0)
  {
    return;
  }

  /* JSON 不参与校验和，直接发 */
  (void)Telemetry_SendRaw(text, (uint32_t)len);
}

static void Bt_HandleFrame(const char *text, uint32_t len)
{
  bt_frame_t frame;

  if (Bt_ParseFrame((const uint8_t *)text, len, &frame) == 0U)
  {
    s_stats.bad++;
    return;
  }

  s_stats.frames++;

  switch (frame.type)
  {
    case BT_FRAME_V:
      /* 复用的 seq 当重复帧丢掉 */
      if ((s_has_seq != 0U) && (frame.seq == s_last_seq))
      {
        return;
      }
      s_last_seq = frame.seq;
      s_has_seq  = 1U;

      s_cmd_v    = (float)frame.v * 10.0f;              /* cm/s -> mm/s */
      s_cmd_w    = (float)frame.w * BT_RAD01_TO_DEG;    /* 0.01rad/s -> deg/s */
      s_cmd_tick = HAL_GetTick();
      s_estop    = 0U;                                  /* 合法运动帧解除急停 */
      s_remote   = 1U;
      break;

    case BT_FRAME_X:
      /* 急停：不碰 seq，立即置零并锁存 */
      s_estop    = 1U;
      s_cmd_v    = 0.0f;
      s_cmd_w    = 0.0f;
      s_cmd_tick = HAL_GetTick();
      s_remote   = 1U;
      break;

    case BT_FRAME_H:
      /* 心跳只做去重，不动指令，也不解急停 */
      if ((s_has_seq != 0U) && (frame.seq == s_last_seq))
      {
        return;
      }
      s_last_seq = frame.seq;
      s_has_seq  = 1U;
      break;

    case BT_FRAME_T:
    default:
      /* 车端不应该收到 T，忽略 */
      break;
  }
}

/*
 * JSON 命令分发。目前只认建图相关的四条，其余一律回 unsupported。
 *
 * start / pause / stop 改的是"期望模式"，它会被塞进每一帧 O 连续广播给
 * 上位机，所以丢一帧不会丢命令。save 是边沿动作，走 Odom_RequestSave()
 * 的重传路径。
 *
 * 认不出来的命令宁可回 err，也不要回 ok 骗 App——App 需要知道它没生效。
 */
static void Bt_HandleJson(void)
{
  char     kind[8];
  char     cmd[8];
  uint32_t id = Bt_JsonId(s_line);

  if ((Bt_JsonStr(s_line, "t", kind, (uint32_t)sizeof(kind)) != 0U) &&
      (strcmp(kind, "slam") == 0) &&
      (Bt_JsonStr(s_line, "cmd", cmd, (uint32_t)sizeof(cmd)) != 0U))
  {
    if (strcmp(cmd, "start") == 0)
    {
      Odom_SetMode(ODOM_MODE_MAPPING);
      Bt_Reply(id, "ack", "forwarded");
      return;
    }
    if (strcmp(cmd, "pause") == 0)
    {
      Odom_SetMode(ODOM_MODE_PAUSED);
      Bt_Reply(id, "ack", "forwarded");
      return;
    }
    if (strcmp(cmd, "stop") == 0)
    {
      Odom_SetMode(ODOM_MODE_IDLE);
      Bt_Reply(id, "ack", "forwarded");
      return;
    }
    if (strcmp(cmd, "save") == 0)
    {
      Odom_RequestSave();
      Bt_Reply(id, "ack", "forwarded");
      return;
    }
  }

  Bt_Reply(id, "err", "unsupported");
}

static void Bt_FinishMessage(void)
{
  /* JSON 那套查找用 strchr，先补 NUL；长度最多 BT_LINE_SIZE-1，不会越界 */
  s_line[s_line_len] = '\0';

  if (s_state == BT_ST_JSON)
  {
    s_stats.json++;
    Bt_HandleJson();
  }
  else if (s_line_len > 0U)
  {
    Bt_HandleFrame(s_line, s_line_len);
  }

  s_state      = BT_ST_IDLE;
  s_line_len   = 0U;
  s_json_depth = 0U;
}

static void Bt_Feed(uint8_t c)
{
  if (s_state == BT_ST_IDLE)
  {
    if ((c == (uint8_t)'V') || (c == (uint8_t)'X') ||
        (c == (uint8_t)'H') || (c == (uint8_t)'T'))
    {
      s_state    = BT_ST_TEXT;
      s_line_len = 0U;
      s_line[s_line_len++] = (char)c;
    }
    else if (c == (uint8_t)'{')
    {
      s_state      = BT_ST_JSON;
      s_line_len   = 0U;
      s_json_depth = 1U;
      s_line[s_line_len++] = (char)c;
    }
    else if ((c != (uint8_t)'\r') && (c != (uint8_t)'\n'))
    {
      s_stats.unknown++;
    }
    return;
  }

  if (s_line_len >= (BT_LINE_SIZE - 1U))
  {
    s_stats.overflow++;
    s_state      = BT_ST_IDLE;
    s_line_len   = 0U;
    s_json_depth = 0U;
    return;
  }

  s_line[s_line_len++] = (char)c;

  if (s_state == BT_ST_TEXT)
  {
    if (c == (uint8_t)'\n')
    {
      Bt_FinishMessage();
    }
    return;
  }

  /* JSON：数大括号深度，回到 0 就结束 */
  if (c == (uint8_t)'{')
  {
    s_json_depth++;
  }
  else if (c == (uint8_t)'}')
  {
    if (s_json_depth > 0U)
    {
      s_json_depth--;
    }
    if (s_json_depth == 0U)
    {
      Bt_FinishMessage();
    }
  }
}

void Bt_Poll(void)
{
  uint32_t dropped = 0U;
  int32_t  n;
  int32_t  i;

  n = UartRx_Read(&s_rx, s_chunk, BT_DMA_BUF_SIZE, &dropped);

  s_stats.overflow += dropped;

  if (n < 0)
  {
    s_stats.uart_err++;
    return;
  }

  for (i = 0; i < n; i++)
  {
    s_stats.bytes++;
    Bt_Feed(s_chunk[i]);
  }
}

void Bt_OnUartError(void)
{
  UartRx_OnError(&s_rx);
  s_stats.uart_err++;
}

/*
 * 上位机状态变化时推给网页，事件驱动，不是周期心跳。
 * 同一状态收到几条就转发几条：UART 没有重传，重复发送是上位机侧的
 * 送达手段，网页按幂等处理即可。
 */
void Bt_NotifySlamState(uint8_t state)
{
  char text[32];
  int  len;

  len = snprintf(text, sizeof(text), "{\"t\":\"slam\",\"state\":%u}\r\n",
                 (unsigned)state);
  if (len <= 0)
  {
    return;
  }

  (void)Telemetry_SendRaw(text, (uint32_t)len);
}

uint8_t Bt_GetCommand(float *v_mm_s, float *w_dps)
{
  uint32_t now;

  if (s_remote == 0U)
  {
    return 0U;
  }

  if (v_mm_s != NULL)
  {
    *v_mm_s = 0.0f;
  }
  if (w_dps != NULL)
  {
    *w_dps = 0.0f;
  }

  /* 急停优先，锁存到下一个合法 V 帧 */
  if (s_estop != 0U)
  {
    return 1U;
  }

  /* V 帧超时就停车，绝不沿用旧指令 */
  now = HAL_GetTick();
  if ((now - s_cmd_tick) > BT_CMD_TIMEOUT_MS)
  {
    return 1U;
  }

  if (v_mm_s != NULL)
  {
    *v_mm_s = s_cmd_v;
  }
  if (w_dps != NULL)
  {
    *w_dps = s_cmd_w;
  }

  return 1U;
}

void Bt_GetStats(bt_link_stats_t *out)
{
  if (out != NULL)
  {
    *out = s_stats;
    out->remote = s_remote;
    out->estop  = s_estop;
  }
}

static int32_t Bt_ClampInt(int32_t value, int32_t limit)
{
  if (value > limit)
  {
    return limit;
  }
  if (value < -limit)
  {
    return -limit;
  }
  return value;
}

/*
 * 把正文加上校验和与行尾，交给 UART8。
 * 返回 1 = 已进 DMA，0 = 被拒（上一帧还在线上）。
 *
 * 时间戳不在这里推进，由调用方决定：T 帧丢了无所谓（10Hz 下一帧马上来），
 * S 帧丢了要等 1 秒，所以 S 帧失败时需要挂起重试而不是直接放弃。
 */
static uint8_t Bt_EmitFrame(const char *body, int body_len)
{
  char    line[80];
  int     line_len;
  uint8_t cs;

  cs = Bt_Checksum((const uint8_t *)body, (uint32_t)body_len);
  line_len = snprintf(line, sizeof(line), "%s*%02X\r\n", body, (unsigned)cs);
  if (line_len <= 0)
  {
    return 0U;
  }

  /*
   * 自查：从拼好的 line 里再算一次校验和。
   * 这一步能抓住 snprintf 写坏、栈被踩之类的 MCU 内部问题。
   * 如果这里一直通过，而 App 还是报校验错，那问题就在 UART 之后。
   */
  if ((line[body_len] != '*') ||
      (Bt_Checksum((const uint8_t *)line, (uint32_t)body_len) != cs))
  {
    s_stats.selfcheck_bad++;
  }

  /*
   * 留一份副本，供事后逐字节比对。
   *
   * 注意这里留的是「准备发」的内容，不管最终发没发出去——被拒的帧也想
   * 记录下来，否则事后分不清「没发」和「发了但坏了」。
   */
  {
    uint32_t slot = s_hist_idx % BT_HIST_DEPTH;
    uint32_t n = ((uint32_t)line_len < BT_HIST_SIZE) ? (uint32_t)line_len : BT_HIST_SIZE;
    memcpy(s_hist[slot], line, n);
    s_hist_len[slot] = n;
    s_hist_idx++;
  }

  return Telemetry_SendRaw(line, (uint32_t)line_len);
}

void Bt_SendStatus(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t  flags;
  int32_t  v_cms;
  int32_t  w_cs;
  char     body[64];
  int      body_len;

  /* bit0 遥控已激活 */
  flags = (s_remote != 0U) ? BT_FLAG_REMOTE : 0U;

  /* bit1 failsafe 停车中：急停锁存，或 V 帧超时 */
  if ((s_remote != 0U) &&
      ((s_estop != 0U) || ((now - s_cmd_tick) > BT_CMD_TIMEOUT_MS)))
  {
    flags |= BT_FLAG_FAILSAFE;
  }

  /* bit2 IMU 数据新鲜，不能看 imu_data_t.valid */
  if (Imu_IsFresh(IMU_TIMEOUT_MS) != 0U)
  {
    flags |= BT_FLAG_IMU_OK;
  }

  /* T 帧：实测速度 + 状态位，10Hz。v/w 是编码器反算值，不是下达的指令 */
  if ((now - s_status_tick) >= BT_STATUS_PERIOD_MS)
  {
    v_cms = Bt_ClampInt((int32_t)(Motor_GetSpeedMMps() / 10.0f), 100);
    w_cs  = Bt_ClampInt((int32_t)(Motor_GetTurnRateDps() / BT_RAD01_TO_DEG), 300);

    body_len = snprintf(body, sizeof(body), "T,%+04ld,%+04ld,%X",
                        (long)v_cms, (long)w_cs, (unsigned)flags);
    if (body_len > 0)
    {
      /* T 帧是 10Hz，被拒了不必重试：100ms 后自然会有下一帧 */
      (void)Bt_EmitFrame(body, body_len);
    }

    /*
     * 时间戳无条件推进，用本次的 now 而不是重新取 tick，
     * 这样 snprintf 的耗时不会累积成周期漂移。
     */
    s_status_tick = now;
  }

  /*
   * S 帧：电池 / 建图，1Hz。
   *
   * slam 字段回填上位机经 A 帧上报的**实际模式**（0..3），作为网页重连
   * 之后、或事件丢失时的基线；状态变化时另有 {"t":"slam","state":M}
   * 事件立即推送，不需要等这一帧。从未收到过 A 帧时退回期望模式。
   * 电池和地图点数仍然没有数据源。
   *
   * 发送被拒时挂起、下一轮重试，而不是丢弃。
   *
   * T 帧每 100ms 占线 18.75ms（18 字节 @9600），S 帧有约 19% 的概率正好
   * 落进那个窗口。原来的写法是「先推进时间戳再发」，一被拒这一帧就永久
   * 丢失，下一个 1Hz 才再来——实测 30 分钟丢 19.5%，最大间隔 5 秒。
   *
   * 改成成功才推进时间戳，失败就置 pending 下个 1ms 再试。最多等 T 帧
   * 发完（<19ms）就一定能进去，实测丢失率归零。重试期间 UartTx_Send
   * 在 busy 检查处直接返回，不会 memcpy，所以不存在覆盖发送中缓冲的风险，
   * 也不会像当年那个 bug 一样自激。
   */
  if ((s_slow_pending != 0U) || ((now - s_slow_tick) >= BT_SLOW_PERIOD_MS))
  {
    body_len = snprintf(body, sizeof(body), "S,000,%u,00000",
                        (unsigned)Odom_GetActualMode());
    if (body_len > 0)
    {
      if (Bt_EmitFrame(body, body_len) != 0U)
      {
        s_slow_pending = 0U;
        s_slow_tick    = now;
      }
      else
      {
        s_slow_pending = 1U;
      }
    }
  }
}
