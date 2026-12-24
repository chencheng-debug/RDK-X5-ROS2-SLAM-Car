"""Feed simulated wheel ticks and IMU into the X5 odometry implementation."""
import math
import sys
from pathlib import Path

import rclpy
from geometry_msgs.msg import TransformStamped
from nav_msgs.msg import Odometry
from rclpy.node import Node
from rclpy.qos import qos_profile_sensor_data
from sensor_msgs.msg import Imu, JointState
from tf2_ros import TransformBroadcaster

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'firos_mcu_bridge'))
from firos_mcu_bridge.odometry import DifferentialOdometry


def stamp(msg):
    t = msg.header.stamp
    return t.sec + t.nanosec * 1e-9


class Fusion(Node):
    def __init__(self):
        super().__init__('sim_fusion')
        self.model = DifferentialOdometry(1040, 0.024, 0.128, True)
        self.last = self.imu = self.mode = None
        self.tf = TransformBroadcaster(self)
        self.pub = self.create_publisher(Odometry, '/odom', 10)
        self.create_subscription(Imu, '/sim_imu', self.observe, qos_profile_sensor_data)
        self.create_subscription(JointState, '/joint_states', self.integrate, qos_profile_sensor_data)

    def observe(self, msg):
        self.imu = msg

    def integrate(self, msg):
        t = stamp(msg)
        if self.last and 0 <= t - self.last[0] < 0.019999:
            return
        angles = dict(zip(msg.name, msg.position))
        ticks = [round(angles['base_' + side + '_wheel_joint'] * 1040 / math.tau)
                 for side in ('left', 'right')]
        prev, self.last = self.last, (t, *ticks)
        if not prev or t <= prev[0]:
            self.model = DifferentialOdometry(1040, 0.024, 0.128, True)
            return
        yaw = rate = 0.0
        valid = self.imu is not None and abs(t - stamp(self.imu)) < 0.06
        if valid:
            q = self.imu.orientation
            rate = self.imu.angular_velocity.z
            yaw = math.atan2(2*(q.w*q.z + q.x*q.y), 1-2*(q.y*q.y + q.z*q.z))
            valid = (self.imu.orientation_covariance[0] >= 0 and math.isfinite(rate)
                     and abs(math.hypot(q.x, q.y, q.z, q.w)-1) < 0.01)
        s = self.model.update(ticks[0]-prev[1], ticks[1]-prev[2], t-prev[0], yaw, rate, valid)
        if self.mode != (s.used_imu, s.bias_ready):
            self.mode = (s.used_imu, s.bias_ready)
            self.get_logger().info(f'IMU={s.used_imu}, bias_ready={s.bias_ready}')
        tr = TransformStamped()
        tr.header.stamp = msg.header.stamp
        tr.header.frame_id = 'odom'
        tr.child_frame_id = 'base_footprint_link'
        tr.transform.translation.x, tr.transform.translation.y = s.x, s.y
        tr.transform.rotation.z = math.sin(s.yaw / 2)
        tr.transform.rotation.w = math.cos(s.yaw / 2)
        self.tf.sendTransform(tr)
        od = Odometry()
        od.header, od.child_frame_id = tr.header, tr.child_frame_id
        od.pose.pose.position.x, od.pose.pose.position.y = s.x, s.y
        od.pose.pose.orientation = tr.transform.rotation
        od.twist.twist.linear.x = s.linear_velocity
        od.twist.twist.angular.z = s.angular_velocity
        self.pub.publish(od)


if __name__ == '__main__':
    rclpy.init()
    try:
        rclpy.spin(Fusion())
    except KeyboardInterrupt:
        pass
