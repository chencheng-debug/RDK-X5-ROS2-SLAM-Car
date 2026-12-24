# 仿真地图

[本次键盘建图预览](my_map.png) 来自 Gazebo test_world2_2 的静态副本。原始地图为 my_map.yaml 和 my_map.pgm，分辨率 0.05 m，278 × 402 格。上方有斜向散点，下部有墙线重影，未完成闭环及导航验收。请勿用于实车导航。

[建图、IMU 对照测试和新参数复测](../fortress/README.md)

navigation.launch.xml 默认读取 my_map.yaml，更新后需重新构建 firos_gazebo。新生成的其他地图仍默认忽略。实车地图由 X5 保存到 ~/firos_ws/maps/。
