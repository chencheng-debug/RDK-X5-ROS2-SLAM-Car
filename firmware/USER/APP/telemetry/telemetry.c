#include "telemetry.h"

#include <stdio.h>

#include "main.h"
#include "tuning.h"
#include "uart_tx.h"
#include "usart.h"
#include "bt_link.h"
#include "odom_link.h"

#if TELEM_TEXT_ENABLE
#include "chassis.h"
#include "heading.h"
#include "imu.h"
#include "motor.h"
#endif

#define TELEM_LINE_SIZE   512U

/*
 * UART8 发送队列的槽数（必须是 2 的幂）。
 *
 * 实际能排 TELEM_TX_QUEUE-1 帧。取 8 是因为最坏情况下会同时积压：
 * 一条 JSON 回执（37~40 字节，占线 38~42ms）、一帧 T、一帧 S，
 * 再留几格吸收连发指令。8 槽 × 96 字节 = 768 字节 RAM，代价可接受。
 */
#define TELEM_TX_QUEUE    8U

/*
 * 每个槽的字节数。
 *
 * 协议帧最长 40 字节（err 回执），96 字节留了一倍余量。只有打开调试文本
 * 时才需要放宽到 512——那时一帧文本有好几行。
 */
#if TELEM_TEXT_ENABLE
#define TELEM_TX_SIZE     TELEM_LINE_SIZE
#else
#define TELEM_TX_SIZE     96U
#endif

#if TELEM_TEXT_ENABLE
static char     s_line[TELEM_LINE_SIZE];
static uint32_t s_last_tick;
#endif

/* UART8 发送队列，每槽 TELEM_TX_SIZE 字节，由 uart_tx 管理环形索引 */
static char      s_tx_store[TELEM_TX_QUEUE][TELEM_TX_SIZE];
static uart_tx_t s_tx;

void Telemetry_Init(void)
{
  UartTx_Init(&s_tx, &s_tx_store[0][0], TELEM_TX_SIZE, TELEM_TX_QUEUE);
#if TELEM_TEXT_ENABLE
  s_last_tick = HAL_GetTick();
#endif
}

void Telemetry_Poll(void)
{
  UartTx_Poll(&s_tx, &huart8);
}

/*
 * HAL 的收发回调是全局单例，只能在这一处定义。
 * UART8 = 蓝牙链路，UART7 = 上位机定位链路。
 */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == UART8)
  {
    UartTx_OnTxCplt(&s_tx);
  }
  else if (huart->Instance == UART7)
  {
    Odom_OnTxCplt();
  }
}

/*
 * 没有这个回调，一次 TX DMA 出错就会让发送锁永远停在 1，
 * 之后所有发送都被拒绝，表现为车端彻底失联。
 * RX 出错时 HAL 还会偷偷中止接收 DMA，所以要让链路层重启它。
 */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == UART8)
  {
    UartTx_OnError(&s_tx, huart);
    Bt_OnUartError();
  }
  else if (huart->Instance == UART7)
  {
    Odom_OnUartError();
  }
}

uint8_t Telemetry_SendRaw(const char *text, uint32_t len)
{
  return UartTx_Send(&s_tx, &huart8, text, len);
}

void Telemetry_Update(void)
{
#if TELEM_TEXT_ENABLE
  uint32_t now = HAL_GetTick();

  if ((now - s_last_tick) < TELEM_PERIOD_MS)
  {
    return;
  }
  s_last_tick = now;

  imu_data_t  data;
  imu_stats_t stats;
  bt_link_stats_t bt;

  Imu_GetData(&data);
  Imu_GetStats(&stats);
  Bt_GetStats(&bt);

  float left_rpm  = Chassis_GetRpm(CHASSIS_WHEEL_LEFT);
  float right_rpm = Chassis_GetRpm(CHASSIS_WHEEL_RIGHT);

  /* rpm -> mm/s, wheel circumference = pi * diameter */
  float left_mm_s  = left_rpm  / 60.0f * 3.14159265f * CHASSIS_WHEEL_DIAMETER_MM;
  float right_mm_s = right_rpm / 60.0f * 3.14159265f * CHASSIS_WHEEL_DIAMETER_MM;

  int len = snprintf(s_line, sizeof(s_line),
                     "IMU ok=%u r=%7.2f p=%7.2f y=%7.2f | gyro %7.2f %7.2f %7.2f | "
                     "frames=%lu lrc=%lu tail=%lu sync=%lu ovf=%lu\r\n"
                     "ENC L=%ld %7.2f rpm %7.1f mm/s d=%4d | R=%ld %7.2f rpm %7.1f mm/s d=%4d\r\n"
                     "CAR v=%7.1f mm/s w=%7.1f deg/s | Hdg %7.2f err %7.2f tgt %7.2f\r\n"
                     "BT act=%u es=%u b=%lu f=%lu bad=%lu js=%lu unk=%lu ovf=%lu ue=%lu sc=%lu\r\n",
                     (unsigned)data.valid,
                     (double)data.euler[0], (double)data.euler[1], (double)data.euler[2],
                     (double)data.gyro[0], (double)data.gyro[1], (double)data.gyro[2],
                     (unsigned long)stats.frames, (unsigned long)stats.lrc_errors,
                     (unsigned long)stats.tail_errors, (unsigned long)stats.sync_drops,
                     (unsigned long)stats.overflow,
                     (long)Chassis_GetCount(CHASSIS_WHEEL_LEFT),
                     (double)left_rpm, (double)left_mm_s,
                     (int)Chassis_GetDuty(CHASSIS_WHEEL_LEFT),
                     (long)Chassis_GetCount(CHASSIS_WHEEL_RIGHT),
                     (double)right_rpm, (double)right_mm_s,
                     (int)Chassis_GetDuty(CHASSIS_WHEEL_RIGHT),
                     (double)Motor_GetSpeedMMps(), (double)Motor_GetTurnRateDps(),
                     (double)Heading_GetAngle(),
                     (double)(Heading_GetTarget() - Heading_GetAngle()),
                     (double)Heading_GetTarget(),
                     (unsigned)bt.remote, (unsigned)bt.estop,
                     (unsigned long)bt.bytes, (unsigned long)bt.frames,
                     (unsigned long)bt.bad, (unsigned long)bt.json,
                     (unsigned long)bt.unknown, (unsigned long)bt.overflow,
                     (unsigned long)bt.uart_err,
                     (unsigned long)bt.selfcheck_bad);

  if (len > 0)
  {
    (void)Telemetry_SendRaw(s_line, (uint32_t)len);
  }
#endif
}

/*
 * printf() 的后门，但必须走非阻塞路径。
 *
 * 原来这里是 HAL_UART_Transmit(&huart8, &byte, 1, 10)，每个字节最多阻塞
 * 10ms，而且会直接撑爆蓝牙模块的缓冲。现在改成 DMA 排队，忙不过来就丢掉
 * 这个字节，绝不让调试输出卡住任务。
 *
 * 注意：UART8 接的是蓝牙，调试输出和协议帧抢同一个口。真要大量 printf，
 * 先拔掉蓝牙改接 USB-TTL。
 */
int __io_putchar(int ch)
{
#if TELEM_TEXT_ENABLE
  char byte = (char)ch;

  (void)Telemetry_SendRaw(&byte, 1U);
#endif
  /* 调试文本关闭时什么也不做：任何漏网的 printf 都不能污染蓝牙协议流。 */
  return ch;
}
