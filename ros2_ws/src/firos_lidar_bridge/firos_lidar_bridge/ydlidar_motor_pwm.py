#!/usr/bin/env python3

import atexit
import os
import signal
import subprocess
import time

import rclpy
from rclpy.node import Node


PWM_CHIP_ROOT = (
    '/sys/devices/platform/soc/34000000.a55_apb0/'
    '34170000.pwm/pwm/pwmchip0'
)
PWM_CHANNEL_BY_PIN = {
    32: 0,
    33: 1,
}
DRIVER_ROOT = '/sys/bus/platform/drivers/drobot-pwm'
DRIVER_DEVICE = '34170000.pwm'


def _driver_bound():
    return os.path.exists(
        os.path.join(DRIVER_ROOT, DRIVER_DEVICE)
    )


def _write_privileged(path, value):
    result = subprocess.run(
        ['sudo', '-n', 'tee', path],
        input=str(value) + '\n',
        text=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        check=False,
    )
    if result.returncode != 0:
        raise RuntimeError(
            'Failed to write %s: %s'
            % (path, result.stderr.strip())
        )


def _write_value(path, value):
    try:
        with open(path, 'w', encoding='ascii') as stream:
            stream.write(str(value))
    except OSError:
        _write_privileged(path, value)


def _read_value(path):
    try:
        with open(path, 'r', encoding='ascii') as stream:
            return stream.read().strip()
    except OSError:
        return None


def _disable_pwm(path):
    if _read_value(path) != '0':
        _write_value(path, 0)


def _stop_output(channel_path):
    duty_path = os.path.join(channel_path, 'duty_cycle')
    enable_path = os.path.join(channel_path, 'enable')
    period_path = os.path.join(channel_path, 'period')

    # Some RDK kernels reject duty writes until a nonzero period exists.
    if _read_value(period_path) not in (None, '0'):
        _write_value(duty_path, 0)
    _disable_pwm(enable_path)


def bind_pwm_driver():
    if _driver_bound():
        return
    _write_privileged(
        os.path.join(DRIVER_ROOT, 'bind'),
        DRIVER_DEVICE,
    )
    for _ in range(100):
        if _driver_bound() and os.path.isdir(PWM_CHIP_ROOT):
            return
        time.sleep(0.02)
    raise RuntimeError('drobot-pwm driver did not bind')


def stop_motor_pwm():
    channel = PWM_CHANNEL_BY_PIN[32]
    channel_path = os.path.join(
        PWM_CHIP_ROOT, 'pwm%d' % channel
    )

    if not os.path.isdir(channel_path):
        return False

    _stop_output(channel_path)
    return True


class YdLidarMotorPwm(Node):
    """Drive the YDLIDAR motor and return its PWM duty cycle to zero."""

    def __init__(self):
        super().__init__('ydlidar_motor_pwm')
        self.declare_parameter('pwm_pin', 32)
        self.declare_parameter('pwm_frequency', 10000)
        self.declare_parameter('duty_cycle', 38.0)

        self.pwm_pin = int(self.get_parameter('pwm_pin').value)
        self.pwm_frequency = int(
            self.get_parameter('pwm_frequency').value
        )
        self.duty_cycle = float(
            self.get_parameter('duty_cycle').value
        )

        if self.pwm_pin not in PWM_CHANNEL_BY_PIN:
            raise ValueError(
                'RDK X5 hardware PWM is available on pins 32/33'
            )
        if self.pwm_frequency <= 0:
            raise ValueError('pwm_frequency must be positive')
        if not 0.0 < self.duty_cycle <= 100.0:
            raise ValueError(
                'duty_cycle must be in the range (0, 100]'
            )
        self.channel = PWM_CHANNEL_BY_PIN[self.pwm_pin]
        self.chip_root = PWM_CHIP_ROOT
        self.pwm_dir = os.path.join(
            self.chip_root, 'pwm%d' % self.channel
        )
        self.shutdown_complete = False

        bind_pwm_driver()
        self._ensure_exported()
        self._set_output(self.duty_cycle)
        atexit.register(self.shutdown)
        self.get_logger().info(
            'YDLIDAR motor PWM started: pin=%d channel=%d '
            'frequency=%dHz duty=%.1f%%'
            % (
                self.pwm_pin,
                self.channel,
                self.pwm_frequency,
                self.duty_cycle,
            )
        )

    def _write_sysfs(self, name, value):
        path = os.path.join(self.chip_root, name)
        _write_value(path, value)

    def _write_pwm(self, name, value):
        path = os.path.join(self.pwm_dir, name)
        _write_value(path, value)

    def _ensure_exported(self):
        if os.path.isdir(self.pwm_dir):
            return
        self._write_sysfs('export', self.channel)
        for _ in range(50):
            if os.path.isdir(self.pwm_dir):
                return
            time.sleep(0.02)
        raise RuntimeError('PWM channel did not become available')

    def _set_output(self, duty_cycle):
        period_ns = int(1000000000 / self.pwm_frequency)
        duty_ns = int(period_ns * duty_cycle / 100.0)

        _stop_output(self.pwm_dir)
        self._write_pwm('period', period_ns)
        self._write_pwm('duty_cycle', 0)
        self._write_pwm('duty_cycle', duty_ns)
        self._write_pwm('enable', 1)

    def shutdown(self):
        if self.shutdown_complete:
            return
        self.shutdown_complete = True
        try:
            changed = stop_motor_pwm()
            message = (
                'YDLIDAR motor stopped: PWM output disabled'
                if changed
                else 'YDLIDAR motor stopped: PWM channel is not exported'
            )
            if rclpy.ok():
                self.get_logger().info(message)
            else:
                print(message)
        except (OSError, RuntimeError) as error:
            message = 'Failed to stop YDLIDAR motor PWM: %s' % error
            if rclpy.ok():
                self.get_logger().error(message)
            else:
                print(message)


def raise_keyboard_interrupt(signum, frame):
    raise KeyboardInterrupt()


def main(args=None):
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
