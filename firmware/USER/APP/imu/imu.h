#ifndef IMU_H
#define IMU_H

#include <stdint.h>

/*
 * IMU link: USART6 (PG14 = TX, PG9 = RX), RX through DMA2_Stream1.
 *
 * The DMA runs in circular mode over a 512 byte buffer, so reception
 * continues without being restarted. Imu_Poll() copies whatever arrived
 * into a software ring and then parses complete frames out of it.
 *
 * Frame format, 11 + n bytes:
 *   [0]      0x3A
 *   [1..2]   sensor id     (LE)
 *   [3..4]   command       (LE)   data frames use 0x0009
 *   [5..6]   payload len n (LE)
 *   [7..]    payload       (LE)
 *   [7+n]    LRC low byte
 *   [8+n]    LRC high byte
 *   [9+n]    0x0D
 *   [10+n]   0x0A
 *
 * LRC is the plain 16-bit sum of bytes [1 .. 6+n] (NOT two's complement).
 *
 * Default payload (DATA_ENABLE = 0x37) is 92 bytes:
 *   +0  timestamp u32, 2 ms per tick
 *   +4  raw accel XYZ       3 x float  g
 *   +16 calibrated accel    3 x float  g
 *   +28 raw gyro XYZ        3 x float  dps
 *   +40 gyro bias           3 x float  dps
 *   +52 calibrated gyro     3 x float  dps
 *   +64 quaternion W,X,Y,Z  4 x float
 *   +80 euler roll,pitch,yaw 3 x float deg
 *
 * 92 bytes at 500 Hz is ~51 kB/s, which 115200 baud cannot carry.
 * Either raise the port speed to 921600 or drop the module to ~100 Hz.
 */
#define IMU_BAUD_RATE        115200U

/*
 * IMU 静默超过这么久就认为它掉了。
 *
 * 100Hz 的模块 10ms 一帧，200ms 相当于连续丢了 20 帧，不是偶然抖动。
 * 用 Imu_IsFresh() 判断，不要看 imu_data_t.valid：那个标志只会从 0 变 1，
 * 掉线之后仍然是 1。
 */
#define IMU_TIMEOUT_MS       200U

typedef struct
{
  uint32_t timestamp;
  float    acc_raw[3];
  float    acc[3];
  float    gyro_raw[3];
  float    gyro_bias[3];
  float    gyro[3];
  float    quat[4];
  float    euler[3];
  uint8_t  valid;   /* 收到过帧就置 1，永不清零。判断掉线请用 Imu_IsFresh() */
} imu_data_t;

typedef struct
{
  uint32_t frames;
  uint32_t lrc_errors;
  uint32_t tail_errors;
  uint32_t sync_drops;
  uint32_t overflow;
} imu_stats_t;

void     Imu_Init(void);
void     Imu_Poll(void);
void     Imu_GetData(imu_data_t *out);

/* 只取航向环需要的两个量，避免把整个 imu_data_t 拷到栈上。 */
void     Imu_GetAttitude(float *yaw_deg, float *gz_dps);

void     Imu_GetStats(imu_stats_t *out);

/* 距离上一帧是否还在 timeout_ms 以内。没收到过任何帧也返回 0。 */
uint8_t  Imu_IsFresh(uint32_t timeout_ms);

#endif
