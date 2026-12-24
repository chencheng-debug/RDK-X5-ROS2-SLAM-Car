# 实车部署与检查

以下操作面向一台新开发机或新工作空间。已有 X5 环境请先核对运行中的进程、串口和本机标定值，避免覆盖原工程。Windows 下建议把仓库克隆到纯英文路径，例如 `D:\projects\slamcar`。

## 1. 接线与上电检查

| 链路 | 连接 | 配置 |
| --- | --- | --- |
| STM32 ↔ 蓝牙串口模块 | PE1 为 UART8 TX，PE0 为 RX | 9600，8N1 |
| STM32 ↔ X5 USB 转串口 | PE8 为 UART7 TX，PE7 为 RX | 115200，8N1 |
| STM32 ↔ IMU | PG14 为 USART6 TX，PG9 为 RX | 115200，8N1 |
| X2 → X5 | TX 接物理 10 脚 UART1 RX，设备 `/dev/ttyS1` | 115200，单通道 |
| X5 → X2 电机控制 | 物理 32 脚 PWM6 接 M-C | 10 kHz，默认占空比 38% |

按模块规格核对供电、电平与引脚复用。串口 TX 接对端 RX，RX 接对端 TX，所有通信设备共地。电机与编码器引脚见[接线表](../hardware/wiring.md#电机与编码器)。上电前架空驱动轮，准备独立的断电手段；首次下地前验证方向、急停和断连停车。

## 2. STM32F427 固件

准备 CMake 3.22 或更高版本、Ninja 与 GNU Arm Embedded 工具链，确保 `arm-none-eabi-gcc` 在 PATH 中。从仓库根目录执行以下命令。

```bash
cd stm32_firmware
cmake --preset Debug
cmake --build --preset Debug
arm-none-eabi-size build/Debug/ros2_radar.elf
```

用与板卡和调试器匹配的工具烧录 `build/Debug/ros2_radar.elf`。仓库附有 ST-Link 与 DAPLink 的 OpenOCD 配置。CubeMX 工程入口为 `ros2_radar.ioc`，重新生成代码前请保留自定义 CMake 源文件列表。

[底盘参数](../stm32_firmware/USER/APP/chassis/chassis.h)使用毫米，[X5 参数](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml)使用米。更换车轮、编码器或减速箱后要同步修改两端。当前 [tuning.h](../stm32_firmware/USER/APP/chassis/tuning.h) 中上电速度为 0。

## 3. X5 实车工作空间

在 X5 上准备 ROS 2 Humble、colcon、ament、CMake、C++ 编译器、SLAM Toolbox、Nav2 地图服务工具，以及 Python 的 pyserial、NumPy、Matplotlib。使用板载 TROS 环境时执行下方的 setup 命令。若使用标准 ROS 2 Humble，请改为加载 `/opt/ros/humble/setup.bash`，并核对 PWM 驱动是否可用。

将仓库中的 `ros2_ws` 目录作为工作空间。可以将其单独复制为 `~/firos_ws`，也可以直接在仓库内构建。以下命令从仓库根目录执行。

```bash
source /opt/tros/humble/setup.bash
cd ros2_ws
ls -l /dev/serial/by-id/ /dev/ttyS1
ros2 pkg prefix slam_toolbox
ros2 pkg prefix nav2_map_server
```

检查 [mcu_uart.yaml](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) 中的 `port`。USB 转串口设备名可能不同，优先填写板上实际的稳定设备路径。确认用户有串口权限，并检查 PWM6 的设备路径与所用内核匹配。PWM 节点在无法直接写入时会尝试 `sudo -n tee`，请按板卡环境配置必要权限，避免授予不受限的提权权限。

### 安装雷达 SDK

驱动需要 `ydlidar_sdk` 的 CMake 包。已安装时可跳过。下面将板上使用的 SDK 版本编译到用户目录，源码放在 ROS 工作空间之外。

```bash
git clone https://github.com/YDLIDAR/YDLidar-SDK.git "$HOME/YDLidar-SDK"
git -C "$HOME/YDLidar-SDK" checkout e008f32ed7477c6351b49e2215f8fc5a797b8959
cmake -S "$HOME/YDLidar-SDK" -B "$HOME/YDLidar-SDK/build" \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DBUILD_SHARED_LIBS=OFF
cmake --build "$HOME/YDLidar-SDK/build" -j2
cmake --install "$HOME/YDLidar-SDK/build"
export CMAKE_PREFIX_PATH="$HOME/.local:${CMAKE_PREFIX_PATH:-}"
```

### 构建并启动

继续在工作空间根目录执行。先构建实车需要的三个包，仿真依赖可以以后安装。

```bash
colcon build --symlink-install --packages-select \
  ydlidar_ros2_driver firos_lidar_bridge firos_mcu_bridge
source install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

保留该终端，在另一个已加载相同环境的终端检查话题。先核对里程计与 IMU，然后在手机点“开始建图”并检查扫描、地图及坐标变换。日常启动、诊断和手动导出地图的命令见 [X5 终端命令速查](commands.zh.md)。

```bash
ros2 topic echo /odom --once
ros2 topic echo /imu/data_raw --once
ros2 topic echo /diagnostics --once
ros2 topic echo /mapping_state --qos-reliability reliable --qos-durability transient_local --once
ros2 topic hz /scan
# 用 Ctrl+C 结束频率统计，再查看地图和 TF
ros2 topic echo /map --once --field info
ros2 run tf2_ros tf2_echo odom base_link
```

预期 TF 链为 `map → odom → base_link → lidar_link`。实车由串口桥提供动态里程计，不要同时开启静态 odom。单独调试雷达时，可在桥接建图进程未运行且小车静止的前提下使用 `ros2 launch firos_lidar_bridge lidar_slam.launch.py publish_static_odom:=true`。

实车建图以驱动轮轴中点为参考点。轮轴距车尾 25 mm，雷达中心距车尾 55 mm，因此 `lidar_mount_tf` 的 X 为 +0.030 m。独立预览模型的 `base_link` 位于车身中心，车长 144 mm 时雷达的 X 为 −0.017 m。两者描述同一安装位置，建图时只让一个节点发布 `base_link → lidar_link`。

预览服务监听所有网络接口的 8080 端口，没有登录验证。只在可信局域网中运行，不要映射到公网。预览目录固定为 `~/firos_ws/radar`，地图默认保存到 `~/firos_ws/maps`，即使源码目录另有名称也一样。

### 实车里程计校准与检查

启动串口桥并收到有效遥测后，先把小车静置约 3 秒。查看 `/diagnostics` 中的 `used_imu`、`stationary` 和 `gyro_bias_ready`。三者都为 True 时，桥接节点已用连续 2 秒的静止数据估计陀螺 Z 轴零偏，并保持静止航向。起步后 `stationary` 应变为 False。原始 `/imu/data_raw` 保持不变。若 IMU 失效，航向暂由轮差估计，恢复后重新校准。

在地面标出 1 米，低速直行后倒回起点。`/odom` 的 `twist.twist.linear.x` 前进为正，倒车为负。分别记录里程计与地图中的起终点，也检查原地转一圈后轴心的位移。可用 `ros2 run tf2_ros tf2_echo map base_link` 查看经雷达修正的位姿。SLAM Toolbox 通过 `map → odom` 修正地图位姿，局部 `/odom` 保持连续。

若轮差与 IMU 的角速度持续不符，查看 `slip_active`、`reduced_frames` 和 `distance_scale`。默认持续 0.12 秒后最多减少该帧 75% 的估计位移，不改变电机控制。两轮同速空转无法靠角速度差识别。若正常转弯时频繁触发，先检查轮距、IMU 方向和时延，可将 [mcu_uart.yaml](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) 的 `slip_max_reduction` 设为 0.0 进行对照。更改参数后重新构建对应包并重启节点。

## 4. 遥控端

电脑和手机任选一个。电脑按[网页遥控步骤](../README.zh.md#在电脑上运行网页遥控器)启动本地页面，通过 Web Serial 或 Web Bluetooth 连接底盘，可以跳过 Android 构建。

### Android App

使用 JDK 17、Android SDK 34 和 Gradle 8.9。用 Android Studio 打开 [android_app](../android_app)，或从仓库根目录运行以下命令。Windows 使用 `gradlew.bat`，首次构建需下载依赖。

```bash
cd android_app
./gradlew :app:testDebugUnitTest :app:assembleDebug
```

将 `app/build/outputs/apk/debug/app-debug.apk` 安装到 Android 8.0 或更高版本的测试手机。按系统提示授权附近设备，旧版 Android 扫描可能还需定位权限。经典蓝牙模块使用 SPP，BLE 模块使用相应 GATT 通道。手机界面嵌入 WebView，单独打开 HTML 时无法使用 Android 原生蓝牙桥。

如果 Windows 下测试报 `ClassNotFoundException` 或构建工具停在编译器检测，请先在纯英文目录重新构建。发布签名请自行保管。

## RViz 模型预览

在有图形界面的 ROS 2 环境中安装 RViz2、xacro、robot_state_publisher 和 joint_state_publisher_gui。加载 ROS 环境后，从仓库根目录运行以下命令。

```bash
cd ros2_ws
colcon build --symlink-install --packages-select firos_description
source install/setup.bash
ros2 launch firos_description display.launch.xml
```

修改 [mobile_base.xacro](../ros2_ws/src/firos_description/urdf/mobile_base.xacro) 后重新启动 launch，让节点重新解析模型。若使用普通安装模式，需要先重新构建该包。Xacro 长度单位是米。只看模型时无需启动雷达、串口桥或 Gazebo。

旧版工作空间的模型包已改名。请在新终端加载 ROS 环境，按上面的包名重新构建。Gazebo 和 Nav2 入口见[仿真启动说明](../ros2_ws/README.md#仿真)。[底盘标定表](../hardware/calibration.md)列出了轮距、轮半径和雷达安装位置的换算方法。

## 常见问题

| 现象 | 优先检查 |
| --- | --- |
| 手机已连接但无反馈 | 蓝牙模块串口侧是否为 9600，PE0/PE1 收发线是否接反 |
| 没有里程计 | USB 转串口设备名、串口权限、占用情况、UART7 的 115200 和双向接线 |
| 建图中没有扫描 | 雷达供电、UART1、PWM6、驱动日志和 `/scan` |
| 扫描正常但地图不更新 | 检查暂停状态、TF 链、里程计时间戳和雷达安装偏移 |
| 预览打不开 | 确认已开始建图，检查 8080 端口占用和局域网连通性 |
| 停止后找不到地图 | 核对 X5 系统时间、日志中的保存路径和保存结果。单独的停止状态不保证保存成功 |
