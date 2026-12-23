#ifndef BT_LINK_H_INCLUDED
#define BT_LINK_H_INCLUDED

#include <stdint.h>

/*
 * 蓝牙链路层：UART8 (PE1=TX, PE0=RX) 收发 + 分帧 + 分发。
 *
 * 只做 I/O 和状态管理，解析交给 bt_frame.c，两边分开便于测试。
 *
 * 一旦收到第一帧合法 V 或 X，就永久进入遥控模式，直到复位。
 * 这样做是为了绝不回落到编译期的 DRIVE_SPEED_MMPS：
 * 蓝牙断线时宁可停车，也不能让车自己按一个固定速度冲出去。
 */

/* V 帧超时，超过这个时间没有新的 V 帧就停车，ms */
#define BT_CMD_TIMEOUT_MS   300U

/*
 * 回传帧周期。
 *
 *   T 帧 10Hz  —— 实测速度 + flags。掉线后 App 最多 100ms 就知道，
 *                 而 1Hz 要等 1 秒，太慢。
 *   S 帧 1Hz   —— 电池 / 建图状态，变化本来就慢。
 *
 * 两帧都是 18 字节，都在单个 BLE 通知（20 字节）以内，各留 2 字节余量。
 */
#define BT_STATUS_PERIOD_MS 100U
#define BT_SLOW_PERIOD_MS   1000U

/*
 * T 帧里的 flags，单个十六进制位，App 按位与判断。
 *
 *   bit0 遥控已激活       —— 到底进没进遥控
 *   bit1 failsafe 停车中  —— 车自己停的，不是你没推杆
 *   bit2 IMU 数据新鲜     —— 航向乱飘是不是因为 IMU 掉线
 *
 * 注意 bit2 用的是 Imu_IsFresh()，不是 imu_data_t.valid。后者一旦置 1
 * 永不清零，IMU 拔掉后仍然是 1，会给出"一切正常"的假象。
 */
#define BT_FLAG_REMOTE      0x1U
#define BT_FLAG_FAILSAFE    0x2U
#define BT_FLAG_IMU_OK      0x4U

typedef struct
{
  uint32_t bytes;      /* 收到的字节总数 */
  uint32_t frames;     /* 解析成功的帧数 */
  uint32_t bad;        /* 解析失败的帧数 */
  uint32_t json;       /* 收到的 JSON 帧数 */
  uint32_t unknown;    /* 无法识别的起始字节数 */
  uint32_t overflow;   /* 超长被丢弃的次数 */
  uint32_t uart_err;   /* UART 错误次数，>0 说明链路不稳 */
  uint32_t selfcheck_bad; /* 自己发出的帧自查失败次数，正常必须为 0 */
  uint8_t  remote;     /* 已进入遥控模式 */
  uint8_t  estop;      /* 急停锁存中 */
} bt_link_stats_t;

void Bt_Init(void);

/* 取走 DMA 里的新数据并处理，建议 1~10ms 调用一次 */
void Bt_Poll(void);

/* 按 BT_STATUS_PERIOD_MS 发 T 帧，按 BT_SLOW_PERIOD_MS 发 S 帧 */
void Bt_SendStatus(void);

/*
 * 读取电机指令。单位已经换算成 mm/s 和 deg/s。
 *
 * 返回 0：从未进入遥控模式，调用方应该走本地航向环。
 * 返回 1：遥控接管。此时输出可能是 (0,0)——急停或超时，也必须照做。
 */
uint8_t Bt_GetCommand(float *v_mm_s, float *w_dps);

/* UART 出错时由 HAL_UART_ErrorCallback 调用（中断上下文），只置标志。 */
void Bt_OnUartError(void);

/*
 * 由 odom_link 在解析出合法 A 帧后调用（任务上下文），把上位机的实际
 * 建图状态推给网页。非阻塞：底层是 UART8 的 DMA 发送队列。
 */
void Bt_NotifySlamState(uint8_t state);

void Bt_GetStats(bt_link_stats_t *out);

#endif
