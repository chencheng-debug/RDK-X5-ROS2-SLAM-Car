#ifndef HEADING_H
#define HEADING_H

#include "tuning.h"

/*
 * Heading hold for a differential drive base, using the IMU yaw.
 *
 * The IMU reports an absolute yaw that drifts slowly, so this module works
 * with a RELATIVE heading: whatever yaw the car has when Heading_Init() runs
 * becomes 0 degrees, and every target below is measured from there.
 *
 * Positive degrees always mean "turn left" (counter clockwise seen from
 * above), which matches both Motor_SetTwist() and the IMU: a left rotation
 * gives a positive gyro_z on this chassis.
 *
 * The gains (HEADING_KP, HEADING_KD, HEADING_MAX_DPS) are in tuning.h.
 */

void  Heading_Init(void);

/* Zero the heading at the current yaw. Call before a straight run. */
void  Heading_Reset(void);

/* Target heading in degrees, relative to the zero set above. */
void  Heading_SetTarget(float deg);
float Heading_GetTarget(void);

/* Current heading in degrees, relative to the zero set above. */
float Heading_GetAngle(void);

void  Heading_GetGains(float *kp, float *kd);
void  Heading_SetGains(float kp, float kd);

/*
 * Drive forward at v_mm_s while holding the target heading.
 * The correction is added on top of v, so the car steers back on course.
 */
void  Heading_Drive(float v_mm_s);

/* Same, but drives at whatever speed was passed to Heading_Drive last. */
void  Heading_Update(void);

#endif
