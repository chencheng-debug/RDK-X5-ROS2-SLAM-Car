#ifndef CHASSIS_H
#define CHASSIS_H

#include <stdint.h>

#define CHASSIS_DUTY_MAX          1000U

/*
 * Counts per wheel revolution, after quadrature and the gearbox.
 *
 * MG310 hall encoder: 13 lines per motor revolution, x4 quadrature edges,
 * 20:1 gearbox  ->  13 * 4 * 20 = 1040 counts per output (wheel) turn.
 */
#define CHASSIS_COUNTS_PER_REV    1040.0f

/* Rubber wheel diameter, used to turn wheel rpm into ground speed. */
#define CHASSIS_WHEEL_DIAMETER_MM 48.0f

/*
 * Distance between the two wheel contact patches, measured across the car.
 * Motor_SetTwist() needs it to convert a turn rate into a wheel speed
 * difference, so set it to the real value once the chassis is assembled.
 */
#define CHASSIS_TRACK_WIDTH_MM    128.0f

/* TB6612 PWM frequency in Hz. */
#define CHASSIS_PWM_FREQ_HZ       20000U

/*
 * Input filter on the encoder channels, 0..15. The filter runs at fDTS and
 * needs N consecutive equal samples to accept an edge, so 6 rejects motor
 * and PWM noise while staying far shorter than a real pulse at 400 rpm.
 */
#define CHASSIS_ENCODER_FILTER    6U

typedef enum
{
  CHASSIS_WHEEL_LEFT = 0,
  CHASSIS_WHEEL_RIGHT = 1,
  CHASSIS_WHEEL_COUNT
} chassis_wheel_t;

/*
 * 一组时刻一致的采样：累计计数和取数时刻必须来自同一次 Chassis_Update()。
 *
 * 分别去调 Chassis_GetCount() 和 HAL_GetTick() 会跨过至少一个 10ms 周期，
 * 上位机拿这对数算速度时，分子和分母不是同一个时间段，量纲就对不上。
 */
typedef struct
{
  int32_t  count_l;
  int32_t  count_r;
  uint32_t tick;
} chassis_snapshot_t;

void    Chassis_Init(void);
void    Chassis_Update(void);
void    Chassis_SetDuty(chassis_wheel_t wheel, int16_t duty);
int16_t Chassis_GetDuty(chassis_wheel_t wheel);
void    Chassis_SetDutyLR(int16_t left, int16_t right);
void    Chassis_Stop(void);
int32_t Chassis_GetCount(chassis_wheel_t wheel);
float   Chassis_GetRpm(chassis_wheel_t wheel);
void    Chassis_ResetCount(chassis_wheel_t wheel);

/* 最近一次 Chassis_Update() 留下的快照，跨任务读取不会读到半新半旧的值。 */
void    Chassis_GetSnapshot(chassis_snapshot_t *out);

#endif
