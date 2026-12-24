# Bluetooth and serial protocol

[English overview](../README.en.md) · [简体中文](protocol.md)

## Phone to STM32

SlamCar uses Bluetooth Classic SPP or BLE. The serial side of the module connects to UART8 at 9600 8N1. The phone sends motion commands as lines. For frames with a `*`, the checksum is the low byte of the sum of the ASCII bytes before `*`, encoded as two hexadecimal digits.

| Frame | Direction | Fields |
| --- | --- | --- |
| `V,v,w,seq` | Phone → STM32 | Linear speed in cm/s, angular speed in 0.01 rad/s and sequence number |
| `X` / `H,seq` | Phone → STM32 | Emergency stop / heartbeat. The remote motion timeout is 300 ms. |
| `T,v,w,flags` | STM32 → phone | Measured speed and flags |
| `S,000,slam,00000` | STM32 → phone | Mapping state. Battery and point count are placeholders. |

Mapping uses JSON, for example `{"t":"slam","id":1,"cmd":"start"}`. The UI translates `resume` to `start` before sending. The firmware rejects a literal `resume`.

| Action | Bluetooth command | STM32 → X5 | Expected state |
| --- | --- | --- | --- |
| Start or resume | `start` | O frame, mode 1 | 1, mapping |
| Pause | `pause` | O frame, mode 2 | 2, paused |
| Save | `save` | M frame, action 3 | 3, saved and stopped |
| Stop | `stop` | O frame, mode 0 | 0, idle |

## STM32 to RDK X5

UART7 connects to the X5 via USB to TTL at 115200 8N1. Frames use CRLF and the same checksum as motion commands.

```text
O,<seq>,<cl>,<cr>,<yaw>,<gz>,<t>,<flags>,<mode>*<CS>
M,<seq>,<action>*<CS>
A,<actual_mode>*<CS>
```

- O carries cumulative wheel counts, yaw in millidegrees, Z turn rate in millidegrees per second, MCU time in milliseconds, flags and the requested mode.
- The STM32 sends the same M frame three times about 100 ms apart, for example `M,7,3*0F`. The bridge publishes each valid request on `/map_save_request`.
- The X5 sends A on state changes and repeats it every 500 ms by default. `A,3*A0` indicates a successful save and stop. Before the first A frame, the STM32 reports the requested mode in S. Check `/mapping_state` and `/map` on the X5 to confirm the live session.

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

The manager handles retries using the active save, shutdown state and time since the last successful write. During or after shutdown it can acknowledge a recent success for up to five seconds by default. The sequence number lets you trace a request. The manager does not keep a list of processed sequence numbers.

Use **Save map** if you need the files. A regular stop also attempts a save by default, but it can end the session even if the write fails.
