#!/usr/bin/env python3

import math
import os
import tempfile
import time

import matplotlib

matplotlib.use('Agg')

import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
import rclpy  # noqa: E402
from nav_msgs.msg import OccupancyGrid  # noqa: E402
from rclpy.node import Node  # noqa: E402
from rclpy.qos import (  # noqa: E402
    DurabilityPolicy,
    QoSProfile,
    ReliabilityPolicy,
    qos_profile_sensor_data,
)
from sensor_msgs.msg import LaserScan  # noqa: E402


class ScanRadarViewer(Node):
    """Render live scan and occupancy map data for a browser."""

    def __init__(self):
        super().__init__('scan_radar_viewer')
        self.declare_parameter('scan_topic', '/scan')
        self.declare_parameter('map_topic', '/map')
        self.declare_parameter('output_dir', '~/firos_ws/radar')
        self.declare_parameter('max_range', 8.0)
        self.declare_parameter('update_period', 0.2)

        self.scan_topic = self.get_parameter('scan_topic').value
        self.map_topic = self.get_parameter('map_topic').value
        self.output_dir = os.path.abspath(
            os.path.expanduser(self.get_parameter('output_dir').value)
        )
        self.max_range = float(self.get_parameter('max_range').value)
        self.update_period = float(
            self.get_parameter('update_period').value
        )

        if self.max_range <= 0.0:
            raise ValueError('max_range must be positive')
        if self.update_period <= 0.0:
            raise ValueError('update_period must be positive')

        os.makedirs(self.output_dir, exist_ok=True)
        self.image_path = os.path.join(
            self.output_dir,
            'viewer_latest.png',
        )
        self.last_render_time = 0.0
        self.last_scan_time = None
        self.last_map_time = None
        self.last_point_count = 0
        self.scan_points = np.empty((0, 2), dtype=np.float32)
        self.map_data = None
        self.map_geometry = None
        self.map_known_count = 0
        self.map_occupied_count = 0

        self.figure, (self.scan_axes, self.map_axes) = plt.subplots(
            1,
            2,
            figsize=(13, 6.5),
            dpi=90,
        )
        self._write_html()
        self._render()

        map_qos = QoSProfile(
            depth=1,
            reliability=ReliabilityPolicy.RELIABLE,
            durability=DurabilityPolicy.TRANSIENT_LOCAL,
        )
        self.create_subscription(
            LaserScan,
            self.scan_topic,
            self._scan_callback,
            qos_profile_sensor_data,
        )
        self.create_subscription(
            OccupancyGrid,
            self.map_topic,
            self._map_callback,
            map_qos,
        )
        self.get_logger().info(
            'Combined viewer will be written to %s' % self.image_path
        )

    def _scan_callback(self, message):
        ranges = np.asarray(message.ranges, dtype=np.float32)
        if ranges.size == 0:
            return

        angles = (
            float(message.angle_min)
            + np.arange(ranges.size, dtype=np.float32)
            * float(message.angle_increment)
        )
        minimum = max(float(message.range_min), 0.05)
        maximum = min(float(message.range_max), self.max_range)
        valid = (
            np.isfinite(ranges)
            & (ranges >= minimum)
            & (ranges <= maximum)
        )
        selected_ranges = ranges[valid]
        selected_angles = angles[valid]
        self.scan_points = np.column_stack((
            selected_ranges * np.cos(selected_angles),
            selected_ranges * np.sin(selected_angles),
        ))
        self.last_scan_time = time.monotonic()
        self.last_point_count = int(self.scan_points.shape[0])
        self._render_if_due()

    def _map_callback(self, message):
        width = int(message.info.width)
        height = int(message.info.height)
        if width <= 0 or height <= 0:
            return
        data = np.asarray(message.data, dtype=np.int16)
        if data.size != width * height:
            self.get_logger().warning(
                'Ignoring malformed occupancy grid data'
            )
            return

        self.map_data = data.reshape((height, width))
        self.map_geometry = (
            float(message.info.resolution),
            float(message.info.origin.position.x),
            float(message.info.origin.position.y),
            width,
            height,
        )
        self.map_known_count = int(np.count_nonzero(self.map_data >= 0))
        self.map_occupied_count = int(
            np.count_nonzero(self.map_data >= 65)
        )
        self.last_map_time = time.monotonic()
        self._render_if_due()

    def _render_if_due(self):
        now = time.monotonic()
        if now - self.last_render_time < self.update_period:
            return
        self.last_render_time = now
        self._render()

    def _render(self):
        self.figure.patch.set_facecolor('#08131c')
        self._draw_scan()
        self._draw_map()
        self.figure.tight_layout(pad=1.2)
        self._save_image()

    def _draw_scan(self):
        axes = self.scan_axes
        axes.clear()
        axes.set_facecolor('#071018')

        for radius in np.arange(2.0, self.max_range + 0.1, 2.0):
            axes.add_patch(plt.Circle(
                (0.0, 0.0),
                radius,
                fill=False,
                color='#24465a',
                linewidth=0.8,
            ))
            axes.text(
                radius,
                0.12,
                '%.0fm' % radius,
                color='#6d94aa',
                fontsize=8,
            )

        for angle in np.deg2rad(
            [0, 45, 90, 135, 180, 225, 270, 315]
        ):
            axes.plot(
                [0.0, self.max_range * math.cos(angle)],
                [0.0, self.max_range * math.sin(angle)],
                color='#173241',
                linewidth=0.7,
            )

        if self.scan_points.size:
            axes.scatter(
                self.scan_points[:, 0],
                self.scan_points[:, 1],
                s=7,
                c='#4de3ff',
                alpha=0.9,
                linewidths=0,
            )

        axes.scatter(
            [0.0],
            [0.0],
            s=46,
            c='#ffb547',
            marker='>',
            linewidths=0,
        )
        axes.set_xlim(-self.max_range, self.max_range)
        axes.set_ylim(-self.max_range, self.max_range)
        axes.set_aspect('equal', adjustable='box')
        axes.set_xlabel('X (m)', color='#9ab6c6')
        axes.set_ylabel('Y (m)', color='#9ab6c6')
        axes.tick_params(colors='#6d94aa', labelsize=8)
        axes.grid(False)
        for spine in axes.spines.values():
            spine.set_color('#24465a')

        scan_age = self._age_text(self.last_scan_time)
        axes.set_title(
            'Laser scan | %d points | %s'
            % (self.last_point_count, scan_age),
            color='#d8edf7',
            fontsize=12,
            loc='left',
        )

    def _draw_map(self):
        axes = self.map_axes
        axes.clear()
        axes.set_facecolor('#071018')

        if self.map_data is None or self.map_geometry is None:
            axes.text(
                0.5,
                0.5,
                'Waiting for /map',
                color='#8ba9b9',
                fontsize=14,
                ha='center',
                va='center',
                transform=axes.transAxes,
            )
            axes.set_title(
                'Occupancy map',
                color='#d8edf7',
                fontsize=12,
                loc='left',
            )
        else:
            resolution, origin_x, origin_y, width, height = (
                self.map_geometry
            )
            red, green, blue = self._occupancy_colors(self.map_data)
            axes.imshow(
                np.dstack((red, green, blue)),
                origin='lower',
                extent=[
                    origin_x,
                    origin_x + width * resolution,
                    origin_y,
                    origin_y + height * resolution,
                ],
                interpolation='nearest',
                aspect='equal',
            )
            axes.set_xlabel('X (m)', color='#9ab6c6')
            axes.set_ylabel('Y (m)', color='#9ab6c6')
            axes.tick_params(colors='#6d94aa', labelsize=8)
            axes.grid(
                True,
                color='#315165',
                alpha=0.35,
                linewidth=0.5,
            )
            for spine in axes.spines.values():
                spine.set_color('#24465a')
            map_age = self._age_text(self.last_map_time)
            axes.set_title(
                'Occupancy map | %dx%d | %d known | %d hit | %s'
                % (
                    width,
                    height,
                    self.map_known_count,
                    self.map_occupied_count,
                    map_age,
                ),
                color='#d8edf7',
                fontsize=12,
                loc='left',
            )

    @staticmethod
    def _occupancy_colors(data):
        height, width = data.shape
        red = np.full((height, width), 0.035, dtype=np.float32)
        green = np.full((height, width), 0.075, dtype=np.float32)
        blue = np.full((height, width), 0.11, dtype=np.float32)

        free = data == 0
        red[free] = 0.78
        green[free] = 0.88
        blue[free] = 0.89

        uncertain = (data > 0) & (data < 65)
        red[uncertain] = 0.86
        green[uncertain] = 0.58
        blue[uncertain] = 0.30

        occupied = data >= 65
        red[occupied] = 0.94
        green[occupied] = 0.31
        blue[occupied] = 0.23
        return red, green, blue

    @staticmethod
    def _age_text(timestamp):
        if timestamp is None:
            return 'no data'
        return '%.1fs ago' % (time.monotonic() - timestamp)

    def _save_image(self):
        descriptor, temporary_path = tempfile.mkstemp(
            prefix='.viewer_latest_',
            suffix='.png',
            dir=self.output_dir,
        )
        os.close(descriptor)
        try:
            self.figure.savefig(
                temporary_path,
                format='png',
                dpi=90,
                bbox_inches='tight',
                pad_inches=0.08,
                facecolor=self.figure.get_facecolor(),
            )
            os.replace(temporary_path, self.image_path)
        finally:
            if os.path.exists(temporary_path):
                os.unlink(temporary_path)

    def _write_html(self):
        html_path = os.path.join(self.output_dir, 'index.html')
        html = """<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>X5 SLAM Viewer</title>
  <style>
    html, body {
      margin: 0;
      min-height: 100%;
      background: #08131c;
    }
    body {
      display: grid;
      place-items: center;
      overflow-x: hidden;
    }
    img {
      display: block;
      width: min(98vw, 1500px);
      height: auto;
    }
  </style>
</head>
<body>
  <img id="viewer" src="viewer_latest.png" alt="SLAM viewer">
  <script>
    const viewer = document.getElementById('viewer');
    setInterval(() => {
      viewer.src = 'viewer_latest.png?t=' + Date.now();
    }, 250);
  </script>
</body>
</html>
"""
        temporary_path = html_path + '.tmp'
        with open(temporary_path, 'w', encoding='ascii') as stream:
            stream.write(html)
        os.replace(temporary_path, html_path)


def main(args=None):
    rclpy.init(args=args)
    node = None
    try:
        node = ScanRadarViewer()
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        if node is not None:
            plt.close(node.figure)
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == '__main__':
    main()
