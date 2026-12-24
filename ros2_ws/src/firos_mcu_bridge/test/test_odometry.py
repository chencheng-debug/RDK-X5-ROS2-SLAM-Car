import math
import unittest

from firos_mcu_bridge.odometry import DifferentialOdometry


class OdometryTest(unittest.TestCase):

    def setUp(self):
        self.odometry = DifferentialOdometry(
            counts_per_wheel_rev=1000.0,
            wheel_radius_m=0.05,
            wheel_separation_m=0.20,
            use_mcu_yaw=False,
        )

    def test_forward_motion_uses_signed_ticks(self):
        sample = self.odometry.update(
            left_delta=100,
            right_delta=100,
            dt_s=0.02,
            imu_yaw_rad=0.0,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=False,
        )
        expected_distance = 100 * 2.0 * math.pi * 0.05 / 1000.0
        self.assertAlmostEqual(sample.x, expected_distance)
        self.assertAlmostEqual(sample.y, 0.0)
        self.assertAlmostEqual(
            sample.linear_velocity,
            expected_distance / 0.02,
        )

    def test_right_wheel_faster_turns_left(self):
        sample = self.odometry.update(
            left_delta=100,
            right_delta=200,
            dt_s=0.02,
            imu_yaw_rad=0.0,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=False,
        )
        self.assertGreater(sample.yaw, 0.0)

    def test_measured_wheel_geometry_distance(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=False,
        )
        sample = odometry.update(
            left_delta=1040,
            right_delta=1040,
            dt_s=1.0,
            imu_yaw_rad=0.0,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=False,
        )
        self.assertAlmostEqual(sample.x, 2.0 * math.pi * 0.024)

    def test_imu_reacquisition_does_not_jump_heading(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=True,
        )
        sample = odometry.update(
            left_delta=0,
            right_delta=0,
            dt_s=0.02,
            imu_yaw_rad=math.radians(90.0),
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        self.assertAlmostEqual(sample.yaw, 0.0)

    def test_imu_yaw_corrects_heading_without_snapping(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=True,
            imu_yaw_correction_gain=0.20,
        )
        odometry.update(
            left_delta=0,
            right_delta=0,
            dt_s=0.02,
            imu_yaw_rad=0.0,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        sample = odometry.update(
            left_delta=1,
            right_delta=1,
            dt_s=0.02,
            imu_yaw_rad=0.10,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        self.assertGreater(sample.yaw, 0.0)
        self.assertLess(sample.yaw, 0.10)
        self.assertTrue(sample.used_imu)

    def test_imu_yaw_wrap_is_continuous(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=True,
            imu_yaw_correction_gain=1.0,
        )
        odometry.update(
            left_delta=0,
            right_delta=0,
            dt_s=0.02,
            imu_yaw_rad=math.radians(179.0),
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        sample = odometry.update(
            left_delta=0,
            right_delta=0,
            dt_s=0.02,
            imu_yaw_rad=math.radians(-179.0),
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        self.assertAlmostEqual(sample.yaw, math.radians(2.0), places=6)

    def test_gyro_heading_prediction(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=True,
        )
        sample = odometry.update(
            left_delta=0,
            right_delta=0,
            dt_s=0.10,
            imu_yaw_rad=0.10,
            imu_yaw_rate_rad_s=1.0,
            imu_valid=True,
        )
        self.assertAlmostEqual(sample.yaw, 0.10)

    def test_large_wheel_imu_difference_flags_slip(self):
        odometry = DifferentialOdometry(
            counts_per_wheel_rev=1040.0,
            wheel_radius_m=0.024,
            wheel_separation_m=0.128,
            use_mcu_yaw=True,
            slip_threshold_rad_s=0.50,
        )
        sample = odometry.update(
            left_delta=0,
            right_delta=100,
            dt_s=0.02,
            imu_yaw_rad=0.0,
            imu_yaw_rate_rad_s=0.0,
            imu_valid=True,
        )
        self.assertTrue(sample.slip_detected)


class FusionTest(unittest.TestCase):

    def setUp(self):
        self.odom = DifferentialOdometry(1040, 0.024, 0.128, True)
        self.tick = math.tau * 0.024 / 1040

    def step(self, l, r, yaw=0.0, rate=0.0, valid=True, dt=0.02):
        return self.odom.update(l, r, dt, yaw, rate, valid)

    def test_forward_reverse_roundtrip(self):
        for _ in range(100):
            s = self.step(12, 12)
        self.assertAlmostEqual(s.x, 1200 * self.tick)
        for _ in range(100):
            s = self.step(-12, -12)
        self.assertLess(s.linear_velocity, 0)
        self.assertAlmostEqual(s.x, 0.0)

    def test_stationary_hold_bias_and_departure(self):
        for i in range(100):
            s = self.step(0, 0, 0.00002 * i, 0.007)
        self.assertTrue(s.stationary and s.bias_ready)
        self.assertAlmostEqual(s.gyro_bias_rad_s, 0.007)
        anchor = s.yaw
        for i in range(100, 500):
            s = self.step(0, 0, 0.00002 * i, 0.007)
        self.assertEqual(s.yaw, anchor)
        self.assertEqual(s.angular_velocity, 0)
        s = self.step(-10, -10, 0.00002 * 499, 0.007)
        self.assertFalse(s.stationary)
        self.assertAlmostEqual(s.angular_velocity, 0)
        self.assertAlmostEqual(s.yaw, anchor)
        self.assertLess(s.linear_velocity, 0)

    def test_turning_with_no_ticks_and_yaw_drift_guard(self):
        for i in range(250):
            s = self.step(0, 0, i * 0.0003, 0.015)
        self.assertFalse(s.bias_ready)
        self.assertGreater(s.yaw, 0.07)
        for _ in range(110):
            s = self.step(0, 0, 0.075, 0.1)
        self.assertFalse(s.bias_ready)

    def test_motion_and_gaps_interrupt_calibration(self):
        for _ in range(80):
            self.step(0, 0)
        self.step(1, 1)
        for _ in range(80):
            self.step(0, 0)
        self.step(0, 0, dt=0.2)
        for _ in range(80):
            s = self.step(0, 0)
        self.assertFalse(s.bias_ready)

    def test_spin_and_real_arc_preserved(self):
        for l, r in [(-20, 20), (0, 20), (-18, 20), (-18, -30)]:
            rate = (r - l) * self.tick / 0.128 / 0.02
            for i in range(50):
                s = self.step(l, r, self.odom.yaw + rate * 0.02, rate)
                self.assertEqual(s.distance_scale, 1)
                self.assertAlmostEqual(s.linear_velocity,
                                       (l + r) * self.tick / 0.04)
                if l == -r:
                    self.assertAlmostEqual(math.hypot(s.x, s.y), 0)

    def test_transient_and_persistent_slip(self):
        for _ in range(4):
            s = self.step(0, 40)
            self.assertEqual(s.distance_scale, 1)
        self.assertEqual(self.step(10, 10).distance_scale, 1)
        for _ in range(15):
            s = self.step(0, -40)
        self.assertTrue(s.slip_detected)
        self.assertAlmostEqual(s.distance_scale, 0.25)
        self.assertLess(s.linear_velocity, 0)
        self.assertEqual(self.step(-10, -10).distance_scale, 1)

    def test_direction_change_needs_new_confirmation(self):
        for _ in range(10):
            s = self.step(0, 20)
        self.assertLess(s.distance_scale, 1.0)
        s = self.step(0, -160)
        self.assertEqual(s.distance_scale, 1.0)

    def test_no_reduction_if_disabled(self):
        self.odom = DifferentialOdometry(1040, 0.024, 0.128, True,
                                         slip_max_reduction=0.0)
        for _ in range(20):
            s = self.step(0, 30)
        self.assertTrue(s.slip_detected)
        self.assertEqual(s.distance_scale, 1)

    def test_imu_loss_fallback_reanchor_and_reset(self):
        for _ in range(120):
            s = self.step(0, 0, 1.0, 0.005)
        self.assertTrue(s.bias_ready)
        s = self.step(-20, 20, valid=False)
        self.assertFalse(s.used_imu or s.bias_ready or s.stationary)
        self.assertGreater(s.yaw, 0)
        s2 = self.step(10, 10, -2.8)
        self.assertAlmostEqual(s2.yaw, s.yaw)
        self.odom.reset_tracking()
        s3 = self.step(0, 0, 2.8)
        self.assertEqual((s2.x, s2.y, s2.yaw), (s3.x, s3.y, s3.yaw))

    def test_reject_bad_limits(self):
        for values in (dict(slip_confirm_s=0), dict(slip_max_reduction=1.01),
                       dict(stationary_window_s=-1), dict(stationary_yaw_span_rad=0)):
            with self.assertRaises(ValueError):
                DifferentialOdometry(1040, 0.024, 0.128, True, **values)


if __name__ == '__main__':
    unittest.main()
