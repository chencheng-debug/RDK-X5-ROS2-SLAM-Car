# RDK X5 · ROS 2 Humble

[项目首页](../README.zh.md) · [X5 终端命令速查](../docs/commands.zh.md) · [X5 command reference](../docs/commands.md) · [实车部署](../docs/setup.md) · [仿真建图](#仿真)

实车启动入口是 [mcu_bridge.launch.py](src/firos_mcu_bridge/launch/mcu_bridge.launch.py)。它启动串口桥和建图管理器。手机请求建图后，管理器再启动雷达、SLAM Toolbox 和网页预览。

| 包 | 使用场景 | 入口 |
| --- | --- | --- |
| [firos_mcu_bridge](src/firos_mcu_bridge) | 实车串口、轮式里程计、IMU、建图状态 | [串口参数](src/firos_mcu_bridge/config/mcu_uart.yaml) · [建图管理](src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) |
| [firos_lidar_bridge](src/firos_lidar_bridge) | X2 电机 PWM、TF、SLAM、预览 | [实车 launch](src/firos_lidar_bridge/launch/lidar_slam.launch.py) · [建图参数](src/firos_lidar_bridge/config/slam_toolbox_real.yaml) |
| [ydlidar_ros2_driver](src/ydlidar_ros2_driver) | 读取雷达并发布扫描 | [X2 实车配置](src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml) |
| [firos_description](src/firos_description) | 在 RViz 查看 URDF 和关节 | [模型入口](src/firos_description/urdf/firosbot.urdf.xacro) |
| [firos_gazebo](src/firos_gazebo) | Gazebo 场景和 Nav2 仿真 | [仿真启动文件](src/firos_gazebo/launch) |

## 实车数据流

```text
STM32  →  mcu_uart_node  →  /odom + /imu/data_raw + odom → base_link
X2     →  雷达驱动        →  /scan
/scan + TF               →  SLAM Toolbox  →  /map + map → odom
```

X5 的里程计模块使用轮计数，并可用 MCU 偏航角修正航向。SLAM Toolbox 通过 TF 获取里程计位姿。启动建图后，检查 `map → odom → base_link → lidar_link` 是否连续。

## 在工作空间根目录运行

先按[部署指南](../docs/setup.md)安装雷达 SDK 和依赖。以下命令只构建三个实车包。

```bash
source /opt/tros/humble/setup.bash
colcon build --symlink-install --packages-select ydlidar_ros2_driver firos_lidar_bridge firos_mcu_bridge
source install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

已由手机启动建图时，无需再手动启动雷达。管理器通过 `/mcu_mode` 接收开始、暂停、继续和停止请求，通过 `/map_save_request` 接收保存请求，通过 `/mapping_state` 发布实际状态，串口桥将结果送回 STM32。地图默认写入 `~/firos_ws/maps/`。

## 仿真

在 WSL2 上复现首页的建图结果，请使用 [Gazebo Fortress 键盘建图指南](src/firos_gazebo/fortress/README.md)。该入口从 [test_world2_2.sdf](src/firos_gazebo/worlds/test_world2_2.sdf) 生成静态副本，接入与 X5 共用的 IMU 融合里程计。[查看场景与地图](src/firos_gazebo/maps/README.md)

### 其他 ROS 2 启动方式

仅预览模型请用 [RViz](../docs/setup.md#rviz-模型预览)。在安装好 Gazebo、ros_gz、SLAM Toolbox 和 Nav2 的 ROS 2 工作空间中，可从 `ros2_ws/` 构建仿真包。

```bash
colcon build --symlink-install --packages-select firos_description firos_gazebo
source install/setup.bash
ros2 launch firos_gazebo simulation.launch.xml
```

每个入口都会启动 Gazebo 和 RViz。一次只选一个，按需替换上面的文件名。

| 启动文件 | 用途 |
| --- | --- |
| [simulation.launch.xml](src/firos_gazebo/launch/simulation.launch.xml) | 加载场景和小车 |
| [mapping.launch.xml](src/firos_gazebo/launch/mapping.launch.xml) | 加载场景并用 SLAM Toolbox 建图 |
| [navigation.launch.xml](src/firos_gazebo/launch/navigation.launch.xml) | 使用[自备静态地图](src/firos_gazebo/maps/README.md)和 Nav2 |
| [slam_nav.launch.xml](src/firos_gazebo/launch/slam_nav.launch.xml) | 在仿真中同时运行建图和导航 |

从旧版迁移时，`my_robot_description` 改为 `firos_description`，`my_robot_bringup` 的仿真入口移到 `firos_gazebo`。Gazebo 模型名改为 `firosbot`，直接订阅 Gazebo 话题的脚本应将 `/model/my_robot/` 更新为 `/model/firosbot/`。ROS 侧话题名与实车启动命令保持不变。

URDF 和 Gazebo 差速插件共用 [mobile_base.xacro](src/firos_description/urdf/mobile_base.xacro) 中的轮半径（24 mm）和轮距（128 mm）。改装后还要核对 Nav2 的局部和全局轮廓，见[底盘标定](../hardware/calibration.md)。

## 无硬件测试

在本目录运行串口协议与差速里程计测试，只需 Python 3。

```bash
cd src/firos_mcu_bridge
python3 -m unittest discover -s test
```

[RViz 模型预览](../docs/setup.md#rviz-模型预览) · [第三方来源](../docs/dependencies.md)
