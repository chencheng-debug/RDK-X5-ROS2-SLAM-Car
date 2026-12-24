# FirosBot · 手机遥控建图小车 | ROS 2 SLAM Car

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)
[![YDLIDAR X2](https://img.shields.io/badge/YDLIDAR-X2-B45309?style=flat)](hardware/README.md)
[![SLAM Toolbox](https://img.shields.io/badge/SLAM-Toolbox-6B46A1?style=flat)](ros2_ws/src/firos_lidar_bridge)

**用手机开车，在 RDK X5 上实时建图。** 在 Android 上打开 SlamCar，通过蓝牙控制小车探索房间。在同一个应用里开始、暂停、继续建图，停车后点保存，等车载电脑回传结果。

**Drive with your phone and map a room on the RDK X5.** Use the SlamCar Android app to steer over Bluetooth, pause and resume mapping, and confirm that the robot saved your map. The repository includes the app, STM32 firmware and ROS 2 workspace.

**[中文完整指南](README.zh.md) · [English guide](README.en.md) · [物料清单 / BOM](BOM.md) · [硬件接线 / Wiring](hardware/README.md) · [部署 / Setup](docs/setup.md)**

## 物料清单 · Bill of Materials

| 物料 · Component | 实车选型 · Reference hardware | 数量 · Qty |
| --- | --- | ---: |
| 上位机 · Onboard computer | 地瓜机器人 RDK X5 | 1 |
| 下位机 · Chassis controller | 大疆 DJI RoboMaster 开发板 A 型 / Development Board Type A · STM32F427 | 1 |
| 差速底盘 · Chassis kit | [底盘套件 / Taobao](https://e.tb.cn/h.jBmDOWBFHggd2pR?tk=ekRP6q567I6) · 含驱动板、电机、驱动轮和万向轮 / Includes driver, motors, drive wheels and caster hardware | 1 套 / kit |
| 二维激光雷达 · 2D lidar | YDLIDAR X2 | 1 |
| 惯性测量单元 · IMU | 阿路比 LPMS-BE2 DK232 | 1 |
| 蓝牙串口模块 · Bluetooth UART | 汇承 HC-04 · Classic SPP / BLE | 1 |
| 串口转换模块 · Serial adapter | USB to TTL · RDK X5 ↔ STM32 UART7 | 1 |

**[查看详细 BOM、套件明细与替代选型 / Detailed BOM and alternatives](BOM.md)**

底盘按一套计，套内零件无需重复购买。供电、存储和安装件待补充。

Count the chassis kit once. Power, storage and mounting details are pending.

## 从摇杆到地图 · From joystick to map

| 操作 · Action | 实车上的行为 | What happens on the robot |
| --- | --- | --- |
| **遥控 · Drive** | 手机通过 SPP 或 BLE 直连底盘。STM32 根据两路编码器反馈分别调节轮速。 | Drive without Wi-Fi. Each wheel has its own encoder and PID loop. |
| **建图 · Map** | X5 的串口桥收到请求后，启动 X2 雷达、SLAM Toolbox 和局域网预览。 | Once the bridge is running, one tap starts the lidar, mapping and the local web viewer. |
| **暂停与继续 · Pause & resume** | 暂停时停止向地图加入新扫描，继续时沿用原来的建图会话。 | Pause scan intake and resume the same session without rebuilding the map. |
| **保存 · Save** | “已转发”只表示底盘收到了请求。X5 确认保存后，手机才显示成功。显式保存失败时可在原会话重试。 | The app distinguishes a forwarded request from a confirmed save. If the save service reports failure, the session stays open for a retry. |

[查看保存指令如何往返于手机、STM32 和 X5](docs/README.zh.md#从手机到地图文件) · [Follow a save request through all three systems](docs/README.en.md#how-map-saving-works)

## 无硬件体验 · Try it without hardware

在仓库根目录运行下面的命令。只需 Python 3，Windows 可用 `py -3` 替换 `python3`。

Run this from the repository root with Python 3. On Windows, you can use `py -3` instead of `python3`.

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

1. [模拟驾驶 · Try the joystick](http://127.0.0.1:8765/?transport=mock&connected=1) — 拖动摇杆，观察速度反馈。Move the joystick and watch the speed readout.
2. [模拟建图 · Try the mapping controls](http://127.0.0.1:8765/?transport=mock&connected=1&tab=slamPage) — 开始 → 暂停 → 继续 → 保存。Start, pause, resume and save.

模拟模式仅演示界面和状态反馈，不连接实车或生成地图。按 Ctrl+C 退出。

The demo simulates device responses. It never moves a robot or creates map files. Press Ctrl+C to stop the server.

## 实车适配 · Hardware integration

### YDLIDAR X2 × RDK X5

X2 直接接到 X5 排针，雷达无需 USB 转接板。UART1 读取扫描数据，PWM6 独立控制电机。启动建图时先让电机起转，再启动驱动。正常退出时关闭 PWM。原车在 10 kHz、38% 占空比下记录到约 **7.8 Hz** 的扫描频率。

The X5 reads scans over UART1 and drives the X2 motor through PWM6. The motor starts before the ROS 2 driver and stops on normal shutdown. The reference robot recorded **about 7.8 Hz** at 10 kHz and 38% duty, close to the 8 Hz target.

[接线与实测记录 / Wiring and scan rate](ros2_ws/src/firos_lidar_bridge/README.md) · [PWM 控制 / Motor control](ros2_ws/src/firos_lidar_bridge/firos_lidar_bridge/ydlidar_motor_pwm.py) · [X2 参数 / Driver settings](ros2_ws/src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml)

### LPMS-BE2 DK232 × STM32F427

STM32 通过循环 DMA 接收 IMU 二进制帧，校验后将偏航角、Z 轴角速度和两轮计数发给 X5。X5 用轮计数估算位移，用陀螺仪预测航向，再用相对偏航角修正。IMU 数据中断超过 **200 ms** 后，里程计切回轮编码器，恢复时重新对齐航向。轮速与陀螺仪推算的角速度偏差过大时，`/diagnostics` 会提示疑似打滑。

The STM32 validates IMU frames and forwards yaw, turn rate and wheel counts. The X5 estimates travel from the wheels and heading from the gyro and relative yaw. After a **200 ms** IMU timeout, odometry falls back to wheel encoders and realigns when IMU data returns. A persistent mismatch between wheel and gyro turn rates can flag possible slip in `/diagnostics`.

[帧解析 / IMU parser](stm32_firmware/USER/APP/imu/imu.c) · [里程计 / Odometry](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py) · [掉线恢复测试 / Recovery tests](ros2_ws/src/firos_mcu_bridge/test/test_odometry.py)

### 蓝牙遥控 · Bluetooth control

实车使用汇承 HC-04 双模模块。Android 端可选经典蓝牙 SPP 或 BLE。复现时可选兼容其中一种模式的串口透传模块，串口侧配置为 **9600 8N1**。使用 BLE 时还需匹配 GATT 服务与读写特征。

The reference HC-04 supports both Bluetooth Classic SPP and BLE. A compatible single-mode module works too. Match the app's transport, the UART settings and, for BLE, the GATT service and characteristics. The Android app handles Bluetooth and displays the controls in a WebView.

[Android 通信层 / Bluetooth implementation](android_app/app/src/main/java/com/slamcar/btremote/link) · [网页控制界面 / Web controls](android_app/app/src/main/assets/app_phone)

## 系统架构 · System architecture

[查看英文架构图 / View the English diagram](README.en.md#system-architecture)

```mermaid
flowchart TB
    phone["Android · SlamCar"] <-->|"蓝牙 SPP / BLE"| bt["HC-04"]
    bt <-->|"UART8 · 9600"| mcu["STM32F427 · FreeRTOS"]
    mcu -->|"双路 PWM"| wheels["左右驱动轮"]
    wheels -->|"编码器计数"| mcu
    imu["LPMS-BE2 DK232"] -->|"USART6 · 115200"| mcu
    mcu <-->|"UART7 ↔ USB-TTL · 115200"| bridge["RDK X5 · ROS 2 串口桥与建图管理"]
    bridge -->|"里程计 TF"| slam["SLAM Toolbox"]
    x2["YDLIDAR X2"] -->|"UART1"| driver["YDLIDAR ROS 2 驱动"]
    pwm["X5 雷达电机控制"] -->|"PWM6"| x2
    driver -->|"/scan"| slam
    slam -->|"/map"| view["局域网预览"]
    slam --> files["YAML 与栅格图像"]
```

## 在实车上跑一次 · Map a room

首次搭建请先阅读[部署指南](docs/setup.md)。以下命令适用于已完成接线、烧录和编译，且串口桥尚未运行的 X5。

For a fresh build, see the [setup guide](docs/setup.md). On a configured X5 with the workspace installed under `~/firos_ws`, start the bridge once.

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

1. **连接 · Connect** — 架空驱动轮，检查轮向、急停和断连停车。With the wheels lifted, verify direction, emergency stop and stopping on link loss.
2. **建图 · Map** — 在手机点“开始建图”，在可信局域网内访问 `http://<X5-IP>:8080/` 查看扫描与地图。Tap **开始建图** and open the viewer on a trusted LAN. The viewer has no login.
3. **保存 · Save** — 停稳后点“保存地图”，等状态 **3**，在 `~/firos_ws/maps/` 检查 YAML 和栅格图像。Stop the robot, tap **保存地图** and wait for state **3**. Check the timestamped YAML and image on the X5.

实车参数 · Reference settings — 24 mm wheel radius · 128 mm track · 1,040 counts/rev · 5 cm/map cell

## 源码与验证 · Code and verification

| 工程 · Project | 从哪里读起 · Entry points |
| --- | --- |
| [Android](android_app) | [摇杆与建图交互 / Controls](android_app/app/src/main/assets/app_phone/src/app.js) · [WebView 通信 / Bridge](android_app/app/src/main/assets/app_phone/src/bridge.js) |
| [STM32](stm32_firmware) | [底盘驱动 / Chassis](stm32_firmware/USER/APP/chassis/chassis.c) · [蓝牙指令 / Bluetooth](stm32_firmware/USER/APP/BlueTooth/bt_link.c) · [遥测 / Telemetry](stm32_firmware/USER/APP/odom/odom_link.c) |
| [ROS 2](ros2_ws) | [建图管理 / Mapping manager](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) · [雷达启动 / Lidar launch](ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py) |
| [模型与标定 / Model](mechanical) | [Xacro](ros2_ws/src/my_robot_description/urdf/mobile_base.xacro) · [RViz 预览 / Preview](docs/setup.md#rviz-模型预览) |

已完成 STM32 和 Android Debug 构建，36 项 Android 测试及 35 项串口协议与里程计测试通过。仓库包含 Nav2 仿真配置，实车自主导航尚未验证。

The STM32 and Android debug builds succeeded. All 36 Android tests and 35 protocol and odometry tests passed. The repository includes Nav2 simulation settings. Autonomous navigation on the physical robot remains unverified.

[中文文档](docs/README.zh.md) · [English documentation](docs/README.en.md) · [通信协议 / Protocol](docs/protocol.md) · [测试与依赖 / Tests and dependencies](docs/dependencies.md)
