#!/usr/bin/env python3

import sys
import signal

import rclpy
from rclpy.node import Node


HOBOT_GPIO_PATH = '/usr/lib/hobot-gpio/lib/python'
if HOBOT_GPIO_PATH not in sys.path:
    sys.path.insert(0, HOBOT_GPIO_PATH)

import Hobot.GPIO as GPIO  # noqa: E402


class YdLidarMotorPwm(Node):
    """Keep the YDLIDAR motor enabled through an RDK PWM pin."""

    def __init__(self):
        super().__init__('ydlidar_motor_pwm')
        self.declare_parameter('pwm_pin', 32)
        self.declare_parameter('pwm_frequency', 10000)
        self.declare_parameter('duty_cycle', 60.0)

        self.pwm_pin = int(self.get_parameter('pwm_pin').value)
        self.pwm_frequency = int(
            self.get_parameter('pwm_frequency').value
        )
        self.duty_cycle = float(
            self.get_parameter('duty_cycle').value
        )

        if self.pwm_pin not in (32, 33):
            raise ValueError('RDK X5 hardware PWM is available on pins 32/33')
        if not 0.0 < self.duty_cycle <= 100.0:
            raise ValueError('duty_cycle must be in the range (0, 100]')

        GPIO.setwarnings(False)
        GPIO.setmode(GPIO.BOARD)
        GPIO.setup(self.pwm_pin, GPIO.OUT)
        GPIO.output(self.pwm_pin, GPIO.LOW)
        self.pwm = GPIO.PWM(self.pwm_pin, self.pwm_frequency)
        self.pwm.start(self.duty_cycle)
        self.get_logger().info(
            'YDLIDAR motor PWM started: pin=%d frequency=%dHz duty=%.1f%%'
            % (self.pwm_pin, self.pwm_frequency, self.duty_cycle)
        )

    def shutdown(self):
        self.pwm.stop()
        # M-C floats high and starts the motor by default on this X2 variant.
        # Keep it actively driven low instead of releasing it as an input.
        GPIO.output(self.pwm_pin, GPIO.LOW)
        self.get_logger().info('YDLIDAR motor PWM stopped')


def raise_keyboard_interrupt(signum, frame):
    raise KeyboardInterrupt()


def main(args=None):
    # ros2 launch terminates child processes with SIGTERM in some shutdown paths.
    signal.signal(signal.SIGTERM, raise_keyboard_interrupt)
    rclpy.init(args=args)
    node = None
    try:
        node = YdLidarMotorPwm()
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        if node is not None:
            node.shutdown()
            node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()


if __name__ == '__main__':
    main()
