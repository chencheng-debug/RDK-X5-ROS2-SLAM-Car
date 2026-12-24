import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import (
    DeclareLaunchArgument,
    ExecuteProcess,
    IncludeLaunchDescription,
    TimerAction,
)
from launch.conditions import IfCondition
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node


def generate_launch_description():
    package_share = get_package_share_directory('firos_lidar_bridge')
    lidar_params = os.path.join(
        package_share, 'config', 'ydlidar_x2_gpio.yaml'
    )
    slam_params = os.path.join(
        package_share, 'config', 'slam_toolbox_real.yaml'
    )
    slam_launch = os.path.join(
        get_package_share_directory('slam_toolbox'),
        'launch',
        'online_async_launch.py',
    )
    radar_dir = os.path.expanduser('~/firos_ws/radar')

    motor = Node(
        package='firos_lidar_bridge',
        executable='ydlidar_motor_pwm',
        name='ydlidar_motor_pwm',
        output='screen',
        parameters=[{
            'pwm_pin': 32,
            'pwm_frequency': 10000,
            'duty_cycle': 38.0,
        }],
    )

    lidar = Node(
        package='ydlidar_ros2_driver',
        executable='ydlidar_ros2_driver_node',
        name='ydlidar_ros2_driver_node',
        output='screen',
        parameters=[lidar_params],
    )

    # Keep this only as a fallback for testing mapping without wheel odometry.
    static_odom_tf = Node(
        package='tf2_ros',
        executable='static_transform_publisher',
        name='stationary_odom_tf',
        arguments=['0', '0', '0', '0', '0', '0', 'odom', 'base_link'],
        condition=IfCondition(LaunchConfiguration('publish_static_odom')),
    )
    lidar_tf = Node(
        package='tf2_ros',
        executable='static_transform_publisher',
        name='lidar_mount_tf',
        # 实车里程计以轮轴中点为原点。雷达距车尾 55 mm，轮轴距车尾 25 mm。
        arguments=['0.030', '0', '0', '0', '0', '0', 'base_link', 'lidar_link'],
    )

    slam = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(slam_launch),
        launch_arguments={
            'slam_params_file': slam_params,
            'use_sim_time': 'false',
        }.items(),
    )

    radar = Node(
        package='firos_lidar_bridge',
        executable='scan_radar_viewer',
        name='scan_radar_viewer',
        output='screen',
        parameters=[{
            'scan_topic': '/scan',
            'output_dir': radar_dir,
            'max_range': 6.0,
            'update_period': 0.2,
        }],
    )

    radar_web = ExecuteProcess(
        cmd=[
            'python3',
            '-m',
            'http.server',
            '8080',
            '--bind',
            '0.0.0.0',
            '--directory',
            radar_dir,
        ],
        output='screen',
    )

    return LaunchDescription([
        DeclareLaunchArgument(
            'publish_static_odom',
            default_value='false',
            description='Publish a stationary odom transform without MCU odometry',
        ),
        motor,
        static_odom_tf,
        lidar_tf,
        TimerAction(period=1.0, actions=[lidar]),
        TimerAction(period=3.0, actions=[slam, radar]),
        TimerAction(period=4.0, actions=[radar_web]),
    ])
