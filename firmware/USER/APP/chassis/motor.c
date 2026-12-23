/*
 * Motor speed loop on top of the chassis driver.
 *
 *   setpoint : wheel rpm (signed, positive = forward)
 *   feedback : encoder rpm from Chassis_GetRpm()
 *   actuator : signed duty (-CHASSIS_DUTY_MAX..CHASSIS_DUTY_MAX)
 *
 * Motor_Update() must be called at a fixed period. It runs Chassis_Update()
 * itself so the rpm feedback used by the loop is always the latest one.
 */

#include "motor.h"

#include <stddef.h>

#include "main.h"
#include "tuning.h"

typedef struct
{
  motor_pid_t gains;
  float       integral;
  float       prev_measured;
  float       target_rpm;
} motor_loop_t;

/*
 * The feedforward supplies the bulk of the duty so the integral only has to
 * trim the residual, which keeps ki small. 0.8 was tuned before feedforward
 * existed and overshot by about 10% at 300 mm/s.
 * Gains come from tuning.h.
 */
static motor_loop_t s_loop[CHASSIS_WHEEL_COUNT] =
{
  { { WHEEL_PID_KP, WHEEL_PID_KI, WHEEL_PID_KD }, 0.0f, 0.0f, 0.0f },
  { { WHEEL_PID_KP, WHEEL_PID_KI, WHEEL_PID_KD }, 0.0f, 0.0f, 0.0f },
};

static uint8_t s_open_loop;

static void Motor_ResetLoop(motor_loop_t *loop, float measured_rpm)
{
  loop->integral      = 0.0f;
  loop->prev_measured = measured_rpm;
}

static float Motor_Clamp(float value, float limit)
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

static int16_t Motor_PidStep(motor_loop_t *loop, float measured_rpm, float dt)
{
  float error = loop->target_rpm - measured_rpm;

  if (loop->target_rpm == 0.0f &&
      error < MOTOR_RPM_DEADBAND && error > -MOTOR_RPM_DEADBAND)
  {
    Motor_ResetLoop(loop, measured_rpm);
    return 0;
  }

  /*
   * Feedforward from the measured duty/rpm curve. It supplies the bulk of
   * the duty so the correction terms only have to trim the residual, which
   * keeps the integral from having to wind up for seconds on every step.
   */
  float target = loop->target_rpm;
  float magnitude = target < 0.0f ? -target : target;
  float ff_duty = 0.0f;

  if (magnitude > MOTOR_FF_OFFSET)
  {
    ff_duty = (magnitude - MOTOR_FF_OFFSET) / MOTOR_FF_SLOPE;
  }
  float feedforward = (target < 0.0f ? -ff_duty : ff_duty)
                      * (float)CHASSIS_DUTY_MAX / 100.0f;

  float p = loop->gains.kp * error;
  float d = -loop->gains.kd * (measured_rpm - loop->prev_measured) / dt;
  float integral = loop->integral + loop->gains.ki * error * dt;
  float unclamped = feedforward + p + integral + d;
  float limit = (float)CHASSIS_DUTY_MAX;
  float candidate;

  if (unclamped > limit)
  {
    candidate = limit;
  }
  else if (unclamped < -limit)
  {
    candidate = -limit;
  }
  else
  {
    candidate = unclamped;
  }

  /* Anti-windup: hold the integral while the output is saturated in the
   * same direction as the error. */
  if (candidate != unclamped && (error > 0.0f) == (unclamped > 0.0f))
  {
    integral = loop->integral;
  }

  loop->integral      = integral;
  loop->prev_measured = measured_rpm;

  return (int16_t)candidate;
}

void Motor_Init(void)
{
  Chassis_Init();

  for (uint32_t i = 0; i < CHASSIS_WHEEL_COUNT; i++)
  {
    s_loop[i].target_rpm = 0.0f;
    Motor_ResetLoop(&s_loop[i], 0.0f);
  }

  Chassis_SetDutyLR(0, 0);
}

void Motor_Update(void)
{
  static uint32_t last_tick;
  static uint8_t  primed;

  uint32_t now = HAL_GetTick();

  if (!primed)
  {
    last_tick = now;
    primed = 1;
    return;
  }

  uint32_t elapsed_ms = now - last_tick;
  if (elapsed_ms == 0)
  {
    return;
  }
  last_tick = now;

  Chassis_Update();

  if (s_open_loop)
  {
    return;
  }

  float dt = (float)elapsed_ms / 1000.0f;

  for (uint32_t i = 0; i < CHASSIS_WHEEL_COUNT; i++)
  {
    int16_t duty = Motor_PidStep(&s_loop[i], Chassis_GetRpm((chassis_wheel_t)i), dt);
    Chassis_SetDuty((chassis_wheel_t)i, duty);
  }
}

/* Lowest level setpoint: rpm per wheel, positive = forward. */
void Motor_SetSpeedLR(float left_rpm, float right_rpm)
{
  s_open_loop = 0;
  s_loop[CHASSIS_WHEEL_LEFT].target_rpm  = Motor_Clamp(left_rpm, MOTOR_RPM_MAX);
  s_loop[CHASSIS_WHEEL_RIGHT].target_rpm = Motor_Clamp(right_rpm, MOTOR_RPM_MAX);
}

/* One wheel only, leaves the other one alone. */
void Motor_SetSpeed(chassis_wheel_t wheel, float rpm)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return;
  }

  s_open_loop = 0;
  s_loop[wheel].target_rpm = Motor_Clamp(rpm, MOTOR_RPM_MAX);
}

/*
 * Differential drive. A turn rate w (deg/s) about the centre makes the wheels
 * run at v - w*L/2 and v + w*L/2, where L is the track width. Positive w is
 * counter clockwise, so the left wheel is the inner one and goes slower.
 *
 * This is the function to use for "drive forward and stay on course": pass
 * the ground speed and let the heading loop supply the turn rate.
 */
void Motor_SetTwist(float mm_per_s, float deg_per_s)
{
  const float pi = 3.14159265f;
  float omega  = deg_per_s * pi / 180.0f;          /* rad/s */
  float half_l = CHASSIS_TRACK_WIDTH_MM * 0.5f;    /* mm */

  float v_left  = mm_per_s - omega * half_l;
  float v_right = mm_per_s + omega * half_l;

  float mm_per_rev = pi * CHASSIS_WHEEL_DIAMETER_MM;

  Motor_SetSpeedLR(v_left  / mm_per_rev * 60.0f,
                   v_right / mm_per_rev * 60.0f);
}

/* Drive straight ahead, no steering correction. Mainly a test entry point. */
void Motor_SetSpeedMMps(float mm_per_s)
{
  Motor_SetTwist(mm_per_s, 0.0f);
}

/* Average of the two wheel speeds, mm/s. */
float Motor_GetSpeedMMps(void)
{
  const float pi = 3.14159265f;
  float mm_per_rev = pi * CHASSIS_WHEEL_DIAMETER_MM;
  float left  = Chassis_GetRpm(CHASSIS_WHEEL_LEFT)  / 60.0f * mm_per_rev;
  float right = Chassis_GetRpm(CHASSIS_WHEEL_RIGHT) / 60.0f * mm_per_rev;

  return (left + right) * 0.5f;
}

/* Measured turn rate, deg/s, positive = counter clockwise. */
float Motor_GetTurnRateDps(void)
{
  const float pi = 3.14159265f;
  float mm_per_rev = pi * CHASSIS_WHEEL_DIAMETER_MM;
  float left  = Chassis_GetRpm(CHASSIS_WHEEL_LEFT)  / 60.0f * mm_per_rev;
  float right = Chassis_GetRpm(CHASSIS_WHEEL_RIGHT) / 60.0f * mm_per_rev;

  /* Inverse of the split in Motor_SetTwist(). */
  float omega = (right - left) / CHASSIS_TRACK_WIDTH_MM;

  return omega * 180.0f / pi;
}

/* Open loop: write duty straight to the H-bridge, bypassing the PID. This is
 * the calibration entry point; call Motor_SetSpeedLR() to get back to closed
 * loop. Percent is -100..100. */
void Motor_SetDutyLR(int16_t left_percent, int16_t right_percent)
{
  int16_t limit = (int16_t)(CHASSIS_DUTY_MAX / 10U);

  s_open_loop = 1;
  s_loop[CHASSIS_WHEEL_LEFT].target_rpm  = 0.0f;
  s_loop[CHASSIS_WHEEL_RIGHT].target_rpm = 0.0f;
  Motor_ResetLoop(&s_loop[CHASSIS_WHEEL_LEFT], 0.0f);
  Motor_ResetLoop(&s_loop[CHASSIS_WHEEL_RIGHT], 0.0f);

  int16_t left  = left_percent  > limit ? limit : (left_percent  < -limit ? -limit : left_percent);
  int16_t right = right_percent > limit ? limit : (right_percent < -limit ? -limit : right_percent);

  Chassis_SetDutyLR((int16_t)(left * 10), (int16_t)(right * 10));
}

/* Straight ahead at the same rpm on both wheels. */
void Motor_Forward(float rpm)
{
  Motor_SetSpeedLR(rpm, rpm);
}

/* Reverse, same rpm on both wheels. */
void Motor_Backward(float rpm)
{
  Motor_SetSpeedLR(-rpm, -rpm);
}

/* Spin in place, counter clockwise (left wheel back, right wheel forward). */
void Motor_TurnLeft(float rpm)
{
  Motor_SetSpeedLR(-rpm, rpm);
}

/* Spin in place, clockwise. */
void Motor_TurnRight(float rpm)
{
  Motor_SetSpeedLR(rpm, -rpm);
}

/* Zero target on both wheels. The PID brakes to a stop by itself. */
void Motor_Stop(void)
{
  Motor_SetSpeedLR(0.0f, 0.0f);
}

void Motor_SetPid(chassis_wheel_t wheel, const motor_pid_t *pid)
{
  if (wheel >= CHASSIS_WHEEL_COUNT || pid == NULL)
  {
    return;
  }
  s_loop[wheel].gains = *pid;
}

void Motor_GetPid(chassis_wheel_t wheel, motor_pid_t *pid)
{
  if (wheel >= CHASSIS_WHEEL_COUNT || pid == NULL)
  {
    return;
  }
  *pid = s_loop[wheel].gains;
}

float Motor_GetRpm(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return 0.0f;
  }
  return Chassis_GetRpm(wheel);
}

float Motor_GetTargetRpm(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return 0.0f;
  }
  return s_loop[wheel].target_rpm;
}
