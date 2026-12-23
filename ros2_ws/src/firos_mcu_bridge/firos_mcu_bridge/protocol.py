"""Parser for the MCU ASCII telemetry frame."""

from dataclasses import dataclass
from typing import Union


INT32_MIN = -(2**31)
INT32_MAX = 2**31 - 1
UINT32_MAX = 2**32 - 1
MAX_FRAME_BYTES = 128
MAP_SAVE_ACTION = 3


class FrameError(ValueError):
    """Raised when a telemetry line is malformed."""


@dataclass(frozen=True)
class McuTelemetry:
    """One validated MCU telemetry sample."""

    seq: int
    left_ticks: int
    right_ticks: int
    yaw_mdeg: int
    gyro_z_mdps: int
    mcu_tick_ms: int
    flags: int
    mode: int

    @property
    def encoders_valid(self) -> bool:
        return bool(self.flags & 0x0001)

    @property
    def imu_valid(self) -> bool:
        return bool(self.flags & 0x0002)

    @property
    def emergency_stop(self) -> bool:
        return bool(self.flags & 0x0004)

    @property
    def remote_takeover(self) -> bool:
        return bool(self.flags & 0x0008)


@dataclass(frozen=True)
class McuMapSaveCommand:
    """One validated request to save the current map."""

    seq: int
    action: int


def sum_checksum(payload: str) -> int:
    """Return the 8-bit additive checksum over the complete payload."""
    checksum = 0
    for char in payload:
        checksum = (checksum + ord(char)) & 0xFF
    return checksum


def build_ack_frame(actual_mode: int) -> bytes:
    """Build one RDK-to-MCU mapping state acknowledgement."""
    if actual_mode not in (0, 1, 2, 3):
        raise ValueError('actual_mode must be 0, 1, 2, or 3')
    payload = f'A,{actual_mode}'
    return f'{payload}*{sum_checksum(payload):02X}\r\n'.encode('ascii')


def _parse_uint32(text: str, name: str) -> int:
    try:
        value = int(text, 10)
    except ValueError as exc:
        raise FrameError(f'{name} is not a base-10 integer') from exc
    if value < 0 or value > UINT32_MAX:
        raise FrameError(f'{name} is outside uint32 range')
    return value


def _parse_int32(text: str, name: str) -> int:
    try:
        value = int(text, 10)
    except ValueError as exc:
        raise FrameError(f'{name} is not a base-10 integer') from exc
    if value < INT32_MIN or value > INT32_MAX:
        raise FrameError(f'{name} is outside int32 range')
    return value


def parse_mcu_line(
    raw_line: Union[str, bytes],
) -> Union[McuTelemetry, McuMapSaveCommand]:
    """Parse one MCU telemetry or command line."""
    if len(raw_line) > MAX_FRAME_BYTES:
        raise FrameError(f'frame exceeds {MAX_FRAME_BYTES} bytes')
    if isinstance(raw_line, bytes):
        try:
            line = raw_line.decode('ascii')
        except UnicodeDecodeError as exc:
            raise FrameError('frame contains non-ASCII bytes') from exc
    else:
        line = raw_line

    line = line.rstrip('\r\n')
    if not line:
        raise FrameError('empty frame')
    if '\r' in line or '\n' in line:
        raise FrameError('frame contains an embedded newline')
    if not line.startswith(('O,', 'M,')):
        raise FrameError('frame does not start with O, or M,')
    if not line.isascii():
        raise FrameError('frame contains non-ASCII characters')
    if any(ord(char) < 0x20 or ord(char) > 0x7E for char in line):
        raise FrameError('frame contains non-printable characters')

    payload, separator, checksum_text = line.rpartition('*')
    if not separator:
        raise FrameError('frame has no checksum separator')
    if '*' in payload:
        raise FrameError('frame contains more than one checksum separator')
    if len(checksum_text) != 2:
        raise FrameError('checksum must contain exactly two hex digits')

    try:
        received_checksum = int(checksum_text, 16)
    except ValueError as exc:
        raise FrameError('checksum is not hexadecimal') from exc

    calculated_checksum = sum_checksum(payload)
    if received_checksum != calculated_checksum:
        raise FrameError(
            f'checksum mismatch: received {received_checksum:02X}, '
            f'calculated {calculated_checksum:02X}'
        )

    fields = payload.split(',')
    message_type = fields[0]
    if message_type == 'M':
        if len(fields) != 3:
            raise FrameError(f'expected 3 fields, received {len(fields)}')
        seq = _parse_uint32(fields[1], 'seq')
        action = _parse_uint32(fields[2], 'action')
        if action != MAP_SAVE_ACTION:
            raise FrameError(
                f'action must be {MAP_SAVE_ACTION} for a map save command'
            )
        return McuMapSaveCommand(seq=seq, action=action)

    if len(fields) != 9:
        raise FrameError(f'expected 9 fields, received {len(fields)}')
    if message_type != 'O':
        raise FrameError('invalid message type')

    seq = _parse_uint32(fields[1], 'seq')
    left_ticks = _parse_int32(fields[2], 'cl')
    right_ticks = _parse_int32(fields[3], 'cr')
    yaw_mdeg = _parse_int32(fields[4], 'yaw')
    gyro_z_mdps = _parse_int32(fields[5], 'gz')
    mcu_tick_ms = _parse_uint32(fields[6], 't')

    try:
        flags = int(fields[7], 16)
    except ValueError as exc:
        raise FrameError('flags is not hexadecimal') from exc
    if flags < 0 or flags > 0xFFFF:
        raise FrameError('flags is outside uint16 range')
    if yaw_mdeg < -180000 or yaw_mdeg >= 180000:
        raise FrameError('yaw must be in [-180000, 180000)')
    mode = _parse_int32(fields[8], 'mode')
    if mode not in (0, 1, 2):
        raise FrameError('mode must be 0, 1, or 2')

    return McuTelemetry(
        seq=seq,
        left_ticks=left_ticks,
        right_ticks=right_ticks,
        yaw_mdeg=yaw_mdeg,
        gyro_z_mdps=gyro_z_mdps,
        mcu_tick_ms=mcu_tick_ms,
        flags=flags,
        mode=mode,
    )
