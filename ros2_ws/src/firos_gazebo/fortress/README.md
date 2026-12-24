# WSL2 下用 Gazebo Fortress 做键盘建图

在 Ubuntu 22.04、ROS 2 Humble、WSLg 和 NVIDIA 显卡上测试。安装 ros-humble-ros-gz、ros-humble-xacro、ros-humble-robot-state-publisher、ros-humble-rviz2、ros-humble-slam-toolbox、ros-humble-nav2-map-server 和 ros-humble-teleop-twist-keyboard。保留完整仓库目录，在本目录运行。脚本从源码生成 ~/firos_sim_ws/mapping，使用 ROS 域 78、本机通信和独立的 Ignition 分区。不要同时启动两个建图实例。

```bash
# 终端一，等待 IMU=True 和 bias_ready=True
bash run.sh map
# 终端二
bash run.sh drive
# 终端三，在转弯时采样约 5 秒
bash run.sh compare
# 停车后保存到当前目录，自动加时间戳
bash run.sh save
```

英文输入法下用 i 前进、逗号倒车、j/l 左右转、k 停车。松键不会自动停车。退出前按 k，随后在各终端按 Ctrl+C。要复现原采样配置，用 bash run.sh baseline 代替第一条命令。

## 数据流

- 保持原场景不变，在生成的场景中固定 27 个环境物体。WSLg 的 OGRE1 雷达曾整圈只返回 0.12 m，此处图形界面用 OGRE1 和 D3D12，传感器服务端用 OGRE2 软件渲染。
- 轮轴中心的模拟 IMU 以 50 Hz 发布 /sim_imu。轮关节位置按每圈 1040 计数折算。轮半径 24 mm，轮距 128 mm。复用 firos_mcu_bridge 的 DifferentialOdometry，融合结果发布 /odom 和 odom 到 base_footprint_link 的 TF。Gazebo 原始差速里程计保留在 /odometry，轮速 TF 移到 /wheel_tf。
- SLAM Toolbox 用 /scan 和融合 TF 建图。compare 按仿真时间匹配最近的 Gazebo 车体真值，时间差小于 10 ms，分别计算两种里程计的平均绝对航向误差和平均位置距离。仅适用于本场景零位出生。真值不输入建图。仿真 IMU 没有标定实车的噪声和偏置。

## 2026-12-24 仿真记录

[键盘实测原图](../maps/my_map.png) 用每圈 180 点、5 Hz，更新门槛为 0.2 s、0.1 m、0.1 rad。转弯片段仿真时间 211.249 到 216.321 s，两组各匹配 255 帧。纯轮速和融合的平均绝对航向误差分别为 2.35° 和 0.055°，平均位置距离分别为 17.6 cm 和 1.58 cm。两种里程计实现不同，不能用这次结果推断实车精度。

[新配置短路线复测](corner.png) 用每圈 720 点、10 Hz，更新门槛为 0.09 s、0.05 m、0.05 rad。路线为直行约 2 m、右转约 90°、前进约 1.08 m、左转约 90°、直行约 1 m。原配置在三个直行段结束时 map 到 odom 的角度依次约为 1.6°、3.0°、3.6°。新配置两轮复测对应角度均接近 0°。这是 SLAM 相对里程计的修正量，不能单独用来证明地图绝对精度。两张图路线和覆盖范围不同，均未做导航验收。
