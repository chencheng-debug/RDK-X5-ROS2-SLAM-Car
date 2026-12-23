# 底盘尺寸与模型标定

实车控制、RViz 显示和 Gazebo 差速插件分别读取参数。下表记录仓库现值，便于改车后逐项核对。这里提供尺寸和 URDF 入口，尚未包含加工图或 CAD 文件。

| 参数来源 | 驱动轮半径 | 轮心间距 | 用途 |
| --- | ---: | ---: | --- |
| [STM32 底盘](../stm32_firmware/USER/APP/chassis/chassis.h) | 24 mm | 128 mm | 使用直径 48 mm 计算目标轮速 |
| [X5 串口桥](../ros2_ws/src/firos_mcu_bridge/config/mcu_uart.yaml) | 24 mm | 128 mm | 从编码器增量计算里程计 |
| [Xacro 模型](../ros2_ws/src/my_robot_description/urdf/mobile_base.xacro) | 24 mm | 117.5 mm | 由车宽与轮宽决定关节位置 |
| [Gazebo 差速插件](../ros2_ws/src/my_robot_description/urdf/mobile_base_gazebo.xacro) | 100 mm | 450 mm | 仿真参数待标定 |

## 在模型中定位轮轴

模型长度以米表示。当前车身长 144 mm、宽 99 mm、高 20 mm，驱动轮宽 18.5 mm。以车身中心为原点，X 轴向前，Z 轴向上。

- 车尾在 X = −72 mm。驱动轮中心向前偏移 25 mm，因此关节 X = −47 mm。
- 两轮关节 Y = ±(99 + 18.5) / 2 = ±58.75 mm，中心距为 117.5 mm。
- 关节 Z = −10 mm，轮轴与车身底面齐平。

当前模型把 `right` 放在正 Y 侧，`left` 放在负 Y 侧，Gazebo 插件已对调左右关节引用。调整命名时要一并检查插件中的左右轮映射。

## 换车或改装后检查

1. 实测负载下的轮子滚动周长、左右轮中心距，以及轮轴相对车尾的位置。一次只修改一类参数。
2. 同步修改固件和 X5 里程计配置，注意直径与半径、毫米与米的换算。当前每轮一圈为 1040 个编码器计数。
3. 用 [RViz](../docs/setup.md#rviz-模型预览) 核对车体和轮子，再核对 Gazebo 插件的轮距及半径。实车启动文件中的 [雷达静态变换](../ros2_ws/src/firos_lidar_bridge/launch/lidar_slam.launch.py) 当前为零偏移，请按安装位置标定。
4. 在安全空地低速直行已知距离并原地转一圈，对比实际位移、航向与 `/odom`，记录误差后再调整。
