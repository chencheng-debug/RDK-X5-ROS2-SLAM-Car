# RDK X5 command reference

[Project home](../README.md) · [简体中文](commands.zh.md) · [First build](setup.md) · [Wiring](../hardware/wiring.md)

These commands assume the robot packages are built in `~/firos_ws` on the X5. For a normal mapping session, launch the bridge once and use the phone. The standalone lidar tests and manual export are optional.

## Terminal 1 · Start the robot

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

Keep this terminal open. The [launch file](../ros2_ws/src/firos_mcu_bridge/launch/mcu_bridge.launch.py) starts two nodes.

- `mcu_uart_node` reads encoder counts and IMU data over USB to TTL, publishes odometry and sends mapping status back to the STM32.
- `mapping_manager` waits for phone commands relayed by the STM32. Tap **开始建图** (Start mapping) to start the [X2 motor, driver, SLAM Toolbox and web viewer](../ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py). **Do not launch the lidar stack a second time.**

## Terminal 2 · Check the chassis and IMU

Open a second SSH session. Load both environments in each new shell, then run individual checks as needed.

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 node list
ros2 topic echo /diagnostics --once
```

| Check | Command |
| --- | --- |
| USB serial adapter and lidar UART | `ls -l /dev/serial/by-id/ /dev/ttyS1` |
| Available topics | `ros2 topic list` |
| Position, orientation and velocity | `ros2 topic echo /odom --once` |
| IMU yaw orientation and Z angular velocity | `ros2 topic echo /imu/data_raw --once` |
| Odometry or IMU rate | `ros2 topic hz /odom` or `ros2 topic hz /imu/data_raw` |

Once telemetry arrives, keep the car still for about three seconds and read `/diagnostics` again. Look for `True` on `used_imu`, `stationary` and `gyro_bias_ready` to confirm that odometry uses the IMU, the car is stationary and gyro bias calibration has finished. If wheel counts are missing, compare `port` in the [serial configuration](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) with the device path.

While driving, `slip_active` flags possible slip when wheel and gyro turn rates disagree. A `distance_scale` below 1 means the estimator reduced travel for that sample. `reduced_frames` counts those samples. Both wheels can spin at the same speed without triggering this check. [Calibration and comparison tests](setup.md#实车里程计校准与检查)

## Check the scan and pose after starting mapping

Tap **开始建图** and allow a few seconds for startup. Run one check at a time. Use `Ctrl+C` in terminal 2 to finish each continuous `ros2 topic hz` or `tf2_echo` command.

| Command | What to look for |
| --- | --- |
| `ros2 topic hz /scan` | This X2 measured about 7.8 Hz at 10 kHz PWM and 38% duty. Check your own unit. |
| `ros2 topic echo /map --once --field info` | Read map resolution, size and origin without printing the full grid. |
| `ros2 run tf2_ros tf2_echo odom base_link` | Local pose from wheel counts and IMU. |
| `ros2 run tf2_ros tf2_echo map base_link` | Robot pose in the map after SLAM correction. |
| `ros2 run tf2_ros tf2_echo base_link lidar_link` | The real robot configuration puts the lidar 0.030 m ahead of the axle. |

If scans arrive without a map, check for a pause, then trace `map → odom → base_link → lidar_link`. Find the X5 LAN address with `hostname -I` and open `http://<X5-IP>:8080/` on the same trusted network. The viewer has no login. Its snapshot is `~/firos_ws/radar/viewer_latest.png`.

## Confirm the map was saved

```bash
ros2 topic echo /mapping_state --qos-reliability reliable --qos-durability transient_local --once
```

The [mapping manager](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) publishes on state changes. This command reads its last retained state. Omit `--once` to watch transitions.

| State | Meaning |
| --- | --- |
| `0` | Idle. Check the files separately if you used Stop. |
| `1` | Mapping process started. Check `/scan` and `/map` for data. |
| `2` | Paused. Tap **继续** to resume the same map. |
| `3` | The X5 confirmed a successful save. |

Stop moving, tap **保存地图** (Save map) and wait for state `3` for this session. Run `ls -lt ~/firos_ws/maps/` and check the timestamps of the matching YAML and grid image before pressing `Ctrl+C` in terminal 1. A regular stop also attempts a save by default, but can end mapping even if the write fails.

If the app only shows **已转发** (Forwarded), start `ros2 topic echo /map_save_request` before requesting a save to watch for that event. Use `ros2 topic echo /mcu_mode --once` for the mode requested by the STM32 and `/mapping_state` for the outcome. [Save request and acknowledgement](protocol.en.md#how-map-saving-works)

### Export a copy manually

Run this in terminal 2 while `/map` is available. The filename includes a timestamp. This export sends no save acknowledgement to the phone.

```bash
mkdir -p ~/firos_ws/maps
ros2 run nav2_map_server map_saver_cli -f "$HOME/firos_ws/maps/room_$(date +%Y%m%d_%H%M%S)"
```

## Test the lidar separately

**Exit the robot launch above and choose one test at a time.** Here `ros2 launch` starts a group of processes and `ros2 run` runs a single tool.

| Scenario | Command |
| --- | --- |
| Stationary test without the STM32. Keep the car still and disable other publishers of `odom → base_link`. | `ros2 launch firos_lidar_bridge lidar_slam.launch.py publish_static_odom:=true` |
| Start mapping manually with an independent source of `odom → base_link`. | `ros2 launch firos_lidar_bridge lidar_slam.launch.py` |
| Run the motor alone at 38% duty. This does not publish `/scan`. | `ros2 run firos_lidar_bridge ydlidar_motor_pwm --ros-args -p duty_cycle:=38.0` |
| Disable PWM if the motor keeps spinning after the PWM process has exited. | `ros2 run firos_lidar_bridge ydlidar_motor_stop` |

[Build robot packages](setup.md#构建并启动) · [RViz model preview](setup.md#rviz-模型预览) · [Gazebo launch files](../ros2_ws/README.md#仿真)
