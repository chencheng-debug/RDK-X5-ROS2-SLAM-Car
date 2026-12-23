# FirosBot 文档索引

[English guide and sequence diagram](README.en.md) · [返回首页](../README.cn.md)

| 我想做什么 | 建议从这里开始 |
| --- | --- |
| 没有硬件，先体验手机界面 | [浏览器模拟驾驶与建图](../android_app/README.md#不接小车体验界面) |
| 给底盘、IMU 和雷达接线 | [硬件与引脚表](../hardware/README.md) |
| 编译、烧录和启动实车 | [实车部署与检查](setup.md) |
| 排查“已转发”后没有建图反馈 | [通信协议与状态码](protocol.md) · [常见问题](setup.md#常见问题) |
| 理解地图如何保存 | [从手机到地图文件](#从手机到地图文件) |
| 修改车身与轮子的位置 | [尺寸与标定](../mechanical/README.md) · [RViz 预览](setup.md#rviz-模型预览) |
| 查找依赖、测试命令和许可声明 | [依赖与源码来源](dependencies.md) |

## 从手机到地图文件

把一次“保存地图”操作顺着源码追踪一遍，就能区分按钮响应、串口转发和文件写入。

```mermaid
sequenceDiagram
    participant App as 手机 SlamCar
    participant MCU as STM32
    participant X5 as X5 建图管理器
    participant SLAM as SLAM Toolbox
    App->>MCU: 蓝牙请求 save
    MCU-->>App: forwarded（已转发）
    MCU->>X5: M 帧，action = 3
    X5->>SLAM: 请求保存地图
    alt 保存成功
        SLAM-->>X5: 写入成功
        X5->>X5: 停止建图进程
        X5-->>MCU: A 帧，实际状态 3
        MCU-->>App: 地图已保存
    else 显式保存失败
        SLAM-->>X5: 写入失败
        Note over X5: 保留当前会话，便于重试
    end
```

| 观察位置 | 关键代码 | 如何判断 |
| --- | --- | --- |
| 手机 | [issueSlam 与 matchSlamFeedback](../android_app/app/src/main/assets/app_phone/src/app.js) | 先显示已转发，等目标状态回传后显示成功 |
| 下位机 | [Bt_HandleJson](../stm32_firmware/USER/APP/BlueTooth/bt_link.c) · [Odom_RequestSave](../stm32_firmware/USER/APP/odom/odom_link.c) | 识别保存指令，发出独立的 M 帧 |
| X5 | [串口桥](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mcu_uart_node.py) · [建图管理器](../ros2_ws/src/firos_mcu_bridge/firos_mcu_bridge/mapping_manager.py) | 查看保存服务的结果及最终状态 |

显式保存成功后，到 X5 的 `~/firos_ws/maps/` 检查带时间戳的 YAML 与图像。当前 M 帧仅传序号和动作，手机输入的名称不会作为 X5 文件名。
