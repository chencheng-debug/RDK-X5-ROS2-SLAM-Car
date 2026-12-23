"""Differential-drive odometry integration with IMU heading fusion."""

from dataclasses import dataclass
import math


@dataclass(frozen=True)
class OdometrySample:
    """One integrated odometry result."""

    x: float
    y: float
    yaw: float
    linear_velocity: float
    angular_velocity: float
    wheel_yaw: float
    imu_yaw: float
    wheel_angular_velocity: float
    imu_angular_velocity: float
    angular_velocity_residual: float
    slip_detected: bool
    used_imu: bool


class DifferentialOdometry:
    """Integrate wheel ticks and fuse MCU yaw with gyro Z."""

    def __init__(
        self,
        counts_per_wheel_rev: float,
        wheel_radius_m: float,
        wheel_separation_m: float,
        use_mcu_yaw: bool,
        imu_yaw_correction_gain: float = 0.20,
        slip_threshold_rad_s: float = 0.50,
        slip_filter_alpha: float = 0.25,
    ) -> None:
        if counts_per_wheel_rev <= 0.0:
            raise ValueError('counts_per_wheel_rev must be positive')
        if wheel_radius_m <= 0.0:
            raise ValueError('wheel_radius_m must be positive')
        if wheel_separation_m <= 0.0:
            raise ValueError('wheel_separation_m must be positive')
        if not 0.0 < imu_yaw_correction_gain <= 1.0:
            raise ValueError('imu_yaw_correction_gain must be in (0, 1]')
        if slip_threshold_rad_s <= 0.0:
            raise ValueError('slip_threshold_rad_s must be positive')
        if not 0.0 < slip_filter_alpha <= 1.0:
            raise ValueError('slip_filter_alpha must be in (0, 1]')

        self._distance_per_tick = (
            2.0 * math.pi * wheel_radius_m / counts_per_wheel_rev
        )
        self._wheel_separation_m = wheel_separation_m
        self._use_mcu_yaw = use_mcu_yaw
        self._imu_yaw_correction_gain = imu_yaw_correction_gain
        self._slip_threshold_rad_s = slip_threshold_rad_s
        self._slip_filter_alpha = slip_filter_alpha

        self.x = 0.0
        self.y = 0.0
        self.yaw = 0.0
        self._wheel_yaw = 0.0

        self._imu_was_valid = False
        self._last_imu_yaw_rad = 0.0
        self._relative_imu_yaw_rad = 0.0
        self._filtered_angular_error = 0.0
        self._angular_error_initialized = False

    @staticmethod
    def _normalize_angle(angle: float) -> float:
        return math.atan2(math.sin(angle), math.cos(angle))

    def update(
        self,
        left_delta: int,
        right_delta: int,
        dt_s: float,
        imu_yaw_rad: float,
        imu_yaw_rate_rad_s: float,
        imu_valid: bool,
    ) -> OdometrySample:
        """Integrate one telemetry interval."""
        if dt_s <= 0.0:
            raise ValueError('dt_s must be positive')

        left_distance = left_delta * self._distance_per_tick
        right_distance = right_delta * self._distance_per_tick
        distance = 0.5 * (left_distance + right_distance)
        wheel_delta_yaw = (
            right_distance - left_distance
        ) / self._wheel_separation_m

        wheel_angular_velocity = wheel_delta_yaw / dt_s
        self._wheel_yaw += wheel_delta_yaw

        imu_yaw_rad = self._normalize_angle(imu_yaw_rad)
        imu_yaw_rate_rad_s = float(imu_yaw_rate_rad_s)
        use_imu = self._use_mcu_yaw and imu_valid

        if imu_valid:
            raw_angular_error = (
                wheel_angular_velocity - imu_yaw_rate_rad_s
            )
            if not self._angular_error_initialized:
                self._filtered_angular_error = raw_angular_error
                self._angular_error_initialized = True
            else:
                self._filtered_angular_error += self._slip_filter_alpha * (
                    raw_angular_error - self._filtered_angular_error
                )
        else:
            self._filtered_angular_error = 0.0
            self._angular_error_initialized = False

        has_motion = left_delta != 0 or right_delta != 0
        slip_detected = (
            imu_valid
            and (has_motion or abs(imu_yaw_rate_rad_s) > 0.05)
            and abs(self._filtered_angular_error)
            > self._slip_threshold_rad_s
        )

        previous_yaw = self.yaw
        if use_imu:
            yaw_prediction = self.yaw + imu_yaw_rate_rad_s * dt_s
            if not self._imu_was_valid:
                # Anchor relative yaw instead of snapping to MCU's absolute angle.
                self._relative_imu_yaw_rad = yaw_prediction
            else:
                imu_step = self._normalize_angle(
                    imu_yaw_rad - self._last_imu_yaw_rad
                )
                self._relative_imu_yaw_rad += imu_step

            yaw_error = self._normalize_angle(
                self._relative_imu_yaw_rad - yaw_prediction
            )
            self.yaw = (
                yaw_prediction
                + self._imu_yaw_correction_gain * yaw_error
            )
            angular_velocity = imu_yaw_rate_rad_s
        else:
            self._relative_imu_yaw_rad = self.yaw
            self.yaw += wheel_delta_yaw
            angular_velocity = wheel_angular_velocity

        self._last_imu_yaw_rad = imu_yaw_rad
        self._imu_was_valid = use_imu

        midpoint_yaw = previous_yaw + 0.5 * (self.yaw - previous_yaw)
        self.x += distance * math.cos(midpoint_yaw)
        self.y += distance * math.sin(midpoint_yaw)

        return OdometrySample(
            x=self.x,
            y=self.y,
            yaw=self.yaw,
            linear_velocity=distance / dt_s,
            angular_velocity=angular_velocity,
            wheel_yaw=self._wheel_yaw,
            imu_yaw=imu_yaw_rad,
            wheel_angular_velocity=wheel_angular_velocity,
            imu_angular_velocity=(
                imu_yaw_rate_rad_s if imu_valid else 0.0
            ),
            angular_velocity_residual=self._filtered_angular_error,
            slip_detected=slip_detected,
            used_imu=use_imu,
        )
