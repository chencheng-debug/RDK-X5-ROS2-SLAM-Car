# 通信与建图状态

## 手机 ↔ STM32

手机使用 SPP 或 BLE。模块与 STM32 的 UART8 配置为 **9600 8N1**。手机通过蓝牙 API 收发数据，只有直接用串口调试模块或 MCU 时才需要手动设置该串口的波特率。

运动与反馈帧按行发送。星号后是星号前所有 ASCII 字节之和的低 8 位，以两位十六进制表示。蓝牙分片可能跨行，接收端先重组再解析。

| 帧 | 方向 | 内容 |
| --- | --- | --- |
| `V,v,w,seq` | 手机 → MCU | 线速度以 cm/s 表示，角速度每单位为 0.01 rad/s |
| `X` / `H,seq` | 手机 → MCU | 急停 / 心跳。遥控模式下运动指令超时阈值为 300 ms |
| `T,v,w,flags` | MCU → 手机 | 实际速度及状态位 |
| `S,batt,slam,pts` | MCU → 手机 | 电池、建图状态及点数字段 |

建图命令使用 JSON。例如 `{"t":"slam","id":1,"cmd":"start"}`。固件回复 `forwarded` 表示已转发，最终结果以 X5 回传的状态为准。

| 手机操作 | 蓝牙 cmd | MCU → X5 | 预期实际状态 |
| --- | --- | --- | --- |
| 开始 | `start` | O 帧 mode=1 | 1，建图中 |
| 暂停 | `pause` | O 帧 mode=2 | 2，已暂停 |
| 继续 | `start` | O 帧 mode=1 | 1，恢复当前建图 |
| 保存 | `save` | M 帧 action=3 | 3，保存成功且已停止 |
| 停止 | `stop` | O 帧 mode=0 | 0，空闲 |

“继续”在界面内部称为 `resume`，发给固件前转换成 `start`。直接发送 `resume` 会被这版固件拒绝。手机填写的名称没有经 M 帧传到 X5，实际文件名由 X5 按 `map_YYYYMMDD_HHMMSS` 生成。

## STM32 ↔ RDK X5

UART7 通过 USB 转串口与 X5 双向通信，使用 **115200 8N1**，行结束符为 CRLF。下列格式中的 CS 与蓝牙运动帧使用相同的校验规则。

```text
O,<seq>,<cl>,<cr>,<yaw>,<gz>,<t>,<flags>,<mode>*<CS>
M,<seq>,<action>*<CS>
A,<actual_mode>*<CS>
```

- O 帧传送左右轮累计计数、偏航角（毫度）、Z 轴角速度（毫度/秒）、MCU 时间（毫秒）、标志位及期望模式。
- M 帧是一次性保存请求，例如 `M,7,3*0F`。
- A 帧由 X5 返回，状态变化时发送，并默认每 500 ms 重发。示例 `A,3*A0` 表示地图保存成功并停止。

优先使用“保存地图”结束需要保留的建图。显式保存失败时管理器会保留当前会话以便重试。普通“停止”默认也会尝试保存，但失败后仍可结束进程。请检查地图目录中的实际文件。

实现参考 [手机命令处理](../android_app/app/src/main/assets/app_phone/src/app.js)、[MCU 蓝牙解析](../stm32_firmware/USER/APP/BlueTooth/bt_link.c)、[串口帧解析](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/protocol.py) 和 [X5 建图管理](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py)。
