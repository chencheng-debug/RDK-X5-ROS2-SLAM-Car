# FirosBot · ROS 2 mapping car on RDK X5

English | [简体中文](README.zh.md)

[![ROS 2 Humble](https://img.shields.io/badge/ROS_2-Humble-22314E?style=flat&logo=ros&logoColor=white)](ros2_ws/README.md)
[![RDK X5](https://img.shields.io/badge/RDK-X5-005AA7?style=flat)](docs/setup.md)
[![STM32F427 · FreeRTOS](https://img.shields.io/badge/STM32F427-FreeRTOS-075985?style=flat&logo=stmicroelectronics&logoColor=white)](stm32_firmware/README.md)
[![Android · Bluetooth](https://img.shields.io/badge/Android-Bluetooth-166534?style=flat&logo=android&logoColor=white)](android_app/README.md)

I built FirosBot around a two-wheel differential-drive chassis, a DJI RoboMaster Type A board and a D-Robotics RDK X5. The STM32 controls each wheel separately. The X5 builds a 2D map from YDLIDAR X2 scans and odometry using SLAM Toolbox.

<table>
  <tr>
    <td width="36%"><a href="docs/images/firosbot.jpg"><img src="docs/images/firosbot.jpg" alt="FirosBot with the YDLIDAR X2 above the RDK X5 and the RoboMaster Type A board" width="100%"></a></td>
    <td width="64%"><a href="docs/images/firosbot-rviz.png"><img src="docs/images/firosbot-rviz.png" alt="RViz side view of the drive wheels, front caster and lidar" width="100%"></a></td>
  </tr>
  <tr>
    <td align="center">FirosBot hardware</td>
    <td align="center">Simplified URDF in RViz before the track width update</td>
  </tr>
</table>

I wrote [SlamCar](android_app/README.md) so I could drive and manage mapping from an Android phone. Once the serial bridge is running on the X5, I can pause halfway through a room and resume the same map. When I tap **Save map**, the app waits for the X5 to confirm the write before showing success.

| On this page | Guides and references |
| --- | --- |
| [1. Gazebo mapping](#1-gazebo-mapping) | [Run the simulation](ros2_ws/src/firos_gazebo/fortress/README.md) |
| [2. Hardware](#2-hardware) | [Parts list](BOM.md) |
| [3. Wiring and calibration](#3-wiring-and-calibration) | [Wiring](hardware/wiring.md) |
| [4. Web controller](#4-run-the-controller-on-a-computer) | [Build and setup](docs/setup.md) |
| [5. Map a room](#5-map-a-room) | [X5 command reference](docs/commands.md) |
| [6. Source code](#6-source-code) | [Protocol](docs/protocol.en.md) |
| [7. Acknowledgements](#7-acknowledgements) | [Dimensions](hardware/calibration.md) |

## 1. Gazebo mapping

I used [`test_world2_2.sdf`](ros2_ws/src/firos_gazebo/worlds/test_world2_2.sdf) in Gazebo Fortress. The [setup script](ros2_ws/src/firos_gazebo/fortress/prepare.py) fixes 27 movable objects in a copy of the scene. SLAM Toolbox builds the map from simulated lidar scans and odometry that combines wheel travel with IMU heading.

<table>
  <tr>
    <td width="48%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/fortress/gazebo.png"><img src="ros2_ws/src/firos_gazebo/fortress/gazebo.png" width="100%" alt="Gazebo scene with the table, cylinder and rows of boxes"></a></td>
    <td width="26%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/fortress/world.svg"><img src="ros2_ws/src/firos_gazebo/fortress/world.svg" width="100%" alt="Top view of the scene with the start marked in orange"></a></td>
    <td width="26%" align="center" valign="middle"><a href="ros2_ws/src/firos_gazebo/maps/my_map.png"><img src="ros2_ws/src/firos_gazebo/maps/my_map.png" width="100%" alt="Occupancy grid from the keyboard mapping run"></a></td>
  </tr>
  <tr>
    <td align="center"><strong>Gazebo Fortress</strong><br><a href="ros2_ws/src/firos_gazebo/worlds/test_world2_2.sdf">test_world2_2.sdf</a></td>
    <td align="center"><strong>Layout · 1 m grid</strong><br><a href="ros2_ws/src/firos_gazebo/fortress/world.svg">world.svg</a></td>
    <td align="center"><strong>SLAM · 5 cm/cell</strong><br><a href="ros2_ws/src/firos_gazebo/maps/my_map.yaml">YAML</a> · <a href="ros2_ws/src/firos_gazebo/maps/my_map.pgm">PGM</a> · <a href="ros2_ws/src/firos_gazebo/maps/my_map.png">PNG</a></td>
  </tr>
</table>

I drove the robot with the keyboard at a lidar setting of 720 samples per scan and 10 Hz. The saved grid measures **276 × 415 cells**. The table in Gazebo appears as four small marks because the lidar scans below the tabletop. Black cells mark obstacles, white cells show free space and gray cells are unknown.

- [Run the simulation](ros2_ws/src/firos_gazebo/fortress/README.md)
- [Map files and notes](ros2_ws/src/firos_gazebo/maps/README.md)
- [ROS 2 packages](ros2_ws/README.md)

## 2. Hardware

| Part | What I used | Qty |
| --- | --- | ---: |
| Onboard computer | D-Robotics RDK X5 | 1 |
| Chassis controller | DJI RoboMaster Development Board Type A, STM32F427 | 1 |
| Chassis | [Differential-drive kit](https://e.tb.cn/h.jBmDOWBFHggd2pR?tk=ekRP6q567I6) with a TB6612 driver, two encoder motors, drive wheels and caster hardware | 1 kit |
| 2D lidar | YDLIDAR X2 | 1 |
| IMU | LPMS-BE2 DK232 | 1 |
| Bluetooth serial module | HC-04 with Bluetooth Classic SPP and BLE | 1 |
| Serial adapter | USB to TTL between the X5 and STM32 UART7 | 1 |

The [BOM](BOM.md) lists the parts included in the kit, gear ratio, wheel size and options for substitute modules. The battery, power distribution, storage and mounting hardware still need documenting.

## 3. Wiring and calibration

**The X2 connects directly to the X5 header.** TX goes to pin 10 (UART1 RX) and M-C goes to pin 32 (PWM6). With a 10 kHz PWM signal at 38% duty, I measured about **7.8 Hz** on this unit. Check your own scan rate with `ros2 topic hz /scan`. [Wiring and motor control](ros2_ws/src/firos_lidar_bridge/README.md)

**The IMU connects to the STM32.** The [firmware](stm32_firmware/USER/APP/imu/imu.c) reads LPMS-BE2 frames via circular DMA and sends yaw, Z-axis angular velocity and wheel counts to the X5. The [odometry code](ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/odometry.py) estimates travel from the wheels and heading from the gyro and relative yaw. After 200 ms without a valid IMU sample, it estimates turns from the difference in wheel travel. It realigns heading when the IMU returns. [Gyro calibration and slip checks](docs/setup.md#实车里程计校准与检查)

**The phone talks directly to the chassis over Bluetooth.** Driving works without Wi-Fi. A compatible serial module supporting either SPP or BLE is enough. Set its UART to 9600 8N1 and select the matching mode in the app. For BLE, check the GATT service and characteristics. The live map viewer needs a LAN connection to the X5.

```mermaid
flowchart TB
    phone["SlamCar · Android / desktop browser"] <-->|"Bluetooth SPP / BLE"| bt["HC-04"]
    bt <-->|"UART8 · 9600 baud"| mcu["STM32F427 · FreeRTOS"]
    mcu -->|"Dual PWM"| wheels["Left and right drive wheels"]
    wheels -->|"Encoder counts"| mcu
    imu["LPMS-BE2 DK232"] -->|"USART6 · 115200"| mcu
    mcu <-->|"UART7 ↔ USB-TTL · 115200 baud"| bridge["RDK X5 · ROS 2 serial bridge and mapping manager"]
    bridge -->|"Odometry TF"| slam["SLAM Toolbox"]
    x2["YDLIDAR X2"] -->|"UART1"| driver["YDLIDAR ROS 2 driver"]
    pwm["X5 motor control"] -->|"PWM6"| x2
    driver -->|"/scan"| slam
    slam -->|"/map"| view["LAN map viewer"]
    slam --> files["Map YAML and occupancy grid image"]
```

<a name="run-the-controller-on-a-computer"></a>

## 4. Run the controller on a computer

[Download the source ZIP](https://github.com/chencheng-debug/RDK-X5-ROS2-SLAM-Car/archive/refs/heads/main.zip), extract it and open a terminal in the folder containing `android_app`. The controller only needs Python 3 and a browser. You can skip Android Studio and ROS 2 on this computer.

Windows PowerShell

```powershell
py -3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

macOS / Linux

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory android_app/app/src/main/assets/app_phone
```

<a name="try-the-controls-without-hardware"></a>

Leave the server running. On **the same computer**, open one of these links in desktop Chrome. Opening `index.html` directly can block the JavaScript modules.

| Open | Steps |
| --- | --- |
| [Demo drive](http://127.0.0.1:8765/?transport=mock&connected=1) · [Demo mapping](http://127.0.0.1:8765/?transport=mock&connected=1&tab=slamPage) | No Bluetooth or robot needed. The demo simulates controls and save feedback. It writes no map files. |
| [Bluetooth Classic SPP](http://127.0.0.1:8765/?transport=serial&baud=9600&tab=connectionPage) | Pair the HC-04 in system settings. Click **扫描 / 刷新** (Scan), select the Bluetooth serial port and click **连接** (Connect). On Windows, pick the outgoing COM port if both directions appear. |
| [Bluetooth LE](http://127.0.0.1:8765/?transport=ble&tab=connectionPage) | Click **扫描 / 刷新** (Scan), choose the BLE device in the browser picker, then click **连接** (Connect). The module needs compatible GATT write and notification characteristics. |

**Before connecting to the car**, disconnect the phone app and lift the drive wheels. Check **记录** (Log) for incoming data, then test emergency stop and link loss. When finished, stop the car, disconnect in the page and press `Ctrl+C` in the terminal.

Check browser and OS support for [Web Serial](https://developer.chrome.com/blog/bluetooth-rfcomm-updates-web-serial) or [Web Bluetooth](https://developer.chrome.com/docs/capabilities/bluetooth). If you see **浏览器模拟** (simulation) or **不可用** (unavailable), check **链路日志** (connection log). The SPP link sets Web Serial to 9600. Configure the module UART separately for 9600 8N1 to match STM32 UART8.

Port `8765` on the computer serves the controller. For real maps, start the X5 bridge below. Port `8080` on the X5 only shows the live scan and map.

## 5. Map a room

For a new build, follow the [setup guide](docs/setup.md) first. The commands below assume TROS Humble on the X5, a built workspace at `~/firos_ws` and no running serial bridge.

```bash
source /opt/tros/humble/setup.bash
source ~/firos_ws/install/setup.bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

Leave this terminal running. Either controller can start the lidar and SLAM through the X5, so skip the separate `lidar_slam.launch.py` command. Use the [X5 command reference](docs/commands.md) in a second terminal to check gyro calibration, scan rate and save status.

1. With the drive wheels lifted, connect over Bluetooth and verify wheel direction, emergency stop and stopping on link loss. Put the car down and leave it still for about three seconds to check gyro calibration.
2. Tap **开始建图** (Start mapping). The X5 starts the lidar motor, driver, SLAM Toolbox and viewer in sequence. Open `http://<X5-IP>:8080/` and check that the scan and map update. The viewer has no login, so use a trusted LAN.
3. Stop moving and tap **保存地图** (Save map). **已转发** means the STM32 received the request. Wait for state `3` from the X5, then look for a matching YAML file and grid image in `~/firos_ws/maps/`. [How saving works](docs/protocol.en.md#how-map-saving-works)

## 6. Source code

| Directory | Contents |
| --- | --- |
| [stm32_firmware](stm32_firmware/README.md) | FreeRTOS, wheel speed PID, encoders, IMU and serial links |
| [ros2_ws](ros2_ws/README.md) | X5 serial bridge, odometry, X2 driver, mapping manager, RViz and Gazebo |
| [android_app](android_app/README.md) | Native Bluetooth connections and WebView controls |

The STM32, X5, URDF and Gazebo all use a **24 mm wheel radius and 128 mm track width**. The encoders give 1,040 counts per wheel revolution. See the [calibration table](hardware/calibration.md) if you change the chassis. Nav2 is configured for simulation. Autonomous navigation on the real car remains unverified.

Additional guides in Chinese

- [Dependencies, tests and third-party code](docs/dependencies.md)
- [Preview the model in RViz](docs/setup.md#rviz-模型预览)
- [Troubleshooting](docs/setup.md#常见问题)

## 7. Acknowledgements

I used the [Chapter 13 example from *ROS 2 from Scratch*](https://github.com/PacktPublishing/ROS-2-from-Scratch/tree/main/ch13/my_robot_description/urdf) by Edouard Renard as a reference for the URDF and Gazebo model. I adjusted the axle and lidar positions to match this chassis. [MIT license for the example code](ros2_ws/src/firos_description/LICENSE.Packt.txt)
