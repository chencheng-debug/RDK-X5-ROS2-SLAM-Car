# FirosBot · Drive a ROS 2 mapping robot from your phone

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)
[![YDLIDAR X2](https://img.shields.io/badge/YDLIDAR-X2-B45309?style=flat)](hardware/README.md)
[![SLAM Toolbox](https://img.shields.io/badge/SLAM-Toolbox-6B46A1?style=flat)](ros2_ws/src/firos_lidar_bridge)

**Drive over Bluetooth and map a room with ROS 2.** The SlamCar Android app lets you steer, pause and resume mapping, and check whether the RDK X5 saved your map. You can also try the controls in a browser without a robot.

[中文首页](README.zh.md) · [Try the controls](#try-the-controls-without-hardware) · [System diagram](#system-architecture) · [Map a room](#map-a-room) · [Documentation](docs/README.en.md)

**[Bill of materials (BOM)](BOM.md)** · Quantities for one robot, chassis kit contents, sourcing and compatible alternatives

## From joystick to saved map

| On your phone | On the robot |
| --- | --- |
| Move the joystick | The phone sends commands directly to the STM32 over Bluetooth. Each wheel has its own encoder and PID controller. Driving works without Wi-Fi. |
| Start mapping | The bridge on the X5 launches the X2 lidar driver, SLAM Toolbox and the local network map viewer. Once the bridge is running, you can start a session from the app. |
| Pause and resume | SLAM Toolbox pauses the intake of new scans. Resume adds scans to the same mapping session. |
| Save the map | The app first confirms that the STM32 forwarded the request. It reports success once the X5 saves the files and stops mapping. If the save fails, the session stays open for a retry. |

[Follow a save request from the app to the map files](docs/README.en.md#how-map-saving-works) to see which messages confirm each step.

## Sensor integration

### YDLIDAR X2 directly on the RDK X5

The X2 connects to the X5 header without a USB lidar adapter. UART1 receives scans and a [dedicated PWM node](ros2_ws/src/firos_lidar_bridge/firos_lidar_bridge/ydlidar_motor_pwm.py) drives the motor through PWM6. The [launch file](ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py) starts the motor first, then the YDLIDAR ROS 2 driver and SLAM Toolbox. On normal shutdown, the node sets the duty cycle to zero and disables PWM.

The [reference robot](ros2_ws/src/firos_lidar_bridge/README.md) achieved about **7.8 Hz** at 10 kHz and 38% duty. Check your own scan rate with `ros2 topic hz /scan` while mapping. The 8 Hz setting is a target, and motor speed is open-loop.

### LPMS-BE2 DK232 and wheel odometry

The [STM32 firmware](stm32_firmware/USER/APP/imu/imu.c) receives binary IMU frames over USART6 using circular DMA, checks their integrity and forwards yaw, Z-axis angular velocity and encoder counts to the X5. The [odometry algorithm](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py) estimates distance from both wheels, predicts heading from the gyro and corrects it with relative yaw.

- **IMU dropout.** After more than 200 ms without valid IMU data, the STM32 clears the validity flag. The X5 estimates turns from the difference in wheel travel. When IMU data returns, the algorithm anchors it to the current heading to avoid a jump.
- **Possible wheel slip.** When the filtered difference between wheel and gyro turn rates exceeds the configured threshold during motion, the bridge flags possible slip in `/diagnostics` and increases the covariance in `/odom`. See the [bridge settings](ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) and [odometry tests](ros2_ws/src/firos_mcu_bridge/test/test_odometry.py).

## Try the controls without hardware

Run this command from the repository root with Python 3.

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

On Windows, you can replace `python3` with `py -3`. Open the [driving simulator](http://127.0.0.1:8765/?transport=mock&connected=1) on the same computer. Move the joystick and watch the speed feedback. Select **建图** (mapping) to try starting, pausing, resuming and saving.

The browser simulates telemetry. It never drives a motor or writes a map in this mode. Press Ctrl+C in the terminal to stop the server.

## System architecture

```mermaid
flowchart TB
    phone["Android · SlamCar"] <-->|"Bluetooth SPP / BLE"| bt["Bluetooth serial module"]
    bt <-->|"UART8 · 9600 baud"| mcu["STM32F427 · FreeRTOS"]
    mcu -->|"Dual PWM"| wheels["Left and right drive wheels"]
    wheels -->|"Encoder counts"| mcu
    imu["LPMS-BE2 DK232"] -->|"USART6 · 115200"| mcu
    mcu <-->|"UART7 ↔ USB · 115200 baud"| bridge["RDK X5 · ROS 2 serial bridge and mapping manager"]
    bridge -->|"Odometry TF"| slam["SLAM Toolbox"]
    x2["YDLIDAR X2"] -->|"UART1"| driver["YDLIDAR ROS 2 driver"]
    pwm["X5 motor control"] -->|"PWM6"| x2
    driver -->|"/scan"| slam
    slam -->|"/map"| view["LAN map viewer"]
    slam --> files["Map YAML and occupancy grid image"]
```

In remote mode, the STM32 stops the wheels if it receives no valid motion command for **300 ms**. The X5 computes odometry from wheel encoder counts and can use IMU yaw to correct the heading. SLAM Toolbox combines the resulting transforms with lidar scans to build a 2D occupancy map.

## Map a room

Follow the [deployment guide](docs/setup.md) for a fresh setup. On a configured board with the workspace installed under `~/firos_ws`, start the bridge once.

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

1. Lift the drive wheels off the ground. Connect the phone and verify wheel direction, emergency stop and loss-of-command behavior before driving.
2. Tap **开始建图** to start mapping. On a trusted LAN, open `http://<X5-IP>:8080/` to view the scan and map. The viewer has no authentication.
3. Stop the robot and tap **保存地图**. The first acknowledgement means the MCU forwarded the request. State **3** confirms the X5 saved the map and stopped mapping. Check `~/firos_ws/maps/` for the timestamped YAML and image. An explicit save failure keeps the session available for a retry.

## Explore the code

| Directory | What to look for |
| --- | --- |
| [stm32_firmware](stm32_firmware) | Wheel-speed PID, encoder direction, command timeout and serial frames |
| [android_app](android_app) | Bluetooth SPP and BLE, WebView joystick, simulated device and status feedback |
| [ros2_ws](ros2_ws) | Serial bridge, odometry, X2 driver, SLAM Toolbox, RViz and Gazebo |
| [hardware](hardware) | TB6612 motor driver, encoders, IMU, Bluetooth and lidar wiring |
| [mechanical](mechanical) | Axle position, Xacro joints and physical dimensions |
| [docs](docs/README.en.md) | Setup, troubleshooting, message sequence and third-party sources |

## Reproduction and testing

| Physical robot | Configuration |
| --- | --- |
| Wheel radius / track width | 24 mm / 128 mm on both the STM32 and the X5 |
| Encoder counts | 1,040 per wheel revolution (13 × 4 × 20) |
| YDLIDAR X2 | Target scan rate of 8 Hz, configured range of 0.12–6 m |
| Map | 0.05 m per cell, configured update interval of 0.5 s |

The STM32 and Android debug builds succeeded. All 36 Android unit tests and 35 Python tests for the serial protocol and odometry passed. See the [test instructions](docs/dependencies.md#验证命令) for reproduction steps.

**Check the [model dimensions](mechanical/README.md) before simulation.** The Xacro model uses a 117.5 mm track width. The Gazebo plugin still uses a 450 mm track width and a 100 mm wheel radius. Before mapping, check the `base_link → lidar_link` transform against the lidar position relative to the drive axle midpoint. The repository includes Nav2 simulation settings. Autonomous navigation on the physical robot remains unverified.

The repository excludes signing keys, personal maps and build artifacts. See the [dependency and licensing notes](docs/dependencies.md) for third-party components. Detailed module guides are in Chinese.
