#ifndef MOTOR_H
#define MOTOR_H

#include <stdint.h>

#include "chassis.h"

/*
 * Setpoint and feedback unit is wheel rpm.
 *
 * MG310 1:20 at 12 V free-runs near 300-350 wheel rpm, so 400 leaves a
 * little headroom without letting the loop ask for the impossible.
 */
#define MOTOR_RPM_MAX        400.0f

/* Below this |rpm| with a zero target the loop is considered stopped. */
#define MOTOR_RPM_DEADBAND   2.0f

/* Feedforward slope and offset live in tuning.h together with the PID gains. */

typedef struct
{
  float kp;
  float ki;
  float kd;
} motor_pid_t;

void  Motor_Init(void);

/* Call this at a fixed period (>= 100 Hz). It refreshes the encoder speeds
 * by calling Chassis_Update(), so do not call Chassis_Update() yourself. */
void  Motor_Update(void);

/* Low level: target rpm per wheel, positive = forward. */
void  Motor_SetSpeedLR(float left_rpm, float right_rpm);

/* Single wheel, positive = forward. */
void  Motor_SetSpeed(chassis_wheel_t wheel, float rpm);

/*
 * Vehicle level API. Speed is ground speed in mm/s, positive = forward.
 * Turn rate is deg/s, positive = counter clockwise (turn left).
 */
void  Motor_SetSpeedMMps(float mm_per_s);
void  Motor_SetTwist(float mm_per_s, float deg_per_s);

/* Open-loop duty, bypasses the PID. Percent is -100..100. */
void  Motor_SetDutyLR(int16_t left_percent, int16_t right_percent);

void  Motor_Forward(float rpm);
void  Motor_Backward(float rpm);
void  Motor_TurnLeft(float rpm);
void  Motor_TurnRight(float rpm);
void  Motor_Stop(void);

/* Read back the resulting wheel speeds after a vehicle level call. */
float Motor_GetSpeedMMps(void);
float Motor_GetTurnRateDps(void);

void  Motor_SetPid(chassis_wheel_t wheel, const motor_pid_t *pid);
void  Motor_GetPid(chassis_wheel_t wheel, motor_pid_t *pid);

float Motor_GetRpm(chassis_wheel_t wheel);
float Motor_GetTargetRpm(chassis_wheel_t wheel);

#endif
