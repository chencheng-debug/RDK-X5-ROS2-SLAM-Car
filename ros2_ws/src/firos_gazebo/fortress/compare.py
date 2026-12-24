"""Compare Gazebo wheel odometry and the X5 fusion to matched world poses."""
import json
import math
import subprocess
import tempfile
import time

import rclpy
from nav_msgs.msg import Odometry


def collect():
    node = rclpy.create_node('compare_sim_odometry')
    samples = {'/odom': [], '/odometry': []}

    def record(msg, topic):
        t = msg.header.stamp
        p = msg.pose.pose.position
        q = msg.pose.pose.orientation
        samples[topic].append((t.sec + t.nanosec * 1e-9, 2 * math.atan2(q.z, q.w), p.x, p.y))

    for topic in samples:
        node.create_subscription(Odometry, topic, lambda msg, k=topic: record(msg, k), 20)
    truth = []
    with tempfile.TemporaryFile(mode='w+') as data:
        command = ['ign', 'topic', '-e', '-t', '/world/empty/dynamic_pose/info',
                   '--json-output', '-n', '300']
        with subprocess.Popen(command, stdout=data) as proc:
            try:
                end = time.monotonic() + 20
                while proc.poll() is None and time.monotonic() < end:
                    rclpy.spin_once(node, timeout_sec=0.05)
                if proc.poll() != 0:
                    raise RuntimeError('No complete world pose stream. Is the simulation running?')
            finally:
                if proc.poll() is None:
                    proc.terminate()
        data.seek(0)
        for line in data:
            msg = json.loads(line)
            t = msg['header']['stamp']
            pose = next(i for i in msg['pose'] if i['name'] == 'firosbot')
            q, p = pose['orientation'], pose['position']
            truth.append((int(t.get('sec', 0)) + t.get('nsec', 0)*1e-9,
                          2 * math.atan2(q.get('z', 0), q['w']), p.get('x', 0), p.get('y', 0)))
    return truth, samples


def report(truth, samples):
    print(f'Sim time {truth[0][0]:.3f} to {truth[-1][0]:.3f} s')
    for topic, rows in samples.items():
        errors = []
        for t, yaw, x, y in rows:
            ts, heading, u, v = min(truth, key=lambda r: abs(r[0] - t))
            if abs(ts - t) < 0.01:
                angle = abs(math.degrees(math.remainder(yaw - heading, math.tau)))
                errors.append((angle, math.hypot(x - u, y - v)))
        if not errors:
            raise RuntimeError(f'No matching timestamps for {topic}')
        deg, metres = [sum(col) / len(col) for col in zip(*errors)]
        print(f'{topic}  n={len(errors)}  mean |yaw error|={deg:.3f} deg  mean distance={metres:.4f} m')


if __name__ == '__main__':
    rclpy.init()
    try:
        report(*collect())
    finally:
        rclpy.shutdown()
