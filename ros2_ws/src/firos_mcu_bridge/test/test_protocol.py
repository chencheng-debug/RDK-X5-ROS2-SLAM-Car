import unittest

from firos_mcu_bridge.protocol import (
    FrameError,
    McuMapSaveCommand,
    McuTelemetry,
    build_ack_frame,
    parse_mcu_line,
)


def sum_checksum(payload):
    value = 0
    for char in payload:
        value = (value + ord(char)) & 0xFF
    return value


def build_frame(
    seq=1,
    left_ticks=1000,
    right_ticks=1000,
    yaw_mdeg=0,
    gyro_z_mdps=0,
    tick_ms=1000,
    flags='03',
    mode=0,
):
    payload = (
        f'O,{seq},{left_ticks},{right_ticks},{yaw_mdeg},'
        f'{gyro_z_mdps},{tick_ms},{flags},{mode}'
    )
    checksum = sum_checksum(payload)
    return f'{payload}*{checksum:02X}\r\n'.encode('ascii')


class ProtocolTest(unittest.TestCase):

    def test_valid_frame(self):
        telemetry = parse_mcu_line(build_frame())
        self.assertEqual(telemetry.seq, 1)
        self.assertEqual(telemetry.left_ticks, 1000)
        self.assertEqual(telemetry.right_ticks, 1000)
        self.assertTrue(telemetry.encoders_valid)
        self.assertTrue(telemetry.imu_valid)
        self.assertEqual(telemetry.mode, 0)

    def test_bad_checksum_is_rejected(self):
        frame = bytearray(build_frame())
        frame[-4:-2] = b'00'
        with self.assertRaises(FrameError):
            parse_mcu_line(bytes(frame))

    def test_bad_field_count_is_rejected(self):
        payload = 'O,1,2,3,4,5,6,3'
        frame = f'{payload}*{sum_checksum(payload):02X}\r\n'
        with self.assertRaises(FrameError):
            parse_mcu_line(frame)

    def test_real_mcu_sample(self):
        telemetry = parse_mcu_line(
            b'O,121,-1600,1750,-123400,44980,987674,3,1*11\r\n'
        )
        self.assertEqual(telemetry.seq, 121)
        self.assertEqual(telemetry.left_ticks, -1600)
        self.assertEqual(telemetry.right_ticks, 1750)
        self.assertEqual(telemetry.mcu_tick_ms, 987674)
        self.assertTrue(telemetry.encoders_valid)
        self.assertTrue(telemetry.imu_valid)
        self.assertEqual(telemetry.mode, 1)

    def test_map_save_command(self):
        command = parse_mcu_line(b'M,7,3*0F\r\n')
        self.assertIsInstance(command, McuMapSaveCommand)
        self.assertEqual(command.seq, 7)
        self.assertEqual(command.action, 3)

    def test_map_save_command_zero_sequence(self):
        command = parse_mcu_line(b'M,0,3*08\r\n')
        self.assertIsInstance(command, McuMapSaveCommand)
        self.assertEqual(command.seq, 0)

    def test_map_save_command_rejects_bad_checksum(self):
        with self.assertRaises(FrameError):
            parse_mcu_line(b'M,7,3*00\r\n')

    def test_map_save_command_rejects_unknown_action(self):
        payload = 'M,7,4'
        frame = f'{payload}*{sum_checksum(payload):02X}\r\n'
        with self.assertRaises(FrameError):
            parse_mcu_line(frame)

    def test_map_save_command_rejects_bad_field_count(self):
        payload = 'M,7'
        frame = f'{payload}*{sum_checksum(payload):02X}\r\n'
        with self.assertRaises(FrameError):
            parse_mcu_line(frame)

    def test_frame_parser_rejects_unknown_type(self):
        payload = 'X,7,3'
        frame = f'{payload}*{sum_checksum(payload):02X}\r\n'
        with self.assertRaises(FrameError):
            parse_mcu_line(frame)

    def test_all_modes_are_accepted(self):
        for mode in (0, 1, 2):
            with self.subTest(mode=mode):
                telemetry = parse_mcu_line(build_frame(mode=mode))
                self.assertEqual(telemetry.mode, mode)

    def test_invalid_mode_is_rejected(self):
        for mode in (-1, 3, 'x'):
            with self.subTest(mode=mode):
                with self.assertRaises(FrameError):
                    parse_mcu_line(build_frame(mode=mode))

    def test_yaw_wrap_range_is_enforced(self):
        with self.assertRaises(FrameError):
            parse_mcu_line(build_frame(yaw_mdeg=180000))

    def test_flags_accept_0x_prefix(self):
        telemetry = parse_mcu_line(build_frame(flags='0x03'))
        self.assertEqual(telemetry.flags, 3)

    def test_oversized_frame_is_rejected(self):
        with self.assertRaises(FrameError):
            parse_mcu_line(b'O,' + b'1' * 128 + b'*00\r\n')

    def test_mapping_ack_frames(self):
        expected = {
            0: b'A,0*9D\r\n',
            1: b'A,1*9E\r\n',
            2: b'A,2*9F\r\n',
            3: b'A,3*A0\r\n',
        }
        for mode, frame in expected.items():
            with self.subTest(mode=mode):
                self.assertEqual(build_ack_frame(mode), frame)

    def test_invalid_mapping_ack_mode_is_rejected(self):
        for mode in (-1, 4):
            with self.subTest(mode=mode):
                with self.assertRaises(ValueError):
                    build_ack_frame(mode)


if __name__ == '__main__':
    unittest.main()
