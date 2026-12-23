from glob import glob
import os

from setuptools import setup


package_name = 'firos_mcu_bridge'

setup(
    name=package_name,
    version='0.1.0',
    packages=[package_name],
    data_files=[
        (
            'share/ament_index/resource_index/packages',
            ['resource/' + package_name],
        ),
        ('share/' + package_name, ['package.xml']),
        (
            os.path.join('share', package_name, 'launch'),
            glob('launch/*.launch.py'),
        ),
        (
            os.path.join('share', package_name, 'config'),
            glob('config/*.yaml'),
        ),
    ],
    install_requires=['setuptools'],
    zip_safe=True,
    maintainer='chencheng',
    maintainer_email='chencheng@todo.todo',
    description='RDK X5 MCU UART bridge for wheel odometry and IMU data.',
    license='Apache-2.0',
    entry_points={
        'console_scripts': [
            'mcu_uart_node = firos_mcu_bridge.mcu_uart_node:main',
            'mapping_manager = firos_mcu_bridge.mapping_manager:main',
        ],
    },
)
