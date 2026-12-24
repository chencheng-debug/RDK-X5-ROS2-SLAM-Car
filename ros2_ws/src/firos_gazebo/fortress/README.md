# WSL2 下用 Gazebo Fortress 做键盘建图

[项目首页](../../../../README.zh.md) · [ROS 2 模块](../../../README.md#仿真) · [场景与地图](../maps/README.md)

## 仿真场景

使用 [test_world2_2.sdf](../worlds/test_world2_2.sdf)。[prepare.py](prepare.py) 生成 `~/firos_sim_ws/mapping/fixed.sdf`，保留外墙、箱体、餐桌和圆柱的布局，固定 27 个可移动物体。小车从世界坐标原点出发，朝向 +X。建图时只使用传感器和里程计数据，场景俯视图仅用于对照。

<table>
  <tr>
    <td width="48%" align="center" valign="middle"><a href="gazebo.png"><img src="gazebo.png" width="100%" alt="Gazebo 中的餐桌、圆柱和箱体"></a></td>
    <td width="26%" align="center" valign="middle"><a href="world.svg"><img src="world.svg" width="100%" alt="场景俯视图，橙色箭头标出起点和朝向"></a></td>
    <td width="26%" align="center" valign="middle"><a href="../maps/my_map.png"><img src="../maps/my_map.png" width="100%" alt="键盘驾驶小车生成的占据栅格地图"></a></td>
  </tr>
  <tr>
    <td align="center"><strong>Gazebo Fortress</strong><br><a href="../worlds/test_world2_2.sdf">test_world2_2.sdf</a></td>
    <td align="center"><strong>场景轮廓 · 每格 1 米</strong><br><a href="world.svg">world.svg</a></td>
    <td align="center"><strong>建图结果 · 每格 5 厘米</strong><br><a href="../maps/my_map.yaml">YAML</a> · <a href="../maps/my_map.pgm">PGM</a> · <a href="../maps/my_map.png">PNG</a></td>
  </tr>
</table>

这次键盘建图使用每圈 720 点、10 Hz 的模拟雷达。地图为 276 × 415 格。[查看地图参数和加载说明](../maps/README.md)

## 启动与驾驶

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

建完整图时，先沿外墙走一圈，再检查箱体背面和两端的通道。回到起点附近后，对照 RViz 中的墙角、圆柱和桌腿，检查是否出现重影。按 `k` 停稳，等地图更新后再保存。

如果 Gazebo 窗口意外退出，而 RViz 中的雷达仍在更新，可在新终端接回正在运行的仿真。仅在原图形窗口已关闭时运行。

```bash
source /opt/ros/humble/setup.bash
export IGN_PARTITION=firos_map78 IGN_IP=127.0.0.1
export MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA
unset LIBGL_ALWAYS_SOFTWARE
ign gazebo -g --render-engine ogre
```

## 数据流

- 保持原场景不变，在生成的场景中固定 27 个环境物体。WSLg 的 OGRE1 雷达曾整圈只返回 0.12 m，此处图形界面用 OGRE1 和 D3D12，传感器服务端用 OGRE2 软件渲染。
- 轮轴中心的模拟 IMU 以 50 Hz 发布 /sim_imu。轮关节位置按每圈 1040 计数折算。轮半径 24 mm，轮距 128 mm。复用 firos_mcu_bridge 的 DifferentialOdometry，融合结果发布 /odom 和 odom 到 base_footprint_link 的 TF。Gazebo 原始差速里程计保留在 /odometry，轮速 TF 移到 /wheel_tf。
- SLAM Toolbox 用 /scan 和融合 TF 建图。compare 按仿真时间匹配最近的 Gazebo 车体真值，时间差小于 10 ms，分别计算两种里程计的平均绝对航向误差和平均位置距离。仅适用于本场景零位出生。真值不输入建图。仿真 IMU 没有标定实车的噪声和偏置。

## 2026-12-24 仿真记录

键盘建图基线用每圈 180 点、5 Hz，更新门槛为 0.2 s、0.1 m、0.1 rad。转弯片段仿真时间 211.249 到 216.321 s，两组各匹配 255 帧。纯轮速和融合的平均绝对航向误差分别为 2.35° 和 0.055°，平均位置距离分别为 17.6 cm 和 1.58 cm。两种里程计实现不同，不能用这次结果推断实车精度。

[新配置短路线复测](corner.png) 用每圈 720 点、10 Hz，更新门槛为 0.09 s、0.05 m、0.05 rad。路线为直行约 2 m、右转约 90°、前进约 1.08 m、左转约 90°、直行约 1 m。原配置在三个直行段结束时 map 到 odom 的角度依次约为 1.6°、3.0°、3.6°。新配置两轮复测对应角度均接近 0°。这是 SLAM 相对里程计的修正量，不能单独用来证明地图绝对精度。这段路线只覆盖局部，尚未做导航验收。
