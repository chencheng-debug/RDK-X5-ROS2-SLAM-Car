# RDK X5 · ROS 2 Humble

实车启动入口是 [mcu_bridge.launch.py](src/firos_mcu_bridge/launch/mcu_bridge.launch.py)。它启动串口桥和建图管理器。手机请求建图后，管理器再启动雷达、SLAM Toolbox 和网页预览。

| 包 | 使用场景 | 入口 |
| --- | --- | --- |
| [firos_mcu_bridge](src/firos_mcu_bridge) | 实车串口、轮式里程计、IMU、建图状态 | [串口参数](src/firos_mcu_bridge/config/mcu_uart.yaml) · [建图管理](src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) |
| [firos_lidar_bridge](src/firos_lidar_bridge) | X2 电机 PWM、TF、SLAM、预览 | [实车 launch](src/firos_lidar_bridge/launch/lidar_slam.launch.py) · [建图参数](src/firos_lidar_bridge/config/slam_toolbox_real.yaml) |
| [ydlidar_ros2_driver](src/ydlidar_ros2_driver) | 读取雷达并发布扫描 | [X2 实车配置](src/firos_lidar_bridge/config/ydlidar_x2_gpio.yaml) |
| [my_robot_description](src/my_robot_description) | 在 RViz 查看 URDF 和关节 | [模型入口](src/my_robot_description/urdf/my_robot.urdf.xacro) |
| [my_robot_bringup](src/my_robot_bringup) | Gazebo 场景和 Nav2 仿真 | [仿真启动文件](src/my_robot_bringup/launch) |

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

已由手机启动建图时，无需再手动启动雷达。管理器通过 `/mcu_mode` 接收请求，通过 `/mapping_state` 发布实际状态，串口桥将结果送回 STM32。地图默认写入 `~/firos_ws/maps/`。

## 无硬件测试

在本目录运行串口协议与差速里程计测试，只需 Python 3。

```bash
cd src/firos_mcu_bridge
python3 -m unittest discover -s test
```

[RViz 模型预览](../docs/setup.md#rviz-模型预览) · [第三方来源](../docs/dependencies.md)
