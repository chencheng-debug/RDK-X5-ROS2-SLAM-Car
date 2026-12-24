# 仿真地图

[项目首页](../../../../README.zh.md) · [ROS 2 模块](../../../README.md#仿真) · [键盘建图与 IMU 对照测试](../fortress/README.md)

## 场景与建图结果

| [Gazebo 场景](../worlds/test_world2_2.sdf) | SLAM Toolbox 局部建图 |
| :---: | :---: |
| ![test_world2_2.sdf 俯视示意图](../fortress/world.svg) | ![转弯复测的局部地图](../fortress/corner.png) |

左图按 `test_world2_2.sdf` 的物体位置绘制，每格 1 米。橙色箭头标出起点，浅绿色矩形表示桌面。右图来自同一场景的静态副本，雷达每圈 720 点、10 Hz。雷达从桌面下方扫过，图上可以看到四条桌腿。黑色表示障碍物，白色表示空闲，灰色表示未知。两图的显示范围不同。

## 保存完整地图

目前只提供短路线预览。要使用 [静态地图导航](../launch/navigation.launch.xml)，请先完成建图。停车后，在 `firos_gazebo/fortress` 目录运行以下命令。若已有同名地图，请先备份。

```bash
bash run.sh save ../maps/my_map
```

这会在本目录写入 `my_map.yaml` 和 `my_map.pgm`。两份文件需一起保留。重新构建 `firos_gazebo` 后，导航启动文件会从安装目录读取地图。PNG 仅供预览。实车地图另存于 X5 的 `~/firos_ws/maps/`。
