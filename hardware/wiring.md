# 硬件与接线

[物料清单（BOM）与底盘采购链接 / Parts and sourcing](../BOM.md)

[原接线记录](../stm32_firmware/接线.txt) · [YDLIDAR X2 接线与调速](#ydlidar-x2) · [LPMS-BE2 DK232 数据格式与诊断](#lpms-be2-dk232)。

## 控制与传感器

| 模块 | 接入位置 | 用途 |
| --- | --- | --- |
| STM32F427 / FreeRTOS | 底盘控制板 | 电机闭环、传感器采集与蓝牙指令处理 |
| RDK X5 | USB 转串口连接 UART7 | 里程计、雷达、建图与网页预览 |
| TB6612 + 双路编码电机 | TIM2 输出 PWM，TIM8 / TIM5 计数 | 两轮独立调速 |
| 阿路比 LPMS-BE2 DK232 | USART6，115200 | 偏航角与 Z 轴角速度 |
| 蓝牙串口模块 | UART8，9600 | 手机与底盘双向通信 |
| YDLIDAR X2 | X5 UART1 与 PWM6 | 二维激光扫描与电机调速 |

## 电机与编码器

| 信号 | 左轮 A | 右轮 B |
| --- | --- | --- |
| PWM | PA3 · TIM2_CH4 | PA2 · TIM2_CH3 |
| IN1 / IN2 | PA5 / PA4 | PC1 / PC5 |
| 编码器 A / B | PI5 / PI6 | PH10 / PH11 |
| 编码器定时器 | TIM8 | TIM5 |
| 固件计数符号 | +1 | −1 |

右侧电机镜像安装，[底盘驱动](../stm32_firmware/USER/APP/chassis/chassis.c)已反转右侧编码器计数。更换电机或接线后，架空驱动轮并确认两轮向前转时累计计数都增加，再启用速度闭环。当前接线记录中 STBY 接 VCC。

## 串口与雷达

STM32 引脚以 MCU 视角标注。接线时 TX 接对端 RX，RX 接对端 TX，并核对电平、供电和共地。

| 接口 | TX | RX | 连接对象 |
| --- | --- | --- | --- |
| UART7 · 115200 | PE8 | PE7 | X5 的 USB 转串口模块 |
| UART8 · 9600 | PE1 | PE0 | 蓝牙串口模块 |
| USART6 · 115200 | PG14 | PG9 | LPMS-BE2 DK232 |

## YDLIDAR X2

雷达直接接入 RDK X5，数据和电机控制各走一路。USB 转 TTL 模块用于 **STM32 与 X5** 之间的通信。

| X2 信号 | RDK X5 接口 | 用途 |
| --- | --- | --- |
| TX | 物理 10 脚，UART1 RX | 通过 `/dev/ttyS1` 以 115200 波特率接收扫描数据 |
| M-C | 物理 32 脚，PWM6 | 以 10 kHz、38% 占空比驱动电机 |
| 5V / GND | 5V / GND | [实车接线记录](../ros2_ws/src/firos_lidar_bridge/README.md#wiring) |

项目沿用 [YDLIDAR ROS 2 驱动](../docs/dependencies.md)，为驱动参数声明补充默认值。[X2 配置](../ros2_ws/src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml)启用单通道模式并关闭 DTR 电机控制。[X5 的 PWM 节点](../ros2_ws/src/firos_lidar_bridge/firos_lidar_bridge/ydlidar_motor_pwm.py)通过 Linux sysfs 控制电机，正常退出时将占空比清零并关闭输出。

开始建图后，在已加载 ROS 2 工作空间的 X5 终端执行 `ros2 topic hz /scan`。配置目标为 8 Hz，这台车实测约为 7.8 Hz。电机采用固定占空比开环控制，换装后应重新测量。按 Ctrl+C 结束频率检查。

若建图进程已异常退出而电机仍在转，可运行 `ros2 run firos_lidar_bridge ydlidar_motor_stop`。

## LPMS-BE2 DK232

实车使用阿路比 LPMS-BE2 DK232。[固件](../stm32_firmware/USER/APP/imu/imu.c)通过 USART6 循环 DMA 接收数据，检查帧头、长度、LRC 校验和与帧尾。复现时先核对模块的输出配置。

| 项目 | 固件和桥接节点的约定 |
| --- | --- |
| 串口与帧格式 | 115200 波特率，按 [`DATA_ENABLE = 0x37` 的 92 字节载荷布局](../stm32_firmware/USER/APP/imu/imu.h)解析，含帧头和校验等共 103 字节 |
| STM32 → X5 | 在 [`O` 帧](../stm32_firmware/USER/APP/odom/odom_link.h)中发送轮计数、偏航角（毫度）、Z 轴角速度（毫度/秒）和 IMU 有效标志 |
| ROS 2 输出 | `/imu/data_raw` 提供由偏航角生成的姿态和 Z 轴角速度，未提供线加速度。建图通过 `odom → base_link` 变换使用航向估计 |

[默认配置](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml)启用 IMU 航向修正，增益为 0.20。超过 200 ms 没有有效数据时，STM32 清除有效标志，[X5 里程计](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py)暂用左右轮行程差计算转角。恢复时重新对齐相对航向，并处理偏航角跨越 ±180° 的情况。

启动串口桥后，在 X5 上依次检查以下话题。

```bash
ros2 topic echo /imu/data_raw --once
ros2 topic echo /odom --once
ros2 topic echo /diagnostics --once
```

`used_imu` 表示里程计是否使用 IMU。静置约 3 秒，检查 `gyro_bias_ready` 是否变为 True。行驶中，轮差和陀螺仪给出的角速度之差经滤波后超过 0.50 rad/s 时，`slip_active` 会提示疑似打滑，里程计协方差随之增大。

只有角速度偏差持续满足条件，节点才会缩小估计位移。看 `distance_scale` 可以区分“检测到打滑”和“实际做了补偿”。阈值和对照测试见[实车里程计校准](../docs/setup.md#实车里程计校准与检查)。

[上电与部署检查](../docs/setup.md) · [底盘尺寸与标定](calibration.md)
