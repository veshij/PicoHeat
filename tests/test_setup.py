"""Offline USB setup checks. No serial port is opened."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import setup_usb


class MockPico:
    def __init__(self, chip):
        self.responses = [f'PICOHEAT/2 {chip} 0 USB',
                          'PicoHeat 1.13 up=2500 broker=unset status=USB build=local10 auto=0 boot_auto=0']
        self.commands = []

    def reset_input_buffer(self):
        pass

    def write(self, payload):
        self.commands.append(payload)

    def readline(self):
        return self.responses.pop(0).encode()


class SetupTest(unittest.TestCase):
    def test_profile(self):
        self.assertEqual(setup_usb.profile('192.0.2.10', 'fixture', 'example'),
                         'HA DIRECT 192.0.2.10 fixture example')
        for user in ('', 'abc def', 'a' * 65, 'line\nbreak'):
            with self.assertRaises(ValueError):
                setup_usb.profile('192.0.2.10', user, 'example')

    def test_wifi(self):
        raw = bytes.fromhex(setup_usb.wifi_record('Test lan', 'abc'))
        self.assertEqual(len(raw), 336)
        self.assertEqual(struct.unpack_from('<HBB', raw, 328), (1883, 0, 0))
        self.assertEqual(raw[102:328], bytes(226))
        crc = 65535
        for byte in raw[:334]:
            crc ^= byte
            for _ in range(8):
                crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
        self.assertEqual(crc, 0)
        with self.assertRaises(ValueError):
            setup_usb.wifi_record('\u00e9' * 17, 'abc')

    def test_identity(self):
        board = MockPico('fixture')
        setup_usb.check(board, 'fixture')
        self.assertEqual(board.commands, [b'PICOHEAT?\n', b'INFO\n'])
        with self.assertRaises(ValueError):
            setup_usb.check(MockPico('other'), 'fixture')


if __name__ == '__main__':
    unittest.main()
