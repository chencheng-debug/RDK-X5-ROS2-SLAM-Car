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


if __name__ == '__main__':
    unittest.main()
