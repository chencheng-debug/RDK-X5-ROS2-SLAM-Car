"""Generate a Humble / Fortress mapping launch without editing the original world."""
import shutil
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
gz = here.parent
desc = gz.parent / 'firos_description'
out = Path(sys.argv[1]).resolve()
dense = '--baseline' not in sys.argv[2:]
out.mkdir(parents=True, exist_ok=True)
for folder in ['meshes', 'materials']:
    link = out / folder
    if not link.exists():
        link.symlink_to(gz / 'worlds' / folder, target_is_directory=True)

def fortress(s):
    return s.replace('gz-sim-', 'ignition-gazebo-').replace('gz::sim::', 'ignition::gazebo::')

world = fortress((gz / 'worlds/test_world2_2.sdf').read_text())
assert world.count('<static>false</static>') == 27
world = world.replace("<sdf version='1.10'>", "<sdf version='1.9'>")
world = world.replace('<static>false</static>', '<static>true</static>')
world = world.replace('</world>', """
    <plugin filename="ignition-gazebo-imu-system" name="ignition::gazebo::systems::Imu"/>
  </world>""")
(out / 'fixed.sdf').write_text(world)
shutil.copytree(desc / 'urdf', out / 'urdf', dirs_exist_ok=True)
p = out / 'urdf/mobile_base_gazebo.xacro'
p.write_text(fortress(p.read_text()).replace('</robot>', """
    <gazebo reference="base_footprint_link">
        <sensor name="axle_imu" type="imu">
            <pose>0 0 0.024 0 0 0</pose>
            <topic>/sim_imu</topic>
            <always_on>true</always_on>
            <update_rate>50</update_rate>
        </sensor>
    </gazebo>
</robot>"""))
p = out / 'urdf/lidar.xacro'
p.write_text(p.read_text().replace('<noise type="gaussian">', '<noise><type>gaussian</type>'))
if dense:
    lidar = p.read_text().replace('<samples>180</samples>', '<samples>720</samples>')
    lidar = lidar.replace('<update_rate>5</update_rate>', '<update_rate>10</update_rate>')
    p.write_text(lidar.replace('180 点', '720 点').replace('5 Hz', '10 Hz'))
for p in (gz / 'config').glob('gazebo_bridge*.yaml'):
    text = p.read_text().replace('gz.msgs.', 'ignition.msgs.')
    if p.name == 'gazebo_bridge.yaml':
        # Only fused odometry may broadcast odom -> base_footprint_link.
        text = text.replace('ros_topic_name: "/tf"', 'ros_topic_name: "/wheel_tf"')
        text += """
- ros_topic_name: "/sim_imu"
  gz_topic_name: "/sim_imu"
  ros_type_name: "sensor_msgs/msg/Imu"
  gz_type_name: "ignition.msgs.IMU"
  direction: GZ_TO_ROS
"""
    (out / p.name).write_text(text)
rviz = (desc / 'rviz/urdf_config.rviz').read_text()
rviz = rviz.replace('    - Class: nav2_rviz_plugins/GoalTool', '')
(out / 'map.rviz').write_text(rviz)
params = (gz / 'config/nav2_params.yaml').read_text().split('\nslam_toolbox:')[-1]
params = params.replace('base_frame: base_link', 'base_frame: base_footprint_link')
params = params.replace('max_laser_range:', 'min_laser_range: 0.12\n    max_laser_range:')
if dense:
    params = params.replace('minimum_time_interval: 0.2', 'minimum_time_interval: 0.09')
    params = params.replace('minimum_travel_distance: 0.1', 'minimum_travel_distance: 0.05')
    params = params.replace('minimum_travel_heading: 0.1', 'minimum_travel_heading: 0.05')
(out / 'slam.yaml').write_text('slam_toolbox:' + params)
launch = (gz / 'launch/simulation.launch.xml').read_text()
launch = launch.replace('$(find-pkg-share firos_description)/urdf', str(out / 'urdf'))
launch = launch.replace('$(find-pkg-share firos_description)/rviz/urdf_config.rviz', str(out / 'map.rviz'))
launch = launch.replace('$(find-pkg-share firos_gazebo)/config', str(out))
launch = launch.replace('$(find-pkg-share firos_gazebo)/worlds/test_world2_2.sdf -r',
                        str(out / 'fixed.sdf') + ' -r -s --render-engine ogre2')
# On WSLg, OGRE1 returned only minimum ranges. Run the OGRE2 sensor
# server with Mesa software rendering, keeping the OGRE1 GUI on D3D12.
launch = launch.replace('<include file="$(find-pkg-share ros_gz_sim)',
                        '<set_env name="LIBGL_ALWAYS_SOFTWARE" value="1"/>\n'
                        '    <include file="$(find-pkg-share ros_gz_sim)')
launch = launch.replace('</include>', '''</include>
    <unset_env name="LIBGL_ALWAYS_SOFTWARE"/>
    <executable cmd="ign gazebo -g --render-engine ogre" output="screen"/>''')
launch = launch.replace('</launch>', f"""
    <executable cmd="python3 '{here / 'fusion.py'}'" output="screen"/>
    <node pkg="slam_toolbox" exec="async_slam_toolbox_node" name="slam_toolbox" output="screen">
        <param from="{out / 'slam.yaml'}"/>
    </node>
</launch>""")
(out / 'mapping.launch.xml').write_text(launch)
