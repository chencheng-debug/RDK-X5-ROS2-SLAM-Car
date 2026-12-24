# FirosBot 物料清单 · Bill of Materials

[项目首页](README.zh.md) · [Home](README.md) · [接线表 / Wiring](hardware/wiring.md) · [尺寸与标定 / Calibration](hardware/calibration.md)

## 单车核心物料 · Core parts for one robot

按一台实车列出核心模块。底盘按整套计，套内零件在下表拆分。供电、存储和安装件仍待确认，当前清单不含整车报价。

Quantities are for one robot. Count the chassis once. Its included parts are broken out below. Power, storage and mounting details are pending, so this list does not give a total build cost.

| 物料 · Component | 实车选型 · Reference hardware | 数量 · Qty |
| --- | --- | ---: |
| 上位机 · Onboard computer | 地瓜机器人 RDK X5 | 1 |
| 下位机 · Chassis controller | 大疆 DJI RoboMaster 开发板 A 型 / Development Board Type A · STM32F427 | 1 |
| 差速底盘 · Chassis kit | [底盘套件 / Taobao](https://e.tb.cn/h.jBmDOWBFHggd2pR?tk=ekRP6q567I6) · 含驱动板、电机、驱动轮和万向轮 / Includes driver, motors, drive wheels and caster hardware | 1 套 / kit |
| 二维激光雷达 · 2D lidar | YDLIDAR X2 | 1 |
| 惯性测量单元 · IMU | 阿路比 LPMS-BE2 DK232 | 1 |
| 蓝牙串口模块 · Bluetooth UART | 汇承 HC-04 · Classic SPP / BLE | 1 |
| 串口转换模块 · Serial adapter | USB to TTL · RDK X5 ↔ STM32 UART7 | 1 |

## 底盘套件内含 · Included in the chassis kit

**购买上述整套底盘后，无需重复购买以下零件。** 下表型号和参数来自[底盘固件](stm32_firmware/USER/APP/chassis/chassis.h)。下单前请核对商品选项，特别是减速比和轮径。

**These parts are included in the reference kit.** The specifications below match the firmware. Check the seller’s selected variant, especially the gear ratio and wheel diameter.

| 套内零件 · Included part | 数量 · Qty | 选型与标定 · Reference specification |
| --- | --- | --- |
| 电机驱动 · Motor driver | 1 | TB6612 · 双通道 / Dual channel |
| 编码器电机 · Encoder motor | 2 | MG310 · 20∶1 · 13 × 4 × 20 = 1,040 counts per wheel revolution |
| 驱动轮 · Drive wheel | 2 | 配置半径 24 mm，对应直径 48 mm / Configured radius 24 mm, diameter 48 mm |
| 万向轮 · Caster | 随套件，数量待核对 / Count TBD | 随底盘配套 / Supplied with the chassis |

参考轮心间距为 128 mm。换用其他底盘后，同步修改 [STM32 底盘参数](stm32_firmware/USER/APP/chassis/chassis.h)和 [ROS 2 里程计参数](ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml)。

The reference track width is 128 mm. If you change the chassis, update wheel geometry and encoder counts on both the STM32 and the X5.

## 替代选型与接口 · Compatibility

| 部件 · Part | 选型要求 | Integration notes |
| --- | --- | --- |
| HC-04 | 实车为双模。替换模块支持 SPP 或 BLE 任一种即可，需支持串口透传，UART8 为 9600 8N1。 | Match the Android transport and UART settings. For BLE, check the [GATT service and characteristics](android_app/app/src/main/java/com/slamcar/btremote/link). |
| USB to TTL | 连接 X5 USB 与 STM32 UART7，115200 8N1。芯片和逻辑电平待核对。 | This adapter connects the MCU to the X5. Check the logic levels before selecting an adapter. |
| [YDLIDAR X2](hardware/wiring.md#ydlidar-x2) | X5 的 UART1 接收扫描，PWM6 控制雷达电机。 | The lidar connects directly to the X5 header. It does not need a second USB to TTL adapter. |
| [LPMS-BE2 DK232](hardware/wiring.md#lpms-be2-dk232) | USART6，115200。固件按 92 字节载荷布局解码。 | A different IMU or output format may require changes to the [frame parser](stm32_firmware/USER/APP/imu/imu.c). |

## 待确认物料 · Details still needed

| 类别 · Category | 复现前需核对 · What to confirm |
| --- | --- |
| 电源 · Power | 电池型号、电压和容量，各模块供电与降压方案 / Battery model, voltage, capacity and power distribution |
| 存储与散热 · Storage and cooling | X5 内存版本、系统存储介质与容量、散热件 / X5 RAM variant, boot medium, storage capacity and cooling |
| 线材与结构 · Wiring and mounting | 线束、接头、安装板、紧固件及数量 / Cables, connectors, mounting plates, fasteners and quantities |

另需一台 Android 手机用于蓝牙遥控。只体验界面时，电脑浏览器即可运行[模拟模式](android_app/README.md#不接小车体验界面)。

Use an Android phone for physical control. You can also [try the interface](README.md#try-the-controls-without-hardware) on a computer without buying any parts.
