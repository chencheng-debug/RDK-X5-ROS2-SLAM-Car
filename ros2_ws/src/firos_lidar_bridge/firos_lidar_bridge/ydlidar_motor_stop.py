#!/usr/bin/env python3

import sys

from firos_lidar_bridge.ydlidar_motor_pwm import (
    stop_motor_pwm,
)


def main():
    try:
        changed = stop_motor_pwm()
    except (OSError, RuntimeError) as error:
        print('Failed to stop YDLIDAR motor: %s' % error)
        return 1
    if changed:
        print('YDLIDAR motor stopped; PWM output is disabled')
    else:
        print('YDLIDAR motor stopped; PWM channel is not exported')
    return 0


if __name__ == '__main__':
    sys.exit(main())
