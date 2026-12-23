#ifndef TUNING_H
#define TUNING_H

/*
 * 所有可调参数都在这个文件里，改完重新编译烧录即可。
 *
 * 单位：
 *   速度  mm/s，正数前进，0 停止
 *   角速度 deg/s，正数左转（从上往下看逆时针）
 *   rpm   轮子转速，正数前进
 */

/* ===== 1. 上电后干什么 ===== */

/* 前进速度。没准备在地上跑就保持 0。 */
#define DRIVE_SPEED_MMPS    0.0f

/* 目标航向，相对上电时的朝向。0 是正前方，正数左转。 */
#define DRIVE_HEADING_DEG   0.0f

/* ===== 2. 轮速环 PID ===== */

/* 调参顺序：先 kp，再 ki，最后 kd。
 *   kp  大了响应快，但会振荡
 *   ki  大了消静差快，但会超调
 *   kd  大了抑制振荡，但会放大编码器噪声 */
#define WHEEL_PID_KP        1.20f
#define WHEEL_PID_KI        0.30f
#define WHEEL_PID_KD        0.00f

/* 前馈：占空比直接换算成转速，公式 rpm = 斜率 * 占空比% - 偏置。
 * 换电池、换电机、换减速比之后要重新标定，否则 PID 一直在补前馈的误差。 */
#define MOTOR_FF_SLOPE      3.6f     /* 每 1% 占空比对应多少 rpm */
#define MOTOR_FF_OFFSET     13.0f    /* 静摩擦吃掉多少 rpm */

/* ===== 3. 航向环 ===== */

/* turn = kp * 航向误差 - kd * 陀螺仪角速度 */
#define HEADING_KP          2.0f     /* 每 1 度误差给多少 deg/s 转向 */
#define HEADING_KD          0.15f    /* 阻尼，用陀螺仪读数 */

/* 航向环最大转向角速度，deg/s */
#define HEADING_MAX_DPS     120.0f

/* ===== 4. 调试输出 ===== */

/* UART8 同时接蓝牙和 USB-TTL，调试文本会把蓝牙模块的缓冲撑爆。
 *   接了蓝牙模块 -> 保持 0，只发协议帧（整段调试代码不参与编译）
 *   拔掉蓝牙、接 USB-TTL 调参 -> 改成 1，并恢复 CMakeLists.txt 的 -u _printf_float */
#define TELEM_TEXT_ENABLE   0

#endif
