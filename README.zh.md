# FirosBot · RDK X5 激光建图小车

简体中文 | [English](README.md)

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)

我用一套双轮差速底盘、大疆 RoboMaster A 型开发板和地瓜机器人 RDK X5 做了这台小车。STM32 负责两侧轮速控制，X5 用 YDLIDAR X2 和 SLAM Toolbox 建二维地图。

<table>
  <tr>
    <td width="36%"><a href="docs/images/firosbot.jpg"><img src="docs/images/firosbot.jpg" alt="FirosBot 实车上的 YDLIDAR X2、RDK X5 和 RoboMaster A 型开发板" width="100%"></a></td>
    <td width="64%"><a href="docs/images/firosbot-rviz.png"><img src="docs/images/firosbot-rviz.png" alt="RViz 中的双轮差速底盘、前支撑轮和雷达" width="100%"></a></td>
  </tr>
  <tr>
    <td align="center">FirosBot 实车</td>
    <td align="center">RViz 中的简化 URDF 模型（调整轮距前）</td>
  </tr>
</table>

我给车写了一个 Android 遥控器 [SlamCar](android_app/README.md)。启动 X5 上的串口桥后，就可以拿着手机边开车边建图。走到一半可以暂停，继续时沿用刚才的地图。停稳后点“保存地图”，手机会等 X5 写完文件再显示“地图已保存”。

| 本页目录 | 常用文档 |
| --- | --- |
| [1. Gazebo 仿真建图](#1-gazebo-仿真建图) | [启动仿真与键盘控制](ros2_ws/src/firos_gazebo/fortress/README.md) |
| [2. 硬件清单](#2-硬件清单) | [物料清单](BOM.md) |
| [3. 接线和调试](#3-接线和调试) | [接线](hardware/wiring.md) |
| [4. 电脑网页遥控](#4-在电脑上运行网页遥控器) | [编译与部署](docs/setup.md) |
| [5. 用实车建图](#5-用实车建图) | [X5 终端命令速查](docs/commands.zh.md) |
| [6. 源码](#6-源码) | [通信协议](docs/protocol.md) |
| [7. 致谢](#7-致谢) | [模型与标定](hardware/calibration.md) |

## 1. Gazebo 仿真建图

仿真使用 Gazebo Fortress 加载 [`test_world2_2.sdf`](ros2_ws/src/firos_gazebo/worlds/test_world2_2.sdf) 的静态副本。[准备脚本](ros2_ws/src/firos_gazebo/fortress/prepare.py)固定了场景中 27 个可移动物体。小车用编码器估算行驶距离，用 IMU 估算航向，SLAM Toolbox 结合里程计和模拟雷达扫描生成地图。

<table>
  <tr>
    <td width="48%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/fortress/gazebo.png"><img src="ros2_ws/src/firos_gazebo/fortress/gazebo.png" width="100%" alt="Gazebo 中的餐桌、圆柱和箱体"></a></td>
    <td width="26%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/fortress/world.svg"><img src="ros2_ws/src/firos_gazebo/fortress/world.svg" width="100%" alt="场景俯视图，橙色箭头标出起点和朝向"></a></td>
    <td width="26%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/maps/my_map.png"><img src="ros2_ws/src/firos_gazebo/maps/my_map.png" width="100%" alt="键盘驾驶小车生成的占据栅格地图"></a></td>
  </tr>
  <tr>
    <td align="center"><strong>Gazebo Fortress</strong><br><a href="ros2_ws/src/firos_gazebo/worlds/test_world2_2.sdf">test_world2_2.sdf</a></td>
    <td align="center"><strong>场景轮廓 · 每格 1 米</strong><br><a href="ros2_ws/src/firos_gazebo/fortress/world.svg">world.svg</a></td>
    <td align="center"><strong>建图结果 · 每格 5 厘米</strong><br><a href="ros2_ws/src/firos_gazebo/maps/my_map.yaml">YAML</a> · <a href="ros2_ws/src/firos_gazebo/maps/my_map.pgm">PGM</a> · <a href="ros2_ws/src/firos_gazebo/maps/my_map.png">PNG</a></td>
  </tr>
</table>

这次用键盘驾驶小车，模拟雷达每圈采样 720 点，频率为 10 Hz。保存的地图为 **276 × 415 格**。雷达从桌面下方扫过，图中四个小黑点对应四条桌腿。黑色表示障碍物，白色表示空闲，灰色表示未知。

- [启动仿真与键盘控制](ros2_ws/src/firos_gazebo/fortress/README.md)
- [地图与保存说明](ros2_ws/src/firos_gazebo/maps/README.md)
- [ROS 2 模块](ros2_ws/README.md)

## 2. 硬件清单

| 部件 | 这台车用的型号 | 数量 |
| --- | --- | ---: |
| 上位机 | 地瓜机器人 RDK X5 | 1 |
| 下位机 | 大疆 RoboMaster 开发板 A 型，STM32F427 | 1 |
| 差速底盘 | [底盘套件](https://e.tb.cn/h.jBmDOWBFHggd2pR?tk=ekRP6q567I6)，含 TB6612、两台编码器电机、驱动轮和万向轮 | 1 套 |
| 激光雷达 | YDLIDAR X2 | 1 |
| IMU | 阿路比 LPMS-BE2 DK232 | 1 |
| 蓝牙串口模块 | 汇承 HC-04，支持经典蓝牙 SPP 和 BLE | 1 |
| 串口转换模块 | USB 转 TTL，连接 X5 和 STM32 的 UART7 | 1 |

底盘套件里的零件不用重复买。[BOM](BOM.md) 里列了电机减速比、轮径和替代模块的要求。电池、供电、存储和安装件还没列全。

## 3. 接线和调试

**雷达直接接 X5。** X2 的 TX 接排针第 10 脚，M-C 接第 32 脚。UART1 读扫描数据，PWM6 控制电机。我的这台 X2 在 10 kHz、38% 占空比下，扫描频率约为 **7.8 Hz**。换雷达后可以用 `ros2 topic hz /scan` 实测。[接线和调速](hardware/wiring.md#ydlidar-x2)

**IMU 接 STM32。** [固件](stm32_firmware/USER/APP/imu/imu.c)用循环 DMA 接收 LPMS-BE2 的数据，把偏航角、Z 轴角速度和两轮计数一起发给 X5。[里程计](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py)用轮子估算行程，用陀螺仪和相对偏航角估算转向。超过 200 ms 没有有效 IMU 数据时，先用左右轮行程差算转角，恢复后重新对齐航向。[静止校准与打滑检查](docs/setup.md#实车里程计校准与检查)

**手机通过蓝牙直连底盘。** 遥控不需要 Wi-Fi。换成单模串口透传模块也可以，在 App 里选 SPP 或 BLE。模块串口侧用 9600 8N1，BLE 还要匹配 GATT 服务和特征。看实时地图需要和 X5 在同一局域网。

```mermaid
flowchart TB
    phone["SlamCar · Android / 电脑浏览器"] <-->|"蓝牙 SPP / BLE"| bt["HC-04"]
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

<a name="在电脑上运行网页遥控器"></a>

## 4. 在电脑上运行网页遥控器

[下载源码 ZIP](https://github.com/chencheng-debug/RDK-X5-ROS2-SLAM-Car/archive/refs/heads/main.zip) 并解压。进入能看到 `android_app` 的仓库根目录，在这里打开终端。只需 Python 3 和浏览器，无需安装 Android Studio 或 ROS 2。

Windows PowerShell

```powershell
py -3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

macOS / Linux

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

保留终端，在**运行命令的电脑上**用桌面版 Chrome 打开下面任一入口。先启动服务，直接双击 `index.html` 可能无法加载脚本。

| 入口 | 怎么用 |
| --- | --- |
| [模拟驾驶](http://127.0.0.1:8765/?transport=mock&connected=1) · [模拟建图](http://127.0.0.1:8765/?transport=mock&connected=1&tab=slamPage) | 无需蓝牙和实车。摇杆、状态和保存反馈都是模拟的，不会生成地图。 |
| [经典蓝牙 SPP](http://127.0.0.1:8765/?transport=serial&baud=9600&tab=connectionPage) | 先在系统蓝牙设置配对 HC-04。点“扫描 / 刷新”，授权对应的蓝牙串口，再点“连接”。Windows 若列出两个 COM 口，选传出端口。 |
| [低功耗蓝牙 BLE](http://127.0.0.1:8765/?transport=ble&tab=connectionPage) | 点“扫描 / 刷新”，在浏览器弹窗中选模块的 BLE 设备，再点“连接”。设备须支持匹配的 GATT 写入和通知特征。 |

**连接实车前**先断开手机 App，架空驱动轮。连接后在“记录”页确认持续收到车端数据，再验证急停和断连停车。结束时先停车、断开网页连接，再按 `Ctrl+C` 关闭本地服务。

浏览器和系统需支持对应的 [Web Serial](https://developer.chrome.com/blog/bluetooth-rfcomm-updates-web-serial) 或 [Web Bluetooth](https://developer.chrome.com/docs/capabilities/bluetooth)。连接页显示“浏览器模拟”或“不可用”时，先检查“链路日志”。[网页端排查与串口设置](android_app/README.md#电脑浏览器连接实车)

电脑的 `8765` 是遥控页面。要生成真实地图，继续启动下方 X5 串口桥。X5 的 `8080` 只用于预览扫描和地图。

## 5. 用实车建图

第一次装车请先按[部署指南](docs/setup.md)接线、烧录并编译实车包。遥控端可选 Android App 或电脑网页。以下命令假设 X5 已装好 TROS Humble，工作空间在 `~/firos_ws`，串口桥还没启动。

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

让这个终端保持运行。收到开始建图指令后，X5 会自动启动雷达和 SLAM，无需再开一次 `lidar_slam.launch.py`。要检查 IMU 校准、扫描频率或保存状态，在第二个终端按 [X5 命令速查](docs/commands.zh.md)操作。

1. 先架空驱动轮，连接蓝牙，检查轮向、急停和断连停车。放回地面后让小车静置约 3 秒，检查 IMU 零偏校准。
2. 在遥控端点“开始建图”。X5 会依次启动雷达电机、驱动、SLAM Toolbox 和预览服务。在可信局域网打开 `http://<X5-IP>:8080/`，确认扫描和地图都在更新。预览没有登录验证。
3. 停稳后点“保存地图”。如果只看到“已转发”，说明 STM32 收到了命令。等 X5 回传状态 `3`，再到 `~/firos_ws/maps/` 查看同名的 YAML 和栅格图像。[保存过程与状态码](docs/protocol.md#保存地图)

## 6. 源码

| 目录 | 内容 |
| --- | --- |
| [stm32_firmware](stm32_firmware/README.md) | FreeRTOS、轮速 PID、编码器、IMU 和串口通信 |
| [ros2_ws](ros2_ws/README.md) | X5 串口桥、里程计、X2 驱动、建图管理、RViz 和 Gazebo |
| [android_app](android_app/README.md) | Android 蓝牙连接和 WebView 控制界面 |

STM32、X5、URDF 和 Gazebo 都按 **24 mm 轮半径、128 mm 轮距** 配置。实车编码器每轮转一圈计 1040 次。换底盘时可按[标定表](hardware/calibration.md)核对。Nav2 目前只有仿真配置，实车自主导航尚未验证。

- [依赖、测试和第三方源码](docs/dependencies.md)
- [在 RViz 查看模型](docs/setup.md#rviz-模型预览)
- [常见问题](docs/setup.md#常见问题)

## 7. 致谢

我参考了 Edouard Renard 的《[ROS 2 from Scratch](https://github.com/PacktPublishing/ROS-2-from-Scratch/tree/main/ch13/my_robot_description/urdf)》第 13 章来搭建 URDF 和 Gazebo 模型，再按这台车的尺寸调整了轮轴和雷达的位置。[配套代码的 MIT 许可](ros2_ws/src/firos_description/LICENSE.Packt.txt)
