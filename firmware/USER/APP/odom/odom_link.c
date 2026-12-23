#include "odom_link.h"

#include <stdio.h>
#include <string.h>

#include "bt_frame.h"
#include "bt_link.h"
#include "chassis.h"
#include "imu.h"
#include "main.h"
#include "uart_rx.h"
#include "uart_tx.h"
#include "usart.h"

/*
 * O 帧最长 72 字节，96 给到 24 字节余量，同时卡住缓冲区越界。
 *
 * 队列深度保持 2（实际可用 1 槽）＝ 和改前的单槽行为完全一致，不引入新变化。
 * UART7 是 115200，O 帧 47 字节只占线 4.08ms / 20ms 周期，M 命令重传本来
 * 就靠 Odom_Update() 里"发不出去下一轮再试"自洽，没有积压需求。
 * 这次加队列是为了 UART8（蓝牙 9600），不顺手改这边的时序。
 */
#define ODOM_TX_SIZE   96U
#define ODOM_TX_QUEUE  2U

/*
 * UART7 接收。A 帧本身只有 8 字节，128 是整圈 DMA 缓冲：UartRx_Read
 * 容量不足时会消费掉多余字节，所以轮询的暂存必须和它一样大。
 */
#define ODOM_RX_BUF_SIZE  128U
#define ODOM_LINE_SIZE    32U

/* 保存命令的重传：发 3 次，间隔 100ms，三次用同一个 seq 供上位机去重。 */
#define ODOM_SAVE_RETRY_MS  100U
#define ODOM_SAVE_REPEAT    3U

static char      s_tx_store[ODOM_TX_QUEUE][ODOM_TX_SIZE];
static uart_tx_t s_tx;
static uint32_t  s_seq;
static uint32_t  s_last_tick;

static uint8_t   s_mode;        /* 期望的建图模式，每帧 O 广播 */
static uint32_t  s_cmd_seq;     /* M 帧的序号，每个新命令加一 */

/*
 * 保存帧预先拼好放在这里，重传时原样再发一遍。
 * 不能每次重传重新拼——那样 seq 会变，上位机就认不出是重复命令，
 * 会把地图连写三次。
 */
static char     s_save_line[24];
static uint32_t s_save_len;
static uint8_t  s_save_repeat;  /* 还剩几次没发出去 */
static uint8_t  s_save_due;     /* 立刻发一次 */
static uint32_t s_save_tick;

static uint8_t    s_rx_buf[ODOM_RX_BUF_SIZE];
static uart_rx_t  s_rx;
static uint8_t    s_chunk[ODOM_RX_BUF_SIZE];
static char       s_line[ODOM_LINE_SIZE];
static uint32_t   s_line_len;
static uint8_t    s_skip_line;   /* 超长行丢弃中，等下一个 '\n' 重新同步 */

static uint8_t  s_actual_mode;   /* 最近一帧 A 帧上报的实际模式 */
static uint8_t  s_ack_seen;      /* 上电后收到过合法 A 帧 */

/* 只给调试器看，不上报 */
static uint32_t s_rx_bytes;
static uint32_t s_rx_err;
static uint32_t s_ack_ok;
static uint32_t s_ack_bad;
static uint32_t s_ack_overflow;

/* 度 -> 毫度，四舍五入。负值先取整再减，避免 -0.4 变成 0。 */
static int32_t Odom_Milli(float value)
{
  float scaled = value * 1000.0f;

  return (int32_t)((scaled >= 0.0f) ? (scaled + 0.5f) : (scaled - 0.5f));
}

void Odom_Init(void)
{
  UartTx_Init(&s_tx, &s_tx_store[0][0], ODOM_TX_SIZE, ODOM_TX_QUEUE);

  s_seq       = 0U;
  s_last_tick = HAL_GetTick();

  /* 上电必须回到空闲，绝不能沿用上次保存下来的模式 */
  s_mode    = ODOM_MODE_IDLE;
  s_cmd_seq = 0U;

  s_save_len    = 0U;
  s_save_repeat = 0U;
  s_save_due    = 0U;
  s_save_tick   = 0U;

  s_actual_mode  = ODOM_ACT_STOPPED;
  s_ack_seen     = 0U;
  s_line_len     = 0U;
  s_skip_line    = 0U;
  s_rx_bytes     = 0U;
  s_rx_err       = 0U;
  s_ack_ok       = 0U;
  s_ack_bad      = 0U;
  s_ack_overflow = 0U;

  UartRx_Init(&s_rx, &huart7, s_rx_buf, ODOM_RX_BUF_SIZE);
  UartRx_Start(&s_rx);
}

void Odom_SetMode(uint8_t mode)
{
  s_mode = mode;
}

uint8_t Odom_GetMode(void)
{
  return s_mode;
}

uint8_t Odom_GetActualMode(void)
{
  return (s_ack_seen != 0U) ? s_actual_mode : s_mode;
}

void Odom_RequestSave(void)
{
  char body[16];
  int  body_len;
  int  line_len;

  body_len = snprintf(body, sizeof(body), "M,%lu,3", (unsigned long)s_cmd_seq);
  if ((body_len <= 0) || ((uint32_t)body_len >= sizeof(body)))
  {
    return;
  }

  line_len = snprintf(s_save_line, sizeof(s_save_line), "%s*%02X\r\n", body,
                      (unsigned)Bt_Checksum((const uint8_t *)body, (uint32_t)body_len));
  if ((line_len <= 0) || ((uint32_t)line_len >= sizeof(s_save_line)))
  {
    return;
  }

  /* seq 在**拼帧时**加一，重传复用同一串字节，上位机才能按 seq 去重 */
  s_save_len = (uint32_t)line_len;
  s_cmd_seq++;

  s_save_repeat = ODOM_SAVE_REPEAT;
  s_save_due    = 1U;
}

static uint8_t Odom_HexDigit(char c)
{
  if ((c >= '0') && (c <= '9'))
  {
    return (uint8_t)(c - '0');
  }
  if ((c >= 'A') && (c <= 'F'))
  {
    return (uint8_t)(c - 'A' + 10);
  }
  return 0xFFU;
}

/*
 * 上位机回执，只认 A,<actual_mode>*<CS> 这一种形状。
 * 长度、位置、数值范围、校验和任何一项不符都整行丢弃。
 */
static void Odom_ParseLine(void)
{
  uint32_t len = s_line_len;
  uint8_t  mode;
  uint8_t  hi;
  uint8_t  lo;

  if ((len > 0U) && (s_line[len - 1U] == '\r'))
  {
    len--;
  }

  if ((len == 0U) || (s_line[0] != 'A'))
  {
    return;
  }

  if ((len != 6U) || (s_line[1] != ',') || (s_line[3] != '*'))
  {
    s_ack_bad++;
    return;
  }

  mode = (uint8_t)(s_line[2] - '0');
  hi   = Odom_HexDigit(s_line[4]);
  lo   = Odom_HexDigit(s_line[5]);

  if ((mode > ODOM_ACT_SAVED) || (hi > 0x0FU) || (lo > 0x0FU))
  {
    s_ack_bad++;
    return;
  }

  if ((uint8_t)((hi << 4U) | lo) != Bt_Checksum((const uint8_t *)s_line, 3U))
  {
    s_ack_bad++;
    return;
  }

  /*
   * 保存成功后上位机已经停下建图，期望模式必须跟着回 0；
   * 否则 50Hz 的 O 帧会继续命令它建图，把它重新拉起来。
   */
  if (mode == ODOM_ACT_SAVED)
  {
    s_mode = ODOM_MODE_IDLE;
  }

  s_actual_mode = mode;
  s_ack_seen    = 1U;
  s_ack_ok++;

  Bt_NotifySlamState(mode);
}

static void Odom_Feed(uint8_t c)
{
  /* 超长行的剩余部分一直丢到 '\n'，不能让它和下一帧拼成合法行 */
  if (s_skip_line != 0U)
  {
    if (c == (uint8_t)'\n')
    {
      s_skip_line = 0U;
    }
    return;
  }

  if (c == (uint8_t)'\n')
  {
    Odom_ParseLine();
    s_line_len = 0U;
    return;
  }

  if (s_line_len >= (ODOM_LINE_SIZE - 1U))
  {
    s_ack_overflow++;
    s_line_len  = 0U;
    s_skip_line = 1U;
    return;
  }

  s_line[s_line_len++] = (char)c;
}

void Odom_OnTxCplt(void)
{
  UartTx_OnTxCplt(&s_tx);
}

void Odom_OnUartError(void)
{
  UartTx_OnError(&s_tx, &huart7);
  UartRx_OnError(&s_rx);
}

void Odom_Poll(void)
{
  uint32_t dropped = 0U;
  int32_t  n;
  int32_t  i;

  n = UartRx_Read(&s_rx, s_chunk, ODOM_RX_BUF_SIZE, &dropped);
  if (n > 0)
  {
    s_rx_bytes += (uint32_t)n;
    for (i = 0; i < n; i++)
    {
      Odom_Feed(s_chunk[i]);
    }
  }
  else if (n < 0)
  {
    s_rx_err++;
  }
  s_rx_err += dropped;

  UartTx_Poll(&s_tx, &huart7);
}

void Odom_Update(void)
{
  uint32_t now = HAL_GetTick();

  /*
   * 保存命令优先于 O 帧。
   *
   * 它是不可重放的一次性动作，而 O 帧下一个 20ms 还会再来。撞车时让命令
   * 先占住 TX，这一拍的 O 帧自然被丢——反正靠累计计数，少一帧不影响定位。
   *
   * 发送被拒（上一帧还在线上）时什么都不改，下一次 1ms 调用立刻重试，
   * 所以最终一定会发出去，不会像"发一次算完"那样丢命令。
   */
  if ((s_save_repeat > 0U) &&
      ((s_save_due != 0U) || ((now - s_save_tick) >= ODOM_SAVE_RETRY_MS)))
  {
    if (UartTx_Send(&s_tx, &huart7, s_save_line, s_save_len) != 0U)
    {
      s_save_repeat--;
      s_save_due  = 0U;
      s_save_tick = now;
    }
  }

  if ((now - s_last_tick) < ODOM_PERIOD_MS)
  {
    return;
  }

  /*
   * 时间戳无条件推进。发不出去就丢这一帧，节奏保持稳定，
   * 否则一次被拒会让下一轮立刻重试，把 DMA 状态机搅乱。
   */
  s_last_tick = now;

  chassis_snapshot_t snap;
  bt_link_stats_t    bt;
  char               line[ODOM_TX_SIZE];
  float              yaw;
  float              gz;
  uint8_t            flags = 0U;
  int                body_len;
  int                tail_len;
  uint8_t            cs;

  Chassis_GetSnapshot(&snap);
  Imu_GetAttitude(&yaw, &gz);
  Bt_GetStats(&bt);

  if ((now - snap.tick) <= ODOM_ENC_TIMEOUT_MS)
  {
    flags |= ODOM_FLAG_ENC_OK;
  }
  if (Imu_IsFresh(IMU_TIMEOUT_MS) != 0U)
  {
    flags |= ODOM_FLAG_IMU_OK;
  }
  if (bt.estop != 0U)
  {
    flags |= ODOM_FLAG_ESTOP;
  }
  if (bt.remote != 0U)
  {
    flags |= ODOM_FLAG_REMOTE;
  }

  /*
   * seq 每帧都加一，不管发没发出去。被丢掉的那一帧在上位机眼里是个
   * 跳号，正好用来统计实际丢帧率；计数是累计值，丢帧不影响距离。
   */
  uint32_t seq = s_seq++;

  body_len = snprintf(line, sizeof(line), "O,%lu,%ld,%ld,%ld,%ld,%lu,%X,%u",
                      (unsigned long)seq,
                      (long)snap.count_l,
                      (long)snap.count_r,
                      (long)Odom_Milli(yaw),
                      (long)Odom_Milli(gz),
                      (unsigned long)snap.tick,
                      (unsigned)flags,
                      (unsigned)s_mode);
  if ((body_len <= 0) || ((uint32_t)body_len >= sizeof(line)))
  {
    return;
  }

  cs = Bt_Checksum((const uint8_t *)line, (uint32_t)body_len);

  tail_len = snprintf(&line[body_len], sizeof(line) - (uint32_t)body_len,
                      "*%02X\r\n", (unsigned)cs);
  if ((tail_len <= 0) || ((uint32_t)(body_len + tail_len) >= sizeof(line)))
  {
    return;
  }

  (void)UartTx_Send(&s_tx, &huart7, line, (uint32_t)(body_len + tail_len));
}
