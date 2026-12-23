# FirosBot · Drive a ROS 2 mapping robot from your phone

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)
[![YDLIDAR X2](https://img.shields.io/badge/YDLIDAR-X2-B45309?style=flat)](hardware/README.md)
[![SLAM Toolbox](https://img.shields.io/badge/SLAM-Toolbox-6B46A1?style=flat)](ros2_ws/src/firos_lidar_bridge)

Drive a differential-drive robot over Bluetooth and build a 2D occupancy map on an RDK X5. The SlamCar Android app controls motion and mapping. When you save a map, the app waits for confirmation from the X5.

[中文首页](README.md) · [Wiring](hardware/README.md) · [Setup](docs/setup.md) · [Protocol](docs/protocol.md)

## Try the controls without hardware

Run this command from the repository root with Python 3.

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

Open the [driving simulator](http://127.0.0.1:8765/?transport=mock&connected=1) on the same computer. Move the joystick and watch the speed feedback. Select **建图** (mapping) to try starting, pausing, resuming and saving. The browser generates synthetic telemetry. It never drives a motor or writes a real map in this mode.

## What runs where

| Module | Role |
| --- | --- |
| [Android](android_app) | WebView controls, SPP and BLE transports, live telemetry and mapping feedback |
| [STM32F427](stm32_firmware) | FreeRTOS, dual wheel-speed PID, encoders, IMU and a 300 ms motion-command timeout in remote mode |
| [RDK X5](ros2_ws) | ROS 2 Humble, wheel odometry with yaw correction, YDLIDAR X2, SLAM Toolbox and a LAN map viewer |

The phone talks directly to the MCU through a Bluetooth serial module on UART8 at 9600 baud. Driving works without Wi-Fi. UART7 connects the MCU to the X5 through a USB serial adapter at 115200 baud. The X5 starts the mapping nodes on demand. Pausing and resuming use the same mapping session.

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

## Reproduction notes

The physical robot configuration uses a 24 mm wheel radius, 128 mm track and 1040 encoder counts per wheel revolution. The default map resolution is 0.05 m per cell. Check the [model dimensions](mechanical/README.md) before using Gazebo. The simulation geometry differs from the physical configuration, and the real-robot launch file currently uses a zero lidar offset.

The firmware and Android debug builds have been checked, along with 36 Android and 25 Python unit tests. Real-world autonomous navigation remains unverified. See the [dependency and licensing notes](docs/dependencies.md) for third-party components. Detailed module guides are in Chinese.
