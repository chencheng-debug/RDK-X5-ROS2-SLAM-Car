# firos_mcu_bridge

ROS 2 UART bridge for RDK X5 MCU telemetry.

## Frame

```text
O,<seq>,<cl>,<cr>,<yaw>,<gz>,<t>,<flags>,<mode>*<CS>\r\n
```

RDK-to-MCU mapping state acknowledgement:

```text
A,<actual_mode>*<CS>\r\n
```

Manual map save command from MCU:

```text
M,<seq>,<action>*<CS>\r\n
```

- `seq`: command sequence, uint32.
- `action`: `3` means save the current map.
- `CS`: SUM8 over the payload before `*`.
- Example: `M,7,3*0F\r\n`.

The command saves the current map and stops mapping after a successful save.
Files are written to `~/firos_ws/maps/`.

After a successful save, mapping stops and RDK sends:

```text
A,3*A0\r\n
```

`actual_mode=3` means the map was saved and mapping has stopped. Existing
modes remain `0=idle`, `1=mapping`, and `2=paused`. If saving fails, mapping
remains active so the in-memory map is not lost.

Units:

- `yaw`: millidegrees, counter-clockwise positive.
- `gz`: millidegrees per second, counter-clockwise positive.
- `t`: MCU milliseconds.
- `mode`: `0` idle, `1` mapping, `2` paused.
- `CS`: SUM8 over `O` through the final mode character.
- `actual_mode`: RDK mapping state, using `0/1/2` plus `3` for saved and stopped.

## Build

```bash
cd ~/firos_ws
source /opt/tros/humble/setup.bash
colcon build --symlink-install --packages-select firos_mcu_bridge
source install/setup.bash
```

## Run

```bash
ros2 launch firos_mcu_bridge mcu_bridge.launch.py
```

Verify:

```bash
ros2 topic echo /odom --once
ros2 topic echo /imu/data_raw --once
ros2 topic echo /diagnostics --once
ros2 topic echo /mcu_mode --once
```

The current settings use a 24 mm wheel radius and 128 mm track. Verify calibration
for the real robot before using the published odometry for navigation.

## Mapping mode

`mcu_uart_node` publishes the frame mode on `/mcu_mode`:

- `0`: stop mapping.
- `1`: start mapping or resume paused mapping.
- `2`: pause an active mapping session.

`mapping_manager` starts `firos_lidar_bridge lidar_slam.launch.py` exactly
once when it enters mode `1`. Repeating the same mode does not start another
mapping process. The mapping launch uses wheel odometry from this package and
does not publish the old stationary `odom` transform.

The manager publishes the actual state on `/mapping_state`. `mcu_uart_node`
sends an `A` frame immediately when that state changes and repeats the latest
state every 500 ms. Receiving repeated `mode` values in O frames does not
generate additional immediate acknowledgements.

To test the mapping request without the MCU, run the following command with the bridge active. It starts the physical lidar on a configured X5. For hardware-free tests, see the [unit tests](../../README.md#无硬件测试).

```bash
ros2 topic pub --once /mcu_mode std_msgs/msg/UInt8 "{data: 1}"
```
