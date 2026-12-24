"""ROS 2 node for MCU UART telemetry, odometry, and IMU publishing."""

import math
import time

from diagnostic_msgs.msg import DiagnosticArray, DiagnosticStatus, KeyValue
import rclpy
from rclpy.executors import ExternalShutdownException
from rclpy.node import Node
from rclpy.qos import (
    DurabilityPolicy,
    QoSProfile,
    ReliabilityPolicy,
    qos_profile_sensor_data,
)
from nav_msgs.msg import Odometry
from sensor_msgs.msg import Imu
import serial
from std_msgs.msg import UInt8, UInt32
from tf2_ros import TransformBroadcaster
from geometry_msgs.msg import TransformStamped

from firos_mcu_bridge.odometry import DifferentialOdometry
from firos_mcu_bridge.protocol import (
    FrameError,
    McuMapSaveCommand,
    McuTelemetry,
    build_ack_frame,
    parse_mcu_line,
)


class McuUartNode(Node):
    """Read MCU telemetry and publish ROS 2 sensor and odometry messages."""

    def __init__(self) -> None:
        super().__init__('mcu_uart_node')

        self._port_name = str(
            self.declare_parameter(
                'port',
                '/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0',
            ).value
        )
        self._baudrate = int(self.declare_parameter('baudrate', 115200).value)
        self._poll_period_s = (
            float(self.declare_parameter('poll_period_ms', 10).value) / 1000.0
        )
        self._line_max_bytes = int(
            self.declare_parameter('line_max_bytes', 128).value
        )
        self._frame_timeout_ms = int(
            self.declare_parameter('frame_timeout_ms', 250).value
        )
        self._reconnect_interval_s = float(
            self.declare_parameter('reconnect_interval_s', 2.0).value
        )
        self._max_encoder_delta_per_frame = int(
            self.declare_parameter(
                'max_encoder_delta_per_frame',
                50000,
            ).value
        )
        self._odom_frame = str(
            self.declare_parameter('odom_frame', 'odom').value
        )
        self._base_frame = str(
            self.declare_parameter('base_frame', 'base_link').value
        )
        self._imu_frame = str(
            self.declare_parameter('imu_frame', 'imu_link').value
        )
        self._publish_tf = bool(
            self.declare_parameter('publish_tf', True).value
        )
        self._use_mcu_yaw = bool(
            self.declare_parameter('use_mcu_yaw_for_odom', True).value
        )
        self._imu_yaw_correction_gain = float(
            self.declare_parameter(
                'imu_yaw_correction_gain',
                0.20,
            ).value
        )
        self._slip_threshold_rad_s = float(
            self.declare_parameter('slip_threshold_rad_s', 0.50).value
        )
        self._slip_filter_alpha = float(
            self.declare_parameter('slip_filter_alpha', 0.25).value
        )
        self._log_every_n_frames = int(
            self.declare_parameter('log_every_n_frames', 50).value
        )
        self._status_period_s = float(
            self.declare_parameter('status_publish_period_s', 1.0).value
        )
        self._ack_period_s = (
            float(self.declare_parameter('ack_period_ms', 500).value) / 1000.0
        )

        counts_per_wheel_rev = float(
            self.declare_parameter('counts_per_wheel_rev', 1040.0).value
        )
        wheel_radius_m = float(
            self.declare_parameter('wheel_radius_m', 0.024).value
        )
        wheel_separation_m = float(
            self.declare_parameter('wheel_separation_m', 0.128).value
        )

        self._odometry = DifferentialOdometry(
            counts_per_wheel_rev=counts_per_wheel_rev,
            wheel_radius_m=wheel_radius_m,
            wheel_separation_m=wheel_separation_m,
            use_mcu_yaw=self._use_mcu_yaw,
            imu_yaw_correction_gain=self._imu_yaw_correction_gain,
            slip_threshold_rad_s=self._slip_threshold_rad_s,
            slip_filter_alpha=self._slip_filter_alpha,
            stationary_window_s=self.declare_parameter(
                'stationary_window_s', 2.0).value,
            stationary_rate_limit_rad_s=self.declare_parameter(
                'stationary_rate_limit_rad_s', 0.02).value,
            stationary_yaw_span_rad=self.declare_parameter(
                'stationary_yaw_span_rad', 0.01).value,
            slip_confirm_s=self.declare_parameter('slip_confirm_s', 0.12).value,
            slip_max_reduction=self.declare_parameter(
                'slip_max_reduction', 0.75).value,
        )
        ticks_per_meter = (
            counts_per_wheel_rev / (2.0 * math.pi * wheel_radius_m)
        )

        self._odom_publisher = self.create_publisher(Odometry, 'odom', 10)
        self._imu_publisher = self.create_publisher(
            Imu,
            'imu/data_raw',
            qos_profile_sensor_data,
        )
        self._diagnostic_publisher = self.create_publisher(
            DiagnosticArray,
            'diagnostics',
            10,
        )
        self._mode_publisher = self.create_publisher(UInt8, 'mcu_mode', 10)
        self._map_save_request_publisher = self.create_publisher(
            UInt32,
            'map_save_request',
            10,
        )
        self._tf_broadcaster = TransformBroadcaster(self)

        state_qos = QoSProfile(
            depth=1,
            reliability=ReliabilityPolicy.RELIABLE,
            durability=DurabilityPolicy.TRANSIENT_LOCAL,
        )
        self._actual_mapping_mode: int | None = None
        self.create_subscription(
            UInt8,
            'mapping_state',
            self._on_mapping_state,
            state_qos,
        )

        self._serial: serial.Serial | None = None
        self._last_open_attempt = 0.0
        self._last_open_error_log = 0.0
        self._last_write_error_log = 0.0
        self._rx_buffer = bytearray()
        self._ack_frames_sent = 0

        self._valid_frames = 0
        self._valid_commands = 0
        self._invalid_frames = 0
        self._oversized_lines = 0
        self._lost_frames = 0
        self._duplicate_frames = 0
        self._time_resets = 0
        self._encoder_resets = 0
        self._slip_frames = 0
        self._reduced_frames = 0
        self._last_frame_monotonic = 0.0
        self._last_telemetry: McuTelemetry | None = None
        self._last_odometry = None
        self._last_map_save_request: int | None = None

        self._previous_seq: int | None = None
        self._previous_tick_ms: int | None = None
        self._previous_left_ticks: int | None = None
        self._previous_right_ticks: int | None = None

        self._poll_timer = self.create_timer(
            self._poll_period_s,
            self._poll_serial,
        )
        self._status_timer = self.create_timer(
            self._status_period_s,
            self._publish_diagnostics,
        )
        self.create_timer(self._ack_period_s, self._send_mapping_ack)

        self.get_logger().info(
            f'MCU UART listening on {self._port_name} at {self._baudrate} 8N1'
        )
        self.get_logger().info(
            f'Wheel geometry: CPR={counts_per_wheel_rev:.1f}, '
            f'radius={wheel_radius_m:.4f} m, '
            f'ticks_per_meter={ticks_per_meter:.2f}, '
            f'track_width={wheel_separation_m:.4f} m'
        )

    def _try_open_serial(self) -> bool:
        now = time.monotonic()
        if now - self._last_open_attempt < self._reconnect_interval_s:
            return False
        self._last_open_attempt = now

        try:
            self._serial = serial.Serial(
                port=self._port_name,
                baudrate=self._baudrate,
                bytesize=serial.EIGHTBITS,
                parity=serial.PARITY_NONE,
                stopbits=serial.STOPBITS_ONE,
                timeout=0.0,
                write_timeout=0.2,
                rtscts=False,
                dsrdtr=False,
                exclusive=True,
            )
        except (serial.SerialException, OSError) as exc:
            self._serial = None
            if now - self._last_open_error_log >= 5.0:
                self._last_open_error_log = now
                self.get_logger().warning(f'Cannot open MCU UART: {exc}')
            return False

        self._rx_buffer.clear()
        self.get_logger().info(f'MCU UART opened: {self._port_name}')
        if self._actual_mapping_mode is not None:
            return self._write_mapping_ack(self._actual_mapping_mode)
        return True

    def _close_serial(self) -> None:
        if self._serial is None:
            return
        try:
            self._serial.close()
        except (serial.SerialException, OSError):
            pass
        self._serial = None

    def _on_mapping_state(self, message: UInt8) -> None:
        actual_mode = int(message.data)
        if actual_mode not in (0, 1, 2, 3):
            self.get_logger().warning(
                f'Ignoring invalid mapping state: {actual_mode}'
            )
            return
        if actual_mode == self._actual_mapping_mode:
            return

        previous_mode = self._actual_mapping_mode
        self._actual_mapping_mode = actual_mode
        self.get_logger().info(
            f'Mapping state changed: {previous_mode} -> {actual_mode}'
        )
        self._write_mapping_ack(actual_mode)

    def _send_mapping_ack(self) -> None:
        if self._actual_mapping_mode is not None:
            self._write_mapping_ack(self._actual_mapping_mode)

    def _write_mapping_ack(self, actual_mode: int) -> bool:
        if self._serial is None:
            return False
        try:
            self._serial.write(build_ack_frame(actual_mode))
        except (serial.SerialException, OSError) as exc:
            now = time.monotonic()
            if now - self._last_write_error_log >= 5.0:
                self._last_write_error_log = now
                self.get_logger().error(f'MCU UART write failed: {exc}')
            self._close_serial()
            return False

        self._ack_frames_sent += 1
        return True

    def _poll_serial(self) -> None:
        if self._serial is None and not self._try_open_serial():
            return

        try:
            pending = self._serial.in_waiting
            if pending:
                self._rx_buffer.extend(self._serial.read(pending))
        except (serial.SerialException, OSError) as exc:
            self.get_logger().error(f'MCU UART read failed: {exc}')
            self._close_serial()
            return

        while True:
            newline_index = self._rx_buffer.find(b'\n')
            if newline_index < 0:
                break
            raw_line = bytes(self._rx_buffer[:newline_index + 1])
            del self._rx_buffer[:newline_index + 1]
            if len(raw_line) > self._line_max_bytes:
                self._oversized_lines += 1
                continue
            self._handle_raw_line(raw_line)

        if len(self._rx_buffer) > self._line_max_bytes:
            self._oversized_lines += 1
            self._rx_buffer.clear()

    def _handle_raw_line(self, raw_line: bytes) -> None:
        try:
            parsed = parse_mcu_line(raw_line)
        except FrameError as exc:
            self._invalid_frames += 1
            if self._invalid_frames <= 5 or self._invalid_frames % 50 == 0:
                self.get_logger().warning(
                    f'Invalid MCU frame ({self._invalid_frames}): {exc}'
                )
            return

        if isinstance(parsed, McuMapSaveCommand):
            self._valid_commands += 1
            self._last_map_save_request = parsed.seq
            self._map_save_request_publisher.publish(
                UInt32(data=parsed.seq)
            )
            self.get_logger().info(
                f'MCU map save request: seq={parsed.seq}'
            )
            return

        telemetry = parsed
        self._valid_frames += 1
        self._last_frame_monotonic = time.monotonic()
        arrived_at = self.get_clock().now().to_msg()
        self._publish_mode(telemetry.mode)
        self._process_telemetry(telemetry, arrived_at)
        self._last_telemetry = telemetry

        if (
            self._log_every_n_frames > 0
            and self._valid_frames % self._log_every_n_frames == 0
        ):
            self.get_logger().info(
                'MCU frame '
                f'seq={telemetry.seq} cl={telemetry.left_ticks} '
                f'cr={telemetry.right_ticks} '
                f'yaw={telemetry.yaw_mdeg / 1000.0:.3f}deg '
                f'gz={telemetry.gyro_z_mdps / 1000.0:.3f}deg/s '
                f't={telemetry.mcu_tick_ms} flags=0x{telemetry.flags:04X} '
                f'mode={telemetry.mode}'
            )
            if self._last_odometry is not None:
                sample = self._last_odometry
                self.get_logger().info(
                    'Odom '
                    f'x={sample.x:+.4f}m y={sample.y:+.4f}m '
                    f'yaw={math.degrees(sample.yaw):+.3f}deg '
                    f'wheel_yaw={math.degrees(sample.wheel_yaw):+.3f}deg '
                    f'omega_wheel={sample.wheel_angular_velocity:+.3f}rad/s '
                    f'omega_imu={sample.imu_angular_velocity:+.3f}rad/s '
                    f'residual={sample.angular_velocity_residual:+.3f}rad/s '
                    f'slip={sample.slip_detected} used_imu={sample.used_imu} '
                    f'still={sample.stationary} bias={sample.gyro_bias_rad_s:+.5f} '
                    f'scale={sample.distance_scale:.3f}'
                )

    def _process_telemetry(self, telemetry: McuTelemetry, stamp) -> None:
        self._publish_imu(telemetry, stamp)

        if self._previous_seq is not None:
            sequence_delta = (
                telemetry.seq - self._previous_seq
            ) & 0xFFFFFFFF
            if sequence_delta == 0 and telemetry.mcu_tick_ms == self._previous_tick_ms:
                self._duplicate_frames += 1
                return
            if sequence_delta >= 2**31:
                # A restarted MCU must not inject a huge loss count or yaw step.
                self._time_resets += 1
                self._reset_motion_baseline(telemetry)
                return
            if sequence_delta > 1:
                self._lost_frames += sequence_delta - 1

        if (
            self._previous_tick_ms is None
            or self._previous_left_ticks is None
            or self._previous_right_ticks is None
        ):
            self._set_motion_baseline(telemetry)
            return

        delta_t_ms = (
            telemetry.mcu_tick_ms - self._previous_tick_ms
        ) & 0xFFFFFFFF
        if (
            delta_t_ms == 0
            or delta_t_ms > self._frame_timeout_ms
        ):
            self._time_resets += 1
            self._reset_motion_baseline(telemetry)
            return

        left_delta = self._signed_count_delta(
            telemetry.left_ticks,
            self._previous_left_ticks,
        )
        right_delta = self._signed_count_delta(
            telemetry.right_ticks,
            self._previous_right_ticks,
        )
        if (
            not telemetry.encoders_valid
            or (self._last_telemetry is not None
                and not self._last_telemetry.encoders_valid)
            or abs(left_delta) > self._max_encoder_delta_per_frame
            or abs(right_delta) > self._max_encoder_delta_per_frame
        ):
            self._encoder_resets += 1
            self._reset_motion_baseline(telemetry)
            return

        dt_s = delta_t_ms / 1000.0
        imu_yaw_rad = math.radians(telemetry.yaw_mdeg / 1000.0)
        imu_yaw_rate_rad_s = math.radians(
            telemetry.gyro_z_mdps / 1000.0
        )
        odometry = self._odometry.update(
            left_delta=left_delta,
            right_delta=right_delta,
            dt_s=dt_s,
            imu_yaw_rad=imu_yaw_rad,
            imu_yaw_rate_rad_s=imu_yaw_rate_rad_s,
            imu_valid=telemetry.imu_valid,
        )
        if odometry.slip_detected:
            self._slip_frames += 1
        if odometry.distance_scale < 1.0:
            self._reduced_frames += 1
        self._last_odometry = odometry
        self._publish_odometry(odometry, stamp)
        self._set_motion_baseline(telemetry)

    def _reset_motion_baseline(self, telemetry: McuTelemetry) -> None:
        self._odometry.reset_tracking()
        self._last_odometry = None
        self._set_motion_baseline(telemetry)

    def _set_motion_baseline(self, telemetry: McuTelemetry) -> None:
        self._previous_seq = telemetry.seq
        self._previous_tick_ms = telemetry.mcu_tick_ms
        self._previous_left_ticks = telemetry.left_ticks
        self._previous_right_ticks = telemetry.right_ticks

    @staticmethod
    def _signed_count_delta(current: int, previous: int) -> int:
        delta = (current - previous) & 0xFFFFFFFF
        if delta >= 2**31:
            delta -= 2**32
        return delta

    def _publish_mode(self, mode: int) -> None:
        message = UInt8()
        message.data = mode
        self._mode_publisher.publish(message)

    @staticmethod
    def _yaw_to_quaternion(yaw: float):
        return (
            0.0,
            0.0,
            math.sin(0.5 * yaw),
            math.cos(0.5 * yaw),
        )

    def _publish_odometry(self, odometry, stamp) -> None:
        message = Odometry()
        message.header.stamp = stamp
        message.header.frame_id = self._odom_frame
        message.child_frame_id = self._base_frame
        message.pose.pose.position.x = odometry.x
        message.pose.pose.position.y = odometry.y
        (
            message.pose.pose.orientation.x,
            message.pose.pose.orientation.y,
            message.pose.pose.orientation.z,
            message.pose.pose.orientation.w,
        ) = self._yaw_to_quaternion(odometry.yaw)
        message.twist.twist.linear.x = odometry.linear_velocity
        message.twist.twist.angular.z = odometry.angular_velocity

        position_variance = 0.05 if odometry.slip_detected else 0.02
        yaw_variance = 0.25 if odometry.slip_detected else 0.05
        if not odometry.used_imu:
            yaw_variance = 0.15

        message.pose.covariance[0] = position_variance
        message.pose.covariance[7] = position_variance
        message.pose.covariance[14] = 1.0e6
        message.pose.covariance[21] = 1.0e6
        message.pose.covariance[28] = 1.0e6
        message.pose.covariance[35] = yaw_variance
        message.twist.covariance[0] = 0.10 if odometry.slip_detected else 0.01
        message.twist.covariance[7] = 1.0e6
        message.twist.covariance[14] = 1.0e6
        message.twist.covariance[21] = 1.0e6
        message.twist.covariance[28] = 1.0e6
        message.twist.covariance[35] = (
            0.20 if odometry.slip_detected else 0.03
        )

        self._odom_publisher.publish(message)
        if self._publish_tf:
            self._publish_odom_tf(odometry, stamp)

    def _publish_odom_tf(self, odometry, stamp) -> None:
        transform = TransformStamped()
        transform.header.stamp = stamp
        transform.header.frame_id = self._odom_frame
        transform.child_frame_id = self._base_frame
        transform.transform.translation.x = odometry.x
        transform.transform.translation.y = odometry.y
        (
            transform.transform.rotation.x,
            transform.transform.rotation.y,
            transform.transform.rotation.z,
            transform.transform.rotation.w,
        ) = self._yaw_to_quaternion(odometry.yaw)
        self._tf_broadcaster.sendTransform(transform)

    def _publish_imu(self, telemetry: McuTelemetry, stamp) -> None:
        message = Imu()
        message.header.stamp = stamp
        message.header.frame_id = self._imu_frame

        if telemetry.imu_valid:
            yaw = math.radians(telemetry.yaw_mdeg / 1000.0)
            (
                message.orientation.x,
                message.orientation.y,
                message.orientation.z,
                message.orientation.w,
            ) = self._yaw_to_quaternion(yaw)
            message.angular_velocity.z = math.radians(
                telemetry.gyro_z_mdps / 1000.0
            )
            message.orientation_covariance[0] = 0.05
            message.orientation_covariance[4] = 0.05
            message.orientation_covariance[8] = 0.10
            message.angular_velocity_covariance[0] = 0.02
            message.angular_velocity_covariance[4] = 0.02
            message.angular_velocity_covariance[8] = 0.02
        else:
            message.orientation_covariance[0] = -1.0
            message.angular_velocity_covariance[0] = -1.0

        message.orientation.x = 0.0
        message.orientation.y = 0.0
        message.linear_acceleration_covariance[0] = -1.0
        self._imu_publisher.publish(message)

    def _publish_diagnostics(self) -> None:
        status = DiagnosticStatus()
        status.name = 'firos_mcu_bridge: MCU UART'
        status.hardware_id = self._port_name

        now = time.monotonic()
        age_ms = (
            (now - self._last_frame_monotonic) * 1000.0
            if self._last_frame_monotonic > 0.0
            else None
        )
        if self._serial is None:
            status.level = DiagnosticStatus.ERROR
            status.message = 'serial port is not open'
        elif age_ms is None or age_ms > self._frame_timeout_ms:
            status.level = DiagnosticStatus.WARN
            status.message = 'no recent valid MCU frame'
        else:
            status.level = DiagnosticStatus.OK
            status.message = 'MCU telemetry is active'

        values = {
            'port': self._port_name,
            'valid_frames': str(self._valid_frames),
            'valid_commands': str(self._valid_commands),
            'invalid_frames': str(self._invalid_frames),
            'oversized_lines': str(self._oversized_lines),
            'lost_frames': str(self._lost_frames),
            'duplicate_frames': str(self._duplicate_frames),
            'time_resets': str(self._time_resets),
            'encoder_resets': str(self._encoder_resets),
            'slip_frames': str(self._slip_frames),
            'reduced_frames': str(self._reduced_frames),
            'last_frame_age_ms': (
                f'{age_ms:.1f}' if age_ms is not None else 'none'
            ),
        }
        if self._last_telemetry is not None:
            telemetry = self._last_telemetry
            values.update({
                'seq': str(telemetry.seq),
                'cl': str(telemetry.left_ticks),
                'cr': str(telemetry.right_ticks),
                'yaw_mdeg': str(telemetry.yaw_mdeg),
                'gz_mdps': str(telemetry.gyro_z_mdps),
                'mcu_tick_ms': str(telemetry.mcu_tick_ms),
                'flags': f'0x{telemetry.flags:04X}',
                'mode': str(telemetry.mode),
            })
        if self._actual_mapping_mode is not None:
            values.update({
                'actual_mapping_mode': str(self._actual_mapping_mode),
                'ack_frames_sent': str(self._ack_frames_sent),
            })
        if self._last_map_save_request is not None:
            values['last_map_save_request'] = str(
                self._last_map_save_request
            )
        if self._last_odometry is not None:
            sample = self._last_odometry
            values.update({
                'x_m': f'{sample.x:.6f}',
                'y_m': f'{sample.y:.6f}',
                'yaw_deg': f'{math.degrees(sample.yaw):.3f}',
                'wheel_yaw_deg': f'{math.degrees(sample.wheel_yaw):.3f}',
                'omega_wheel_rad_s': (
                    f'{sample.wheel_angular_velocity:.4f}'
                ),
                'omega_imu_rad_s': (
                    f'{sample.imu_angular_velocity:.4f}'
                ),
                'angular_residual_rad_s': (
                    f'{sample.angular_velocity_residual:.4f}'
                ),
                'slip_active': str(sample.slip_detected),
                'used_imu': str(sample.used_imu),
                'stationary': str(sample.stationary),
                'gyro_bias_ready': str(sample.bias_ready),
                'gyro_bias_rad_s': f'{sample.gyro_bias_rad_s:.6f}',
                'distance_scale': f'{sample.distance_scale:.3f}',
                'linear_velocity_m_s': f'{sample.linear_velocity:.4f}',
            })

        status.values = [
            KeyValue(key=key, value=value)
            for key, value in values.items()
        ]
        array = DiagnosticArray()
        array.header.stamp = self.get_clock().now().to_msg()
        array.status = [status]
        self._diagnostic_publisher.publish(array)

    def destroy_node(self) -> None:
        self._close_serial()
        super().destroy_node()


def main(args=None) -> None:
    """Run the MCU UART node."""
    rclpy.init(args=args)
    node = None
    try:
        node = McuUartNode()
        rclpy.spin(node)
    except (KeyboardInterrupt, ExternalShutdownException):
        pass
    finally:
        if node is not None:
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == '__main__':
    main()
