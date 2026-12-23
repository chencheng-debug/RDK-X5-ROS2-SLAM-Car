# 仿真导航地图

静态导航入口 `my_robot_nav_launch.xml` 默认读取这里的 `my_map.yaml`。请将自己保存的仿真地图配置和图像放在本目录，确认 YAML 中的 `image` 字段与图像文件名一致，再重新构建 `my_robot_bringup`。

仓库默认忽略本目录的地图数据。实车地图由 X5 保存到 `~/firos_ws/maps/`。
