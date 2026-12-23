# FirosBot documentation

[English overview](../README.en.md) · [中文文档](README.cn.md)

The overview and the map-saving walkthrough below are in English. The detailed wiring, setup and reference pages are in Chinese.

| Goal | Start here |
| --- | --- |
| Try the app without a robot | [Browser simulator](../README.en.md#try-the-controls-without-hardware) |
| Connect the motors, IMU and lidar | [Wiring and pin assignments](../hardware/README.md) |
| Build, flash and start the robot | [Deployment checklist](setup.md) |
| Find out why a command stays at “forwarded” | [Protocol and status codes](protocol.md) · [Troubleshooting](setup.md#常见问题) |
| Trace a map save | [Map-saving sequence](#how-map-saving-works) |
| Adjust the chassis and wheels | [Dimensions and calibration](../mechanical/README.md) · [RViz preview](setup.md#rviz-模型预览) |
| Check dependencies, tests or licenses | [Dependencies and sources](dependencies.md) |

## How map saving works

When you tap **保存地图** (Save map), the first acknowledgement comes from the STM32. The app waits for the X5 to report state **3** before showing that the map was saved.

```mermaid
sequenceDiagram
    participant App as SlamCar app
    participant MCU as STM32
    participant X5 as X5 mapping manager
    participant SLAM as SLAM Toolbox
    App->>MCU: Send save request over Bluetooth
    MCU-->>App: Request forwarded
    MCU->>X5: M frame, action = 3
    X5->>SLAM: Request map save
    alt Map saved
        SLAM-->>X5: Files written
        X5->>X5: Stop mapping
        X5-->>MCU: A frame, state = 3
        MCU-->>App: Map saved
    else Save failed
        SLAM-->>X5: Write failed
        Note over X5: Keep the session open for a retry
    end
```

| Component | Source | What to check |
| --- | --- | --- |
| Android | [issueSlam and matchSlamFeedback](../android_app/app/src/main/assets/app_phone/src/app.js) | The UI distinguishes the forwarding acknowledgement from the final state. |
| STM32 | [Bt_HandleJson](../stm32_firmware/USER/APP/BlueTooth/bt_link.c) · [Odom_RequestSave](../stm32_firmware/USER/APP/odom/odom_link.c) | The MCU translates the save command into an M frame. |
| RDK X5 | [Serial bridge](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mcu_uart_node.py) · [Mapping manager](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) | Check the map service result and the state sent back to the MCU. |

After a successful save, look in `~/firos_ws/maps/` on the X5 for a YAML file and image with the same timestamp. The M frame carries only a sequence number and an action code, so the X5 generates the filename independently of any name entered on the phone.
