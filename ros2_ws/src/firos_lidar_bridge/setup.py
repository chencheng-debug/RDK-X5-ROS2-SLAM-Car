from glob import glob
import os

from setuptools import setup


package_name = 'firos_lidar_bridge'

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
    description='RDK X5 GPIO motor control and YDLIDAR X2 integration.',
    license='Apache-2.0',
    entry_points={
        'console_scripts': [
            'ydlidar_motor_pwm = '
            'firos_lidar_bridge.ydlidar_motor_pwm:main',
            'ydlidar_motor_stop = '
            'firos_lidar_bridge.ydlidar_motor_stop:main',
            'scan_radar_viewer = '
            'firos_lidar_bridge.scan_radar_viewer:main',
        ],
    },
)
