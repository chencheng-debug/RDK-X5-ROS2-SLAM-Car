#include "heading.h"

#include <stddef.h>

#include "imu.h"
#include "motor.h"

static float s_yaw_zero;   /* yaw at the moment of the last reset */
static float s_target;     /* target heading, degrees from s_yaw_zero */
static float s_speed;      /* forward speed used by Heading_Update() */
static uint8_t s_need_zero; /* a reset was asked for but yaw is not valid yet */

static float s_kp = HEADING_KP;
static float s_kd = HEADING_KD;

/* Wrap an angle into -180..+180 so 179 and -179 are two degrees apart. */
static float Heading_Wrap180(float deg)
{
  while (deg > 180.0f)
  {
    deg -= 360.0f;
  }
  while (deg < -180.0f)
  {
    deg += 360.0f;
  }
  return deg;
}

static float Heading_Clamp(float value, float limit)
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

void Heading_Init(void)
{
  s_speed = 0.0f;
  s_target = 0.0f;
  s_yaw_zero = 0.0f;
  s_need_zero = 1U;
}

/*
 * Zero the heading at the current yaw. If the IMU has not delivered a frame
 * yet, the request is remembered and applied by the next Heading_Update(),
 * so a reset at start-up does not silently latch yaw = 0 and then chase a
 * huge phantom error.
 */
void Heading_Reset(void)
{
  s_need_zero = 1U;
}

void Heading_SetTarget(float deg)
{
  s_target = Heading_Wrap180(deg);
}

float Heading_GetTarget(void)
{
  return s_target;
}

float Heading_GetAngle(void)
{
  float yaw;

  Imu_GetAttitude(&yaw, NULL);

  /* 数据过期时返回 0，和"还没对齐零点"一样，避免把冻结角度当真实航向。 */
  if ((s_need_zero != 0U) || (Imu_IsFresh(IMU_TIMEOUT_MS) == 0U))
  {
    return 0.0f;
  }

  return Heading_Wrap180(yaw - s_yaw_zero);
}

void Heading_GetGains(float *kp, float *kd)
{
  if (kp != NULL)
  {
    *kp = s_kp;
  }
  if (kd != NULL)
  {
    *kd = s_kd;
  }
}

void Heading_SetGains(float kp, float kd)
{
  s_kp = kp;
  s_kd = kd;
}

/*
 * The whole controller. Read the yaw error, turn it into a turn rate, and
 * hand the pair (speed, turn rate) to the motor layer.
 *
 *   error > 0  ->  car is left of target  ->  turn left  (positive w)
 *   gyro_z     ->  damping, resists turning too fast
 */
void Heading_Update(void)
{
  float yaw;
  float gz;
  float error;
  float turn;

  Imu_GetAttitude(&yaw, &gz);

  /*
   * 必须先查数据新不新，不能只看 imu.valid。
   *
   * imu.valid 一旦置 1 就永不清零，IMU 掉线后它仍然是 1，而 euler/gyro
   * 会冻结在最后一帧。那样 error 恒定、turn = kp*error 也就恒定，车会
   * 一边前进一边绕圈，而且不会自己停。
   *
   * 掉线期间停车，并把 s_need_zero 置回去：等 IMU 恢复时重新对齐零点。
   * IMU 重启后 yaw 可能从 0 开始，沿用旧零点会追一个假误差。
   */
  if (Imu_IsFresh(IMU_TIMEOUT_MS) == 0U)
  {
    s_need_zero = 1U;
    Motor_SetTwist(0.0f, 0.0f);
    return;
  }

  /* First valid frame after a reset latches the heading zero. */
  if (s_need_zero != 0U)
  {
    s_yaw_zero = yaw;
    s_need_zero = 0U;
  }

  /* Stand still means stand still: no speed, no steering. Without this the
   * loop would pivot the car in place to chase the heading while parked. */
  if (s_speed == 0.0f)
  {
    Motor_SetTwist(0.0f, 0.0f);
    return;
  }

  error = Heading_Wrap180(s_target - (yaw - s_yaw_zero));

  turn = (s_kp * error) - (s_kd * gz);
  turn = Heading_Clamp(turn, HEADING_MAX_DPS);

  Motor_SetTwist(s_speed, turn);
}

void Heading_Drive(float v_mm_s)
{
  s_speed = v_mm_s;
  Heading_Update();
}
