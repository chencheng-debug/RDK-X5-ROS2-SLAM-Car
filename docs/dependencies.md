# 依赖与源码来源

## 实车软件

| 组件 | 工程中的版本或来源 |
| --- | --- |
| MCU | STM32F427，CubeMX 工程、CMSIS、STM32F4 HAL 与 FreeRTOS 随源码保留 |
| Android | Android Gradle Plugin 8.7.3，Gradle 8.9，JDK 17，minSdk 26，compileSdk / targetSdk 34 |
| 机器人端 | X5 的 Humble 工作空间，实车使用 SLAM Toolbox |
| YDLIDAR ROS 2 驱动 | [上游提交 6b9f249](https://github.com/YDLIDAR/ydlidar_ros2_driver/tree/6b9f249de1a4ce2d3f44dd773dd3dcd0aade22f4)，保留板上为参数声明补充默认值的修改 |
| YDLIDAR SDK | [上游提交 e008f32](https://github.com/YDLIDAR/YDLidar-SDK/tree/e008f32ed7477c6351b49e2215f8fc5a797b8959)，作为外部依赖，见[安装步骤](setup.md#安装雷达-sdk) |

ROS 包来自 X5 的 `firos_ws/src`。实车使用 `firos_mcu_bridge`、`firos_lidar_bridge` 与 `ydlidar_ros2_driver`。模型和仿真使用另外两个包。仓库未包含设备上的工作空间编译缓存、系统服务配置、个人地图和日志。

## URDF 与 Gazebo

底盘模型和差速插件参考了 Edouard Renard 的《[ROS 2 from Scratch](https://github.com/PacktPublishing/ROS-2-from-Scratch/tree/main/ch13/my_robot_description/urdf)》第 13 章。配套代码的[原始 MIT 许可](../ros2_ws/src/firos_description/LICENSE.Packt.txt)随模型包安装。FirosBot 的轮距、轮半径、驱动轮轴和雷达位置见[底盘标定表](../hardware/calibration.md)。

## 验证命令

固件和安卓构建见[部署指南](setup.md)。从仓库根目录进入串口桥源码目录，以下单元测试仅需 Python 3，不依赖实车或运行中的 ROS 节点。

```bash
cd ros2_ws/src/firos_mcu_bridge
python3 -m unittest discover -s test
```

可在装有 Gazebo、ros_gz、Nav2 和对应依赖的图形环境继续验证仿真。默认场景 `test_world2_2.sdf` 使用随包提供的网格与纹理，备用场景 `test_world.sdf` 引用 Gazebo Fuel 上的 Dining Table 模型。静态导航需要[自行准备地图](../ros2_ws/src/firos_gazebo/maps/README.md)。

## 许可证与发布范围

仓库尚未指定统一许可证。各组件的来源和许可见上表及各自的源码目录。

- 固件附带 [CMSIS](../stm32_firmware/Drivers/CMSIS/LICENSE.txt)、[STM32F4 设备支持](../stm32_firmware/Drivers/CMSIS/Device/ST/STM32F4xx/LICENSE.txt)、[HAL](../stm32_firmware/Drivers/STM32F4xx_HAL_Driver/LICENSE.txt) 和 [FreeRTOS](../stm32_firmware/Middlewares/Third_Party/FreeRTOS/Source/LICENSE) 的原许可文件。
- 两个 firos 桥接包在包清单中声明 Apache-2.0。雷达驱动的 [package.xml](../ros2_ws/src/ydlidar_ros2_driver/package.xml) 标注 MIT，板上该版本的 LICENSE.txt 为空。
- 模型与仿真包的许可声明尚需补全。雷达驱动、仿真模型和纹理的授权范围与署名要求仍需核对。
