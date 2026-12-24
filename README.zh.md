# FirosBot · 手机遥控的 ROS 2 激光建图小车

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)
[![YDLIDAR X2](https://img.shields.io/badge/YDLIDAR-X2-B45309?style=flat)](hardware/README.md)
[![SLAM Toolbox](https://img.shields.io/badge/SLAM-Toolbox-6B46A1?style=flat)](ros2_ws/src/firos_lidar_bridge)

**用手机开车，用车上的 RDK X5 建图。** 连接蓝牙后，在同一个 Android 应用里操作摇杆、暂停扫描数据的录入、继续建图，最后把地图保存到车上。X5 会把保存结果一路传回手机。

**Drive over Bluetooth and map a room with ROS 2.** The SlamCar Android app lets you steer, pause and resume mapping, and check whether the RDK X5 saved your map. You can also try the controls in a browser without a robot.

[English README](README.en.md) · [System diagram](README.en.md#system-architecture) · [体验模拟遥控](#先试遥控器) · [搭建实车](docs/setup.md) · [硬件接线](hardware/README.md) · [通信协议](docs/protocol.md)

**[物料清单（BOM）](BOM.md)** · 单车用量、底盘采购链接、套件明细与兼容替代件

## 从手机摇杆到一张地图

| 在手机上做什么 | 车上发生了什么 |
| --- | --- |
| **拖动摇杆** | 手机通过蓝牙直连 STM32。两路编码器反馈轮速，FreeRTOS 上的 PID 分别调节左右电机。基础遥控无需 Wi-Fi。 |
| **开始建图** | X5 上的桥接服务收到请求后，启动 X2 雷达、SLAM Toolbox 和局域网预览。无需每次登录终端逐个启动节点。 |
| **暂停，再继续** | X5 暂停接收新的建图测量，继续时沿用原来的建图进程。 |
| **保存地图** | 手机先显示“已转发”，再等 X5 确认保存并停止。显式保存失败时，管理器保留当前会话，方便重试。 |

想知道“已转发”和“已保存”之间发生了什么？[沿一次保存操作读懂三端源码](docs/README.zh.md#从手机到地图文件)。

## 传感器适配

### YDLIDAR X2 直连 RDK X5

X2 直接接到 X5 的排针，雷达无需额外的 USB 转接板。UART1 接收扫描数据，独立的 [PWM 节点](ros2_ws/src/firos_lidar_bridge/firos_lidar_bridge/ydlidar_motor_pwm.py)控制雷达电机。[建图启动文件](ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py)先启动电机，再启动 YDLIDAR ROS 2 驱动和 SLAM Toolbox。正常退出时，节点将占空比清零并关闭 PWM。

[实车记录](ros2_ws/src/firos_lidar_bridge/README.md)中，10 kHz、38% 占空比对应约 **7.8 Hz** 的扫描频率。换一台雷达后，可按[接线与调试说明](hardware/README.md#ydlidar-x2)核对自己的扫描频率。

### LPMS-BE2 DK232 与轮式里程计

[STM32 固件](stm32_firmware/USER/APP/imu/imu.c)通过 USART6 和循环 DMA 接收阿路比 IMU 的二进制帧，校验后将偏航角、Z 轴角速度和轮编码器计数传给 X5。[里程计节点](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py)用两轮计数估算行驶距离，用角速度预测航向，再用相对偏航角修正。

- **IMU 中断时**，超过 200 ms 未收到有效数据，固件将 IMU 标为无效。X5 改用左右轮行程差估算转角。数据恢复后，算法以当前航向为基准重新对齐。
- **轮速与 IMU 推算的角速度偏差过大时**，节点在 `/diagnostics` 中标记疑似打滑，并增大 `/odom` 的协方差。参见[数据格式与诊断方法](hardware/README.md#lpms-be2-dk232)。

## 先试遥控器

没有小车也可以体验同一套操作界面。在仓库根目录运行下面的命令，只需 Python 3。

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

在同一台电脑打开 [模拟驾驶](http://127.0.0.1:8765/?transport=mock&connected=1)，拖动摇杆观察速度反馈。再切到“建图”，依次试试 **开始 → 暂停 → 继续 → 保存**。Windows 可用 `py -3` 替换 `python3`。

模拟模式在浏览器中生成反馈数据，不会连接真车或写出地图。按 Ctrl+C 关闭本地预览。

## 车上如何分工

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

底盘在本地执行速度控制，遥控模式下超过 **300 ms** 未收到有效运动指令会触发停车逻辑。X5 使用轮计数计算里程计，并可用 IMU 偏航角修正航向。SLAM Toolbox 结合里程计变换和激光扫描构建二维地图。

## 在实车上跑一次

首次搭建请先看[部署指南](docs/setup.md)。如果 X5 已编译工作空间并安装依赖，且桥接服务尚未运行，可在板上执行以下命令。

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

1. **连接。** 架空驱动轮，打开 SlamCar，连接蓝牙模块。低速确认轮向、急停与断连停车后再下地。
2. **建图。** 点击“开始建图”。在可信局域网内用浏览器打开 `http://<X5的IP>:8080/`，确认扫描和地图更新后低速行驶。网页预览需要网络，服务没有登录验证。
3. **保存。** 停稳后点“保存地图”。等待手机收到状态 **3**，在 X5 的 `~/firos_ws/maps/` 核对同名 YAML 和图像。当前文件名由 X5 按时间戳生成。

## 按兴趣读源码

| 从哪里开始 | 可以看到什么 |
| --- | --- |
| [stm32_firmware](stm32_firmware) | STM32F427、轮速 PID、编码器方向、超时停车和串口帧 |
| [android_app](android_app) | Android 蓝牙、WebView 摇杆、模拟设备与状态显示 |
| [ros2_ws](ros2_ws) | 串口桥、里程计、X2 驱动、SLAM Toolbox、RViz 和 Gazebo |
| [hardware](hardware) | TB6612、左右轮编码器、IMU、蓝牙和雷达接线 |
| [mechanical](mechanical) | 轮轴位置计算、Xacro 关节和实车尺寸对照 |
| [docs](docs/README.zh.md) | 构建与部署、故障排查、消息时序和第三方来源 |

## 复现与验证

| 实车参数 | 当前配置 |
| --- | --- |
| 轮半径 / 轮心间距 | 24 mm / 128 mm，STM32 和 X5 配置一致 |
| 编码器 | 每轮一圈 1040 计数，13 × 4 × 20 |
| 激光雷达 | X2，目标频率 8 Hz，量程配置 0.12–6 m |
| 地图 | 0.05 m/格，配置更新周期 0.5 s |

已完成 STM32 Debug 编译、Android Debug 打包、36 项 Android 单元测试和 35 项串口协议与里程计测试。可在[依赖与测试说明](docs/dependencies.md)中找到复现入口。

**使用仿真前请核对标定。** Xacro 轮心间距为 117.5 mm，Gazebo 插件仍使用 450 mm 轮距和 100 mm 轮半径。实车建图前，请按雷达相对轮轴中点的安装位置核对 `base_link → lidar_link` 静态变换。详见[尺寸与标定](mechanical/README.md)。仓库包含 Nav2 仿真配置，实车自主导航尚未验证。

签名密钥、个人地图和构建产物不随仓库分发。各组件的许可和来源见[依赖说明](docs/dependencies.md)。
