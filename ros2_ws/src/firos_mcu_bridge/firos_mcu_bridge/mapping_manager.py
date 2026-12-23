"""Start, pause, and stop mapping from the MCU operating mode."""

from datetime import datetime
import os
import signal
import subprocess
import time

from rclpy.executors import ExternalShutdownException
from rclpy.node import Node
from rclpy.qos import DurabilityPolicy, QoSProfile, ReliabilityPolicy
import rclpy
from slam_toolbox.srv import Pause, SaveMap
from std_msgs.msg import String, UInt8, UInt32


IDLE = 0
MAPPING = 1
PAUSED = 2
MAP_SAVED = 3


class MappingManager(Node):
    """Manage one idempotent mapping launch process."""

    def __init__(self) -> None:
        super().__init__('mapping_manager')

        default_command = [
            'ros2',
            'launch',
            'firos_lidar_bridge',
            'lidar_slam.launch.py',
        ]
        command = self.declare_parameter(
            'mapping_launch_command',
            default_command,
        ).value
        self._launch_command = [str(item) for item in command]
        self._stop_timeout_s = float(
            self.declare_parameter('mapping_stop_timeout_s', 5.0).value
        )
        self._save_map_on_stop = bool(
            self.declare_parameter('save_map_on_stop', True).value
        )
        self._map_output_dir = os.path.abspath(
            os.path.expanduser(
                str(self.declare_parameter(
                    'map_output_dir',
                    '~/firos_ws/maps',
                ).value)
            )
        )
        self._map_file_prefix = str(
            self.declare_parameter(
                'map_file_prefix',
                'map',
            ).value
        )
        self._map_save_timeout_s = float(
            self.declare_parameter(
                'map_save_timeout_s',
                4.0,
            ).value
        )
        self._map_save_ack_grace_s = float(
            self.declare_parameter(
                'map_save_ack_grace_s',
                5.0,
            ).value
        )

        self._process: subprocess.Popen | None = None
        self._requested_mode = IDLE
        self._actual_mode: int | None = None
        self._mapping_paused = False
        self._pause_pending = False
        self._stopping = False
        self._save_in_progress = False
        self._save_future = None
        self._save_deadline = 0.0
        self._pending_map_path = ''
        self._save_stop_after = False
        self._save_request_seq: int | None = None
        self._stop_final_mode = IDLE
        self._last_save_succeeded_at = 0.0

        self.create_subscription(UInt8, 'mcu_mode', self._on_mode, 10)
        self.create_subscription(
            UInt32,
            'map_save_request',
            self._on_map_save_request,
            10,
        )
        state_qos = QoSProfile(
            depth=1,
            reliability=ReliabilityPolicy.RELIABLE,
            durability=DurabilityPolicy.TRANSIENT_LOCAL,
        )
        self._state_publisher = self.create_publisher(
            UInt8,
            'mapping_state',
            state_qos,
        )
        self._pause_client = self.create_client(
            Pause,
            '/slam_toolbox/pause_new_measurements',
        )
        self._save_map_client = self.create_client(
            SaveMap,
            '/slam_toolbox/save_map',
        )
        self.create_timer(0.5, self._check_process)
        self._publish_actual_mode(IDLE)

        self.get_logger().info(
            'Mapping manager ready; waiting for MCU mode'
        )

    def _on_mode(self, message: UInt8) -> None:
        mode = int(message.data)
        if mode not in (IDLE, MAPPING, PAUSED):
            self.get_logger().warning(f'Ignoring invalid MCU mode: {mode}')
            return
        if mode == self._requested_mode:
            return

        previous_mode = self._requested_mode
        self._requested_mode = mode
        self.get_logger().info(
            f'MCU mode changed: {previous_mode} -> {mode}'
        )

        if mode == MAPPING:
            self._start_mapping()
        elif mode == PAUSED:
            self._set_paused(True)
        else:
            self._begin_stop()

    def _start_mapping(self) -> None:
        if self._save_in_progress:
            self.get_logger().warning(
                'Mapping cannot restart until the previous map is saved'
            )
            return
        if self._process is not None and self._process.poll() is None:
            if self._mapping_paused:
                self._set_paused(False)
            else:
                self.get_logger().info('Mapping is already running')
            return

        self._process = None
        try:
            self._process = subprocess.Popen(
                self._launch_command,
                env=os.environ.copy(),
                start_new_session=True,
            )
        except (OSError, ValueError) as error:
            self.get_logger().error(f'Cannot start mapping: {error}')
            return

        self._mapping_paused = False
        self._stopping = False
        self._last_save_succeeded_at = 0.0
        self._publish_actual_mode(MAPPING)
        self.get_logger().info(
            f'Mapping started, PID={self._process.pid}'
        )

    def _on_map_save_request(self, message: UInt32) -> None:
        seq = int(message.data)
        process = self._process
        if process is None or process.poll() is not None:
            if self._has_recent_save_success():
                self._stop_final_mode = MAP_SAVED
                self._publish_actual_mode(MAP_SAVED)
                self.get_logger().info(
                    f'Map save request {seq} acknowledged by recent save'
                )
                return
            self.get_logger().warning(
                f'Map save request {seq} ignored: mapping is not running'
            )
            return
        if self._save_in_progress:
            if self._save_request_seq is None:
                self._stop_final_mode = MAP_SAVED
                self._save_stop_after = True
                self.get_logger().info(
                    f'Map save request {seq} attached to active save'
                )
                return
            self.get_logger().warning(
                f'Map save request {seq} ignored: another save is running'
            )
            return
        if self._stopping:
            if self._has_recent_save_success():
                self._stop_final_mode = MAP_SAVED
                self._publish_actual_mode(MAP_SAVED)
                self.get_logger().info(
                    f'Map save request {seq} acknowledged during stop'
                )
            else:
                self.get_logger().warning(
                    f'Map save request {seq} ignored: mapping is stopping'
                )
            return

        self.get_logger().info(f'Manual map save requested: seq={seq}')
        self._start_map_save(seq=seq, stop_after_save=True)

    def _has_recent_save_success(self) -> bool:
        return (
            self._last_save_succeeded_at > 0.0
            and time.monotonic() - self._last_save_succeeded_at
            <= self._map_save_ack_grace_s
        )

    def _set_paused(self, paused: bool) -> None:
        if self._save_in_progress or self._stopping:
            return
        if self._process is None or self._process.poll() is not None:
            self.get_logger().warning(
                'Cannot change pause state because mapping is not running'
            )
            return
        if self._mapping_paused == paused or self._pause_pending:
            return
        if not self._pause_client.service_is_ready():
            self.get_logger().warning(
                'slam_toolbox pause service is not ready'
            )
            return

        self._pause_pending = True
        future = self._pause_client.call_async(Pause.Request())
        future.add_done_callback(
            lambda result: self._pause_done(result, paused)
        )

    def _pause_done(self, future, requested_pause: bool) -> None:
        self._pause_pending = False
        try:
            response = future.result()
        except Exception as error:
            self.get_logger().error(f'Pause service failed: {error}')
            return

        # Humble's Pause service reports toggle success, not the new state.
        if not response.status:
            self.get_logger().warning('slam_toolbox rejected the pause toggle')
            return
        if self._stopping or self._process is None or self._process.poll() is not None:
            return
        self._mapping_paused = requested_pause
        state = 'paused' if requested_pause else 'running'
        self.get_logger().info(f'Mapping is now {state}')
        if self._requested_mode in (MAPPING, PAUSED) and not self._save_in_progress:
            self._publish_actual_mode(PAUSED if requested_pause else MAPPING)
            # A new MCU request may have arrived while the service was busy.
            if (self._requested_mode == PAUSED) != requested_pause:
                self._set_paused(self._requested_mode == PAUSED)

    def _begin_stop(self) -> None:
        process = self._process
        if process is None or process.poll() is not None:
            self._finish_stop()
            return
        if self._save_in_progress:
            self._save_stop_after = True
            return

        self._publish_actual_mode(IDLE)
        if not self._save_map_on_stop:
            self._stop_mapping(wait=False)
            return

        self._start_map_save(seq=None, stop_after_save=True)

    def _start_map_save(
        self,
        seq: int | None,
        stop_after_save: bool,
    ) -> None:
        os.makedirs(self._map_output_dir, exist_ok=True)
        timestamp = datetime.now().strftime('%Y%m%d_%H%M%S')
        self._pending_map_path = os.path.join(
            self._map_output_dir,
            f'{self._map_file_prefix}_{timestamp}',
        )
        self._save_request_seq = seq
        self._save_stop_after = stop_after_save
        self._save_in_progress = True
        self._save_deadline = time.monotonic() + self._map_save_timeout_s
        reason = 'on MCU request' if seq is not None else 'before stop'
        self.get_logger().info(f'Saving map {reason}: {self._pending_map_path}')
        self._try_save_map()

    def _try_save_map(self) -> None:
        if not self._save_in_progress or self._save_future is not None:
            return
        if self._save_map_client.service_is_ready():
            request = SaveMap.Request()
            request.name = String(data=self._pending_map_path)
            self._save_future = self._save_map_client.call_async(request)
            self._save_future.add_done_callback(self._save_map_done)
            self._save_deadline = time.monotonic() + self._map_save_timeout_s
            return
        if time.monotonic() >= self._save_deadline:
            self.get_logger().warning(
                'Map save service did not become ready'
            )
            self._save_in_progress = False
            if self._save_stop_after and self._save_request_seq is None:
                self._stop_mapping(wait=False)

    def _save_map_done(self, future) -> None:
        self._save_future = None
        self._save_in_progress = False
        try:
            response = future.result()
            if response.result == SaveMap.Response.RESULT_SUCCESS:
                self.get_logger().info(
                    f'Map saved: {self._pending_map_path}.yaml'
                )
                saved = True
                self._last_save_succeeded_at = time.monotonic()
            else:
                self.get_logger().error(
                    f'Map save failed with result {response.result}'
                )
                saved = False
        except Exception as error:
            self.get_logger().error(f'Map save service failed: {error}')
            saved = False
        finally:
            should_stop = self._save_stop_after and (
                self._save_request_seq is None
                or saved
            )
            if should_stop:
                final_mode = (
                    MAP_SAVED
                    if self._save_request_seq is not None
                    else IDLE
                )
                self._stop_mapping(
                    wait=False,
                    final_mode=final_mode,
                )

    def _stop_mapping(
        self,
        wait: bool,
        log: bool = True,
        final_mode: int = IDLE,
    ) -> None:
        self._stop_final_mode = final_mode
        process = self._process
        if process is None or process.poll() is not None:
            self._process = None
            self._mapping_paused = False
            self._stopping = False
            self._publish_actual_mode(final_mode)
            return

        if log:
            self.get_logger().info('Stopping mapping')
        self._stopping = True
        try:
            os.killpg(process.pid, signal.SIGINT)
        except ProcessLookupError:
            pass

        if not wait:
            return
        try:
            process.wait(timeout=self._stop_timeout_s)
        except subprocess.TimeoutExpired:
            if log:
                self.get_logger().warning(
                    'Mapping did not stop in time; terminating process group'
                )
            try:
                os.killpg(process.pid, signal.SIGTERM)
                process.wait(timeout=1.0)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait(timeout=1.0)
                except (ProcessLookupError, subprocess.TimeoutExpired):
                    pass
            except ProcessLookupError:
                pass
        self._process = None
        self._mapping_paused = False
        self._stopping = False
        self._publish_actual_mode(self._stop_final_mode)

    def _finish_stop(self) -> None:
        self._process = None
        self._mapping_paused = False
        self._stopping = False
        self._save_in_progress = False
        self._save_future = None
        self._save_stop_after = False
        self._save_request_seq = None
        final_mode = self._stop_final_mode
        self._stop_final_mode = IDLE
        self._publish_actual_mode(final_mode)

    def _check_process(self) -> None:
        if self._process is None:
            return
        return_code = self._process.poll()
        if return_code is None:
            self._try_save_map()
            # An early pause can arrive before the launch has created the service.
            if (self._requested_mode == PAUSED and not self._mapping_paused
                    and not self._pause_pending and self._pause_client.service_is_ready()):
                self._set_paused(True)
            return

        if self._stopping:
            self.get_logger().info('Mapping process stopped')
        else:
            self.get_logger().error(
                f'Mapping process exited with code {return_code}'
            )
        self._finish_stop()

    def _publish_actual_mode(self, mode: int) -> None:
        if mode == self._actual_mode or not self.context.ok():
            return
        self._actual_mode = mode
        message = UInt8()
        message.data = mode
        self._state_publisher.publish(message)

    def destroy_node(self) -> None:
        # The ROS context may already be shutting down, so avoid rosout here.
        self._stop_mapping(wait=True, log=False)
        super().destroy_node()


def main(args=None) -> None:
    """Run the mapping manager."""
    rclpy.init(args=args)
    node = None
    try:
        node = MappingManager()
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
