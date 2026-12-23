# RDK X5 · ROS 2 SLAM 小车

用 Android 手机遥控差速小车，让 RDK X5 根据轮式里程计、IMU 和 YDLIDAR X2 激光扫描构建二维地图。手机可以发起、暂停、继续和保存建图，局域网浏览器可以查看实时扫描与地图。

**第一次运行**　先看 [实车部署与检查](docs/setup.md)，再看 [通信与建图状态](docs/protocol.md)。只想查看模型时，可以直接跳到 [RViz 模型预览](docs/setup.md#rviz-模型预览)。

```mermaid
flowchart LR
    A["Android · SlamCar"] <-->|"SPP / BLE"| B["蓝牙串口模块"]
    B <-->|"UART8 · 9600"| C["STM32F427 · FreeRTOS"]
    C --> D["左右轮电机"]
    E["编码器 + IMU"] --> C
    C <-->|"UART7 · USB 转串口 · 115200"| F["RDK X5 · ROS 2 Humble"]
    G["YDLIDAR X2"] -->|"/scan"| H["SLAM Toolbox"]
    F -->|"里程计与 TF"| H
    F -->|"PWM 控速"| G
    H --> I["地图文件与网页预览"]
```

## 工程入口

| 目录 | 负责什么 | 从哪里开始 |
| --- | --- | --- |
| [stm32_firmware](stm32_firmware) | STM32F427、FreeRTOS、轮速闭环、IMU、蓝牙与里程计通信 | [底盘参数](stm32_firmware/USER/APP/chassis/chassis.h) · [调参](stm32_firmware/USER/APP/chassis/tuning.h) · [电机接线](stm32_firmware/接线.txt) |
| [ros2_ws/src](ros2_ws/src) | X5 串口桥、里程计、雷达驱动、建图管理和网页预览 | [串口与底盘配置](ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) · [雷达配置](ros2_ws/src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml) · [SLAM 参数](ros2_ws/src/firos_lidar_bridge/config/slam_toolbox_real.yaml) |
| [android_app](android_app) | Android 原生蓝牙通信、WebView 遥控界面、建图控制和状态回传 | [手机界面](android_app/app/src/main/assets/app_phone) · [蓝牙实现](android_app/app/src/main/java/com/slamcar/btremote/link) |
| [my_robot_description](ros2_ws/src/my_robot_description) · [my_robot_bringup](ros2_ws/src/my_robot_bringup) | Xacro 模型、RViz、Gazebo 场景与 Nav2 仿真配置 | [底盘模型](ros2_ws/src/my_robot_description/urdf/mobile_base.xacro) · [仿真启动文件](ros2_ws/src/my_robot_bringup/launch) |

## 已部署环境下启动实车

以下命令适用于已安装依赖、已编译工作空间且未运行桥接节点的 X5。首次安装请按[部署说明](docs/setup.md)操作。

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

1. 先架空驱动轮，确认上电后轮子静止。打开 SlamCar，授权蓝牙并连接车上的模块。
2. 选择“开始建图”。X5 的建图管理节点会启动雷达、SLAM Toolbox 和预览服务，无需另开一套雷达进程。
3. 在可信局域网打开 `http://<X5的IP>:8080/`。确认有扫描和地图更新后，再低速遥控小车移动。
4. 选择“保存地图”，等待状态变为 **3**，再到 X5 的 `~/firos_ws/maps/` 核对同名 YAML 和地图图像。保存成功后本次建图结束。

## 参数与验证范围

| 项目 | 当前配置 |
| --- | --- |
| 实车轮半径 / 左右轮中心距 | 24 mm / 128 mm，固件与 X5 里程计配置一致 |
| 编码器 | 每轮一圈 1040 计数，13 × 4 × 20 |
| 雷达 | X2，串口 115200，目标频率 8 Hz，量程配置 0.12–6 m |
| 地图 | SLAM Toolbox 异步建图，0.05 m/格，配置更新周期 0.5 s |

本次整理验证了 STM32 Debug 编译、Android Debug 打包、36 项 Android 单元测试及 25 项串口协议与里程计测试。没有重新烧录、上车行驶或验证自主导航。

**仿真参数待校准。** 当前 Xacro 轮心间距按车宽和轮宽计算为 117.5 mm，Gazebo 差速插件仍使用 450 mm 轮距和 100 mm 轮半径。实车启动文件中的 `base_link → lidar_link` 为零偏移。复现实车前请按实际安装位置核对外参。模型显示、仿真和实车参数应分别检查。

## 仓库范围

这里保留三端源码、工程配置、仿真资源和驱动许可证。签名密钥、个人地图、调试日志及编译产物不随仓库分发。第三方来源与版本见[依赖说明](docs/dependencies.md)。
