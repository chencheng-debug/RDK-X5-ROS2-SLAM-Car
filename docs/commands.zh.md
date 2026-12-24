# RDK X5 终端命令速查

[项目首页](../README.zh.md) · [English](commands.md) · [首次部署](setup.md) · [接线](../hardware/wiring.md)

适用于已在 `~/firos_ws` 编译好实车包的 X5。日常用手机建图只需启动一次串口桥，可以跳过手动导出和雷达独立测试。

## 终端 1 · 启动实车

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

保持这个终端运行。[启动文件](../ros2_ws/src/firos_mcu_bridge/launch/mcu_bridge.launch.py)会启动两个节点。

- `mcu_uart_node` 通过 USB 转 TTL 读取 STM32 的轮计数和 IMU 数据，发布里程计，并把建图状态回传给 STM32。
- `mapping_manager` 等待手机经 STM32 发来的指令。点“开始建图”后，它会启动 [X2 电机、驱动、SLAM Toolbox 和网页预览](../ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py)。**不要再手动启动同一套雷达程序。**

## 终端 2 · 检查底盘和 IMU

另开一个 SSH 终端。每个新终端都要加载环境，后面的命令按需单独执行。

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 node list
ros2 topic echo /diagnostics --once
```

| 要检查什么 | 命令 |
| --- | --- |
| USB 串口与雷达串口 | `ls -l /dev/serial/by-id/ /dev/ttyS1` |
| 当前可见的话题 | `ros2 topic list` |
| 里程计的位置、朝向和速度 | `ros2 topic echo /odom --once` |
| IMU 偏航姿态和 Z 轴角速度 | `ros2 topic echo /imu/data_raw --once` |
| 里程计或 IMU 更新频率 | `ros2 topic hz /odom` 或 `ros2 topic hz /imu/data_raw` |

收到有效数据后让车静置约 3 秒，再看 `/diagnostics`。`used_imu`、`stationary` 和 `gyro_bias_ready` 同时为 `True`，表示里程计正在使用 IMU，车处于静止状态，陀螺仪零偏已校准。没收到轮计数时，先核对[串口配置](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml)里的 `port` 和设备路径。

行驶时，`slip_active` 表示轮差与陀螺仪的角速度不一致，可能发生打滑。`distance_scale` 小于 1 才表示本帧估计位移被缩小，`reduced_frames` 统计累计补偿帧数。两轮同速空转可能检测不到。[标定与对照测试](setup.md#实车里程计校准与检查)

## 开始建图后检查扫描和定位

在手机上点“开始建图”，等几秒再逐条检查。`ros2 topic hz` 和 `tf2_echo` 会持续输出，在终端 2 按 `Ctrl+C` 结束当前检查。

| 命令 | 怎么看结果 |
| --- | --- |
| `ros2 topic hz /scan` | 这台 X2 在 10 kHz、38% 占空比下约 7.8 Hz，换雷达后以实测为准。 |
| `ros2 topic echo /map --once --field info` | 只读分辨率、尺寸和原点等元数据，避免打印整张栅格图。 |
| `ros2 run tf2_ros tf2_echo odom base_link` | 查看轮计数与 IMU 算出的局部位姿。 |
| `ros2 run tf2_ros tf2_echo map base_link` | 查看 SLAM 修正后的小车地图位姿。 |
| `ros2 run tf2_ros tf2_echo base_link lidar_link` | 当前实车配置中雷达中心位于轮轴前方 0.030 m。 |

有扫描却没有地图时，先确认建图没有暂停，再沿 `map → odom → base_link → lidar_link` 检查 TF。用 `hostname -I` 找到 X5 的局域网地址，在同一可信网络打开 `http://<X5-IP>:8080/`。预览服务没有登录验证。`~/firos_ws/radar/viewer_latest.png` 是预览截图。

## 确认地图已保存

```bash
ros2 topic echo /mapping_state --qos-reliability reliable --qos-durability transient_local --once
```

[建图管理器](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py)只在状态变化时发布。上面的命令读取它保留的最近一次状态，去掉 `--once` 可以持续监听。

| 状态 | 含义 |
| --- | --- |
| `0` | 空闲。单凭这个状态无法判断是否保存成功。 |
| `1` | 建图进程已启动。用 `/scan` 和 `/map` 确认实际有数据。 |
| `2` | 已暂停。手机点“继续”沿用本次地图。 |
| `3` | X5 已确认地图保存成功。 |

停稳后点“保存地图”，等本次状态变为 `3`，再执行 `ls -lt ~/firos_ws/maps/`，按时间核对同名 YAML 和栅格图像。确认文件后再回终端 1 按 `Ctrl+C`。普通停止默认也会尝试保存，但写入失败仍可能结束建图。

手机只显示“已转发”时，可在操作前用 `ros2 topic echo /map_save_request` 监听保存请求。`ros2 topic echo /mcu_mode --once` 显示 STM32 请求的工作模式，保存结果看 `/mapping_state`。[保存过程与状态回传](protocol.md#保存地图)

### 手动导出一份地图

在 `/map` 仍有数据时，用终端 2 执行。文件名带时间戳，手动导出不会给手机回传保存结果。

```bash
mkdir -p ~/firos_ws/maps
ros2 run nav2_map_server map_saver_cli -f "$HOME/firos_ws/maps/room_$(date +%Y%m%d_%H%M%S)"
```

## 单独调试雷达

**先退出上面的实车启动程序，以下测试一次只选一项。** `ros2 launch` 会启动一组进程，`ros2 run` 在这里用于单独运行工具。

| 场景 | 命令 |
| --- | --- |
| 不接 STM32，车保持静止，测试扫描与网页预览。静态里程计不能与动态里程计同时发布。 | `ros2 launch firos_lidar_bridge lidar_slam.launch.py publish_static_odom:=true` |
| 另有动态里程计提供 `odom → base_link`，手动启动建图。 | `ros2 launch firos_lidar_bridge lidar_slam.launch.py` |
| 只测试电机 PWM，单独运行时不发布 `/scan`。 | `ros2 run firos_lidar_bridge ydlidar_motor_pwm --ros-args -p duty_cycle:=38.0` |
| PWM 进程异常退出后雷达还在转，手动关闭输出。 | `ros2 run firos_lidar_bridge ydlidar_motor_stop` |

[编译实车包](setup.md#构建并启动) · [RViz 模型预览](setup.md#rviz-模型预览) · [Gazebo 仿真入口](../ros2_ws/README.md#仿真)
