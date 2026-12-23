#include "imu.h"

#include <string.h>

#include "main.h"
#include "uart_rx.h"
#include "usart.h"

#define IMU_DMA_BUF_SIZE    512U
#define IMU_ACC_SIZE        512U
#define IMU_FRAME_OVERHEAD  11U
#define IMU_HEADER_SIZE     7U
#define IMU_MAX_DATA_LEN    200U
#define IMU_DEFAULT_LEN     92U

static uint8_t   s_dma_buf[IMU_DMA_BUF_SIZE];
static uart_rx_t s_rx;

static uint8_t  s_acc[IMU_ACC_SIZE];
static uint32_t s_acc_len;

static imu_data_t  s_data;
static imu_stats_t s_stats;
static uint32_t    s_last_tick;   /* 上一帧解码完成的时刻 */

static uint16_t Imu_ReadU16(const uint8_t *p)
{
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t Imu_ReadU32(const uint8_t *p)
{
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static float Imu_ReadFloat(const uint8_t *p)
{
  float value;

  memcpy(&value, p, sizeof(value));
  return value;
}

void Imu_Init(void)
{
  memset(&s_data, 0, sizeof(s_data));
  memset(&s_stats, 0, sizeof(s_stats));
  s_acc_len = 0U;

  huart6.Init.BaudRate = IMU_BAUD_RATE;
  if (HAL_UART_Init(&huart6) != HAL_OK)
  {
    Error_Handler();
  }

  UartRx_Init(&s_rx, &huart6, s_dma_buf, IMU_DMA_BUF_SIZE);
  UartRx_Start(&s_rx);
}

static void Imu_Consume(uint32_t count)
{
  if (count >= s_acc_len)
  {
    s_acc_len = 0U;
    return;
  }

  memmove(s_acc, s_acc + count, s_acc_len - count);
  s_acc_len -= count;
}

static void Imu_Decode(const uint8_t *payload, uint16_t len)
{
  if (len < IMU_DEFAULT_LEN)
  {
    return;
  }

  s_data.timestamp = Imu_ReadU32(payload);
  s_data.valid     = 1U;
  s_last_tick      = HAL_GetTick();

  for (uint32_t i = 0U; i < 3U; i++)
  {
    s_data.acc_raw[i]   = Imu_ReadFloat(payload + 4U + (4U * i));
    s_data.acc[i]       = Imu_ReadFloat(payload + 16U + (4U * i));
    s_data.gyro_raw[i]  = Imu_ReadFloat(payload + 28U + (4U * i));
    s_data.gyro_bias[i] = Imu_ReadFloat(payload + 40U + (4U * i));
    s_data.gyro[i]      = Imu_ReadFloat(payload + 52U + (4U * i));
    s_data.euler[i]     = Imu_ReadFloat(payload + 80U + (4U * i));
  }

  for (uint32_t i = 0U; i < 4U; i++)
  {
    s_data.quat[i] = Imu_ReadFloat(payload + 64U + (4U * i));
  }
}

static void Imu_Parse(void)
{
  while (s_acc_len > 0U)
  {
    if (s_acc[0] != 0x3AU)
    {
      uint32_t skip = 1U;
      while ((skip < s_acc_len) && (s_acc[skip] != 0x3AU))
      {
        skip++;
      }
      s_stats.sync_drops += skip;
      Imu_Consume(skip);
      continue;
    }

    if (s_acc_len < IMU_HEADER_SIZE)
    {
      break;
    }

    uint16_t len = Imu_ReadU16(&s_acc[5]);
    if (len > IMU_MAX_DATA_LEN)
    {
      s_stats.sync_drops++;
      Imu_Consume(1U);
      continue;
    }

    uint32_t total = IMU_FRAME_OVERHEAD + (uint32_t)len;
    if (s_acc_len < total)
    {
      break;
    }

    uint16_t lrc = 0U;
    for (uint32_t i = 1U; i < (7U + (uint32_t)len); i++)
    {
      lrc = (uint16_t)(lrc + s_acc[i]);
    }

    if (lrc != Imu_ReadU16(&s_acc[7U + len]))
    {
      s_stats.lrc_errors++;
      Imu_Consume(1U);
      continue;
    }

    if ((s_acc[9U + len] != 0x0DU) || (s_acc[10U + len] != 0x0AU))
    {
      s_stats.tail_errors++;
      Imu_Consume(1U);
      continue;
    }

    Imu_Decode(&s_acc[7], len);
    s_stats.frames++;
    Imu_Consume(total);
  }
}

static void Imu_FillAcc(void)
{
  uint32_t dropped = 0U;
  int32_t  n;

  n = UartRx_Read(&s_rx, &s_acc[s_acc_len], IMU_ACC_SIZE - s_acc_len, &dropped);

  if (n > 0)
  {
    s_acc_len += (uint32_t)n;
  }

  s_stats.overflow += dropped;
}

void Imu_Poll(void)
{
  Imu_FillAcc();
  Imu_Parse();
}

void Imu_GetData(imu_data_t *out)
{
  if (out == NULL)
  {
    return;
  }

  memcpy(out, &s_data, sizeof(s_data));
}

void Imu_GetAttitude(float *yaw_deg, float *gz_dps)
{
  if (yaw_deg != NULL)
  {
    *yaw_deg = s_data.euler[2];
  }
  if (gz_dps != NULL)
  {
    *gz_dps = s_data.gyro[2];
  }
}

void Imu_GetStats(imu_stats_t *out)
{
  if (out == NULL)
  {
    return;
  }

  memcpy(out, &s_stats, sizeof(s_stats));
}

/*
 * s_data.valid 只表示"曾经收到过帧"，掉线后依然是 1，所以不能拿它判断
 * 数据还新不新。这里看的是最后一帧的时刻。
 */
uint8_t Imu_IsFresh(uint32_t timeout_ms)
{
  if (s_data.valid == 0U)
  {
    return 0U;
  }

  return ((HAL_GetTick() - s_last_tick) <= timeout_ms) ? 1U : 0U;
}
