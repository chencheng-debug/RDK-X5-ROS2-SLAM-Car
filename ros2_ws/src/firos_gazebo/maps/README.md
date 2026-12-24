# 仿真地图

[项目首页](../../../../README.zh.md) · [ROS 2 模块](../../../README.md#仿真) · [键盘建图与 IMU 对照测试](../fortress/README.md)

## Gazebo 键盘建图 · 2026-12-24

<table>
  <tr>
    <td width="48%" align="center" valign="middle"><a href="../fortress/gazebo.png"><img src="../fortress/gazebo.png" width="100%" alt="Gazebo 中的餐桌、圆柱和箱体"></a></td>
    <td width="26%" align="center" valign="middle"><a href="../fortress/world.svg"><img src="../fortress/world.svg" width="100%" alt="场景俯视图，橙色箭头标出起点和朝向"></a></td>
    <td width="26%" align="center" valign="middle"><a href="my_map.png"><img src="my_map.png" width="100%" alt="键盘驾驶小车生成的占据栅格地图"></a></td>
  </tr>
  <tr>
    <td align="center"><strong>Gazebo Fortress</strong><br><a href="../worlds/test_world2_2.sdf">test_world2_2.sdf</a></td>
    <td align="center"><strong>场景轮廓 · 每格 1 米</strong><br><a href="../fortress/world.svg">world.svg</a></td>
    <td align="center"><strong>建图结果 · 每格 5 厘米</strong><br><a href="my_map.yaml">YAML</a> · <a href="my_map.pgm">PGM</a> · <a href="my_map.png">PNG</a></td>
  </tr>
</table>

[场景源文件 `test_world2_2.sdf`](../worlds/test_world2_2.sdf) 和[网格模型、纹理](../worlds/)位于同一目录。[准备脚本](../fortress/prepare.py) 在 WSL 中生成静态副本 `~/firos_sim_ws/mapping/fixed.sdf`，截图右侧的路径指向这份副本。运行时请保留完整的 `worlds/` 目录。

中图按场景中物体的位置绘制，橙色箭头标出起点和朝向。右图由 SLAM Toolbox 根据模拟雷达、轮编码器和 IMU 数据生成。桌面高于扫描平面，因此图中能看到四条桌腿。黑色表示障碍物，白色表示空闲，灰色表示未知。左侧窄通道附近仍有少量散点。

## 地图文件

| 文件 | 用途 |
| --- | --- |
| [my_map.yaml](my_map.yaml) | Nav2 地图配置，分辨率为 0.05 米/格，原点为 `[-4.5, -11, 0]` |
| [my_map.pgm](my_map.pgm) | 原始占据栅格，276 × 415 格，覆盖 13.80 × 20.75 米 |
| [my_map.png](my_map.png) | 与 PGM 逐格一致的无损预览 |

将 YAML 和 PGM 保存在同一目录。本次导出的 PGM 用灰度 205 表示未知区域。用默认的 `free_thresh: 0.25` 加载时，Nav2 把这些格子读成了空闲。将 YAML 中的 `free_thresh` 调为 `0.196` 后，重新加载的 114,540 格与原图逐格一致，其中 3,655 格为障碍物，100,706 格为空闲，10,179 格为未知。

本次验证了静态地图读取，尚未验证自主导航。实车地图另存于 X5 的 `~/firos_ws/maps/`。

## 保存另一张地图

在 [Fortress 建图](../fortress/README.md)过程中停车，等待地图更新。在 `firos_gazebo/fortress` 目录运行以下命令，按时间戳另存地图。

```bash
bash run.sh save "../maps/sim_$(date +%Y%m%d_%H%M%S)"
```

[静态导航启动文件](../launch/navigation.launch.xml) 默认读取安装目录下的 `maps/my_map.yaml`。若要更换默认地图，请先备份旧文件，更新 YAML 和它引用的 PGM，再重新构建 `firos_gazebo`。
