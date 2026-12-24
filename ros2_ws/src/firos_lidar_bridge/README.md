# firos_lidar_bridge

RDK X5 GPIO integration for YDLIDAR X2 and SLAM Toolbox.

## Wiring

```text
YDLIDAR TX  -> RDK X5 physical pin 10 (UART1_RXD, /dev/ttyS1)
YDLIDAR GND -> RDK X5 GND
YDLIDAR 5V  -> RDK X5 5V
YDLIDAR M-C -> RDK X5 physical pin 32 (PWM6)
```

The YDLIDAR ROS2 driver uses `/dev/ttyS1` at 115200 baud and has motor DTR
control disabled. The `ydlidar_motor_pwm` node controls PWM6 through the RDK X5
PWM sysfs interface.

The YDLIDAR X2 motor-control input uses approximately 10 kHz PWM. Higher duty
cycles produce higher scan speed; the default is 38%, which produces a scan
rate of approximately 7.8 Hz on the current RDK X5 setup.

This X2 variant starts at its default speed when `M-C` is floating. The
`ydlidar_motor_pwm` node writes the RDK X5 PWM6 sysfs channel directly. On a
normal exit it sets the duty cycle to 0% and disables the PWM output, which
stops the motor without unexporting the channel or unbinding the driver.

Stop the motor manually if a previous process was killed or did not shut down
cleanly:

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 run firos_lidar_bridge ydlidar_motor_stop
```

The node may call `sudo -n tee` when a sysfs write fails or the PWM driver is not
already bound. A pull-down resistor remains an optional hardware fail-safe for
a forced power loss.

## Build

```bash
source /opt/tros/humble/setup.bash
cd ~/firos_ws
colcon build --symlink-install --packages-select ydlidar_ros2_driver firos_lidar_bridge
source install/setup.bash
```

## Run SLAM with an existing odometry source

```bash
ros2 launch firos_lidar_bridge lidar_slam.launch.py
```

Open `http://<RDK-IP>:8080/` to view the live laser scan and occupancy map.
The viewer writes `~/firos_ws/radar/viewer_latest.png` even if the workspace has a different name. The HTTP server listens on all interfaces without authentication. Use a trusted LAN.

For a manual export, run the following commands in another terminal. The optional PNG conversion requires Pillow. This export does not send a save confirmation to the app.

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
mkdir -p ~/firos_ws/maps
ros2 run nav2_map_server map_saver_cli -f ~/firos_ws/maps/room
python3 -c "from PIL import Image; Image.open('$HOME/firos_ws/maps/room.pgm').save('$HOME/firos_ws/maps/room.png')"
```

The result is a `room.pgm` occupancy image, `room.png` preview, and
`room.yaml` metadata for later navigation.

The mapping launch consumes wheel odometry from `firos_mcu_bridge` by default.
The stationary `odom -> base_link` transform remains available as an optional
fallback through `publish_static_odom:=true`.
