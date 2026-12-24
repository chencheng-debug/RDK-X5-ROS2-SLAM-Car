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
    stationary: bool
    gyro_bias_rad_s: float
    bias_ready: bool
    distance_scale: float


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
        stationary_window_s: float = 2.0,
        stationary_rate_limit_rad_s: float = 0.02,
        stationary_yaw_span_rad: float = 0.01,
        slip_confirm_s: float = 0.12,
        slip_max_reduction: float = 0.75,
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
        for value in (stationary_window_s, stationary_rate_limit_rad_s,
                      stationary_yaw_span_rad, slip_confirm_s):
            if not math.isfinite(value) or value <= 0.0:
                raise ValueError('stationary and slip limits must be positive')
        if not 0.0 <= slip_max_reduction <= 1.0:
            raise ValueError('slip_max_reduction must be in [0, 1]')

        self._distance_per_tick = (
            2.0 * math.pi * wheel_radius_m / counts_per_wheel_rev
        )
        self._wheel_separation_m = wheel_separation_m
        self._use_mcu_yaw = use_mcu_yaw
        self._imu_yaw_correction_gain = imu_yaw_correction_gain
        self._slip_threshold_rad_s = slip_threshold_rad_s
        self._slip_filter_alpha = slip_filter_alpha
        self._stationary_window_s = stationary_window_s
        self._rate_limit = stationary_rate_limit_rad_s
        self._yaw_span = stationary_yaw_span_rad
        self._slip_confirm_s = slip_confirm_s
        self._max_reduction = slip_max_reduction

        self.x = 0.0
        self.y = 0.0
        self.yaw = 0.0
        self._wheel_yaw = 0.0
        self.reset_tracking()

    def reset_tracking(self) -> None:
        """Forget sensor history across a stream break, keeping the pose."""
        self._imu_was_valid = False
        self._last_imu_yaw_rad = 0.0
        self._relative_imu_yaw_rad = self.yaw
        self._filtered_angular_error = 0.0
        self._angular_error_initialized = False
        self._slip_time = 0.0
        self._slip_sign = 0
        self._bias = 0.0
        self._bias_ready = False
        self._reset_still_window()

    def _reset_still_window(self):
        self._stationary = False
        self._still_time = 0.0
        self._rate_integral = 0.0
        self._still_yaw = None

    def _observe_stillness(self, moving, dt, yaw, rate):
        # Require continuous, quiet samples from both sensors. A stopped
        # encoder alone cannot distinguish standing still from being lifted.
        if moving or dt > 0.06 or abs(rate) > self._rate_limit:
            self._reset_still_window()
            return
        if self._still_yaw is None:
            self._still_yaw = yaw
        if abs(self._normalize_angle(yaw - self._still_yaw)) > self._yaw_span:
            self._reset_still_window()
            return
        self._still_time += dt
        self._rate_integral += rate * dt
        if self._still_time >= self._stationary_window_s:
            self._bias = self._rate_integral / self._still_time
            self._bias_ready = True
            self._stationary = True
            self._still_time = self._rate_integral = 0.0
            self._still_yaw = yaw

    def _distance_scale(self, enabled, distance, dt, raw_error):
        # Only reduce travel on persistent same-sign disagreement. Bound the
        # correction by the implied centre error if just one wheel slipped.
        filtered = self._filtered_angular_error
        if (not enabled or dt > 0.06 or raw_error * filtered <= 0.0
                or abs(raw_error) <= self._slip_threshold_rad_s):
            self._slip_time = 0.0
            return 1.0
        sign = 1 if raw_error > 0 else -1
        if sign != self._slip_sign:
            self._slip_time = 0.0
            self._slip_sign = sign
        self._slip_time += dt
        if self._slip_time < self._slip_confirm_s or distance == 0.0:
            return 1.0
        excess = min(abs(raw_error), abs(filtered)) - self._slip_threshold_rad_s
        correction = 0.5 * self._wheel_separation_m * excess * dt
        return 1.0 - min(self._max_reduction, correction / abs(distance))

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
        has_motion = left_delta != 0 or right_delta != 0
        if use_imu:
            self._observe_stillness(
                has_motion, dt_s, imu_yaw_rad, imu_yaw_rate_rad_s
            )
        elif self._imu_was_valid:
            self.reset_tracking()
        corrected_rate = imu_yaw_rate_rad_s - self._bias
        raw_angular_error = wheel_angular_velocity - corrected_rate

        if imu_valid:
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

        slip_detected = (
            imu_valid
            and (has_motion or abs(imu_yaw_rate_rad_s) > 0.05)
            and abs(self._filtered_angular_error)
            > self._slip_threshold_rad_s
        )
        distance_scale = self._distance_scale(
            use_imu and has_motion and slip_detected,
            distance, dt_s, raw_angular_error,
        )
        distance *= distance_scale

        previous_yaw = self.yaw
        if self._stationary:
            # Re-anchor every quiet sample so drift cannot reappear on exit.
            self._relative_imu_yaw_rad = self.yaw
            angular_velocity = 0.0
        elif use_imu:
            yaw_prediction = self.yaw + corrected_rate * dt_s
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
            angular_velocity = corrected_rate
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
            stationary=self._stationary,
            gyro_bias_rad_s=self._bias,
            bias_ready=self._bias_ready,
            distance_scale=distance_scale,
        )
