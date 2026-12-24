# FirosBot · 手机遥控的 ROS 2 激光建图小车

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)
[![YDLIDAR X2](https://img.shields.io/badge/YDLIDAR-X2-B45309?style=flat)](hardware/README.md)
[![SLAM Toolbox](https://img.shields.io/badge/SLAM-Toolbox-6B46A1?style=flat)](ros2_ws/src/firos_lidar_bridge)

**用手机开车，用车上的 RDK X5 建图。** 连接蓝牙后，在同一个 Android 应用里操作摇杆、暂停扫描数据的录入、继续建图，最后把地图保存到车上。X5 会把保存结果一路传回手机。

**Drive over Bluetooth and map a room with ROS 2.** The SlamCar Android app lets you steer, pause and resume mapping, and check whether the RDK X5 saved your map. You can also try the controls in a browser without a robot.

**[中文完整说明](README.zh.md) · [English README](README.en.md)**

## 传感器适配 · Sensor integration

| 硬件 | 实车上怎么用 | How it works |
| --- | --- | --- |
| [YDLIDAR X2](hardware/README.md#ydlidar-x2) | 雷达直连 RDK X5。UART1 接收扫描数据，PWM6 控制电机随建图启停。 | [Direct UART and PWM control](README.en.md#sensor-integration) on the X5. The lidar needs no USB adapter. |
| [LPMS-BE2 DK232](hardware/README.md#lpms-be2-dk232) | STM32 解析 IMU 数据，X5 用偏航角和角速度估计航向。IMU 超时后自动切回轮式里程计。 | [IMU-assisted odometry](README.en.md#sensor-integration) falls back to wheel encoders during dropouts and realigns when data returns. |

## 从这里开始 · Quick start

| 想做什么 | 中文 | English |
| --- | --- | --- |
| 没有硬件，先试试摇杆 | [浏览器模拟遥控](README.zh.md#先试遥控器) | [Try the controls](README.en.md#try-the-controls-without-hardware) |
| 在实车上建图 | [连接与建图](README.zh.md#在实车上跑一次) | [Map a room](README.en.md#map-a-room) |
| 看懂地图保存反馈 | [通信时序图](docs/README.zh.md#从手机到地图文件) | [Save sequence](docs/README.en.md#how-map-saving-works) |
| 查找三个工程的源码 | [源码导览](README.zh.md#按兴趣读源码) | [Explore the code](README.en.md#explore-the-code) |

## 系统架构 · [English diagram](README.en.md#system-architecture)

```mermaid
flowchart TB
    phone["Android · SlamCar"] <-->|"蓝牙 SPP / BLE"| bt["蓝牙串口模块"]
    bt <-->|"UART8 · 9600"| mcu["STM32F427 · FreeRTOS"]
    mcu -->|"双路 PWM"| wheels["左右驱动轮"]
    wheels -->|"编码器计数"| mcu
    imu["LPMS-BE2 DK232"] -->|"USART6 · 115200"| mcu
    mcu <-->|"UART7 ↔ USB · 115200"| bridge["RDK X5 · ROS 2 串口桥与建图管理"]
    bridge -->|"里程计 TF"| slam["SLAM Toolbox"]
    x2["YDLIDAR X2"] -->|"UART1"| driver["YDLIDAR ROS 2 驱动"]
    pwm["X5 雷达电机控制"] -->|"PWM6"| x2
    driver -->|"/scan"| slam
    slam -->|"/map"| view["局域网预览"]
    slam --> files["YAML 与栅格图像"]
```

[硬件接线](hardware/README.md) · [部署指南](docs/setup.md) · [文档索引](docs/README.zh.md) · [Documentation](docs/README.en.md)
