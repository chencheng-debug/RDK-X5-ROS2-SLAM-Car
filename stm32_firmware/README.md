# STM32F427 · 差速底盘固件

STM32 负责轮速闭环、蓝牙遥控和传感器采集。它把编码器与 IMU 数据送给 X5，再把 X5 返回的建图状态发回手机。轮速控制在 MCU 上运行。

## 从一条摇杆指令读起

1. [bt_frame.c](USER/APP/BlueTooth/bt_frame.c) 校验运动帧，解析线速度、角速度与序号。[bt_link.c](USER/APP/BlueTooth/bt_link.c) 分派遥控与建图消息。
2. [motor.c](USER/APP/chassis/motor.c) 把目标运动换算成左右轮目标速度。[chassis.c](USER/APP/chassis/chassis.c) 控制 TB6612，并读取两路正交编码器。
3. [odom_link.c](USER/APP/odom/odom_link.c) 沿 UART7 上传累计计数、偏航角和角速度。X5 根据相邻采样差计算里程计。

| 调整项 | 文件 |
| --- | --- |
| 轮直径、轮距、每转计数 | [chassis.h](USER/APP/chassis/chassis.h) |
| 上电速度与轮速 PID | [tuning.h](USER/APP/chassis/tuning.h) |
| 遥控超时与遥测周期 | [bt_link.h](USER/APP/BlueTooth/bt_link.h) |
| 串口与引脚 | [usart.c](Core/Src/usart.c) · [接线记录](接线.txt) |

## 编译

在本目录下使用 CMake、Ninja 和 GNU Arm 工具链。CubeMX 入口为 [ros2_radar.ioc](ros2_radar.ioc)。

```bash
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build/Debug/ros2_radar.elf
```

首次测试先架空驱动轮。核对上电速度为零，确认方向、急停与遥控超时停车，再进行低速测试。更换底盘后，同步核对 [X5 里程计配置](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml)。

[实车部署](../docs/setup.md) · [串口协议](../docs/protocol.md)
