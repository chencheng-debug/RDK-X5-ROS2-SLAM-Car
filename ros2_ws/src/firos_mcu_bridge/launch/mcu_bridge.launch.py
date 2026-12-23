import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch_ros.actions import Node


def generate_launch_description():
    package_share = get_package_share_directory('firos_mcu_bridge')
    config_file = os.path.join(
        package_share,
        'config',
        'mcu_uart.yaml',
    )
    return LaunchDescription([
        Node(
            package='firos_mcu_bridge',
            executable='mcu_uart_node',
            name='mcu_uart_node',
            output='screen',
            parameters=[config_file],
        ),
        Node(
            package='firos_mcu_bridge',
            executable='mapping_manager',
            name='mapping_manager',
            output='screen',
            parameters=[config_file],
        ),
    ])
