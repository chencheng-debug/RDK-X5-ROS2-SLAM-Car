# 硬件与接线

本页按现有固件、X5 配置和[原接线记录](../stm32_firmware/接线.txt)整理。未确认的蓝牙模块、IMU、电池型号和采购价格暂不列出。

## 控制与传感器

| 模块 | 接入位置 | 用途 |
| --- | --- | --- |
| STM32F427 / FreeRTOS | 底盘控制板 | 电机闭环、传感器采集与蓝牙指令处理 |
| RDK X5 | USB 转串口连接 UART7 | 里程计、雷达、建图与网页预览 |
| TB6612 + 双路编码电机 | TIM2 输出 PWM，TIM8 / TIM5 计数 | 两轮独立调速 |
| IMU | USART6，115200 | 偏航角与 Z 轴角速度 |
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
| USART6 · 115200 | PG14 | PG9 | IMU |

X2 的 TX 接 X5 物理 10 脚（UART1 RX），M-C 接物理 32 脚（PWM6）。[启动文件](../ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py)配置 10 kHz、38% 占空比，[驱动参数](../ros2_ws/src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml)将串口设为 `/dev/ttyS1`、115200。

[上电与部署检查](../docs/setup.md) · [底盘尺寸与标定](../mechanical/README.md)
