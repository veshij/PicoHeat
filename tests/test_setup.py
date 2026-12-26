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
                          'PicoHeat 1.14.7 up=2500 broker=unset wifi_saved=0 broker_saved=0 status=USB build=coremqtt-dev read_only=0 auto=0 boot_auto=0']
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

    def test_pairing_key(self):
        self.assertEqual(setup_usb.pairing_key("01aBcDEF"*8),"01abcdef"*8)
        self.assertRegex(setup_usb.pairing_key(""),r"^[0-9a-f]{64}$")
        for key in ("a"*63,"z"*64,"A"*65):
            with self.assertRaises(ValueError):setup_usb.pairing_key(key)

    def test_identity(self):
        board = MockPico('fixture')
        setup_usb.check(board, 'fixture', 'wifi')
        self.assertEqual(board.commands, [b'PICOHEAT?\n', b'INFO\n'])
        with self.assertRaises(ValueError):
            setup_usb.check(MockPico('other'), 'fixture', 'wifi')


    def test_old_build(self):
        board=MockPico('fixture')
        board.responses[1]=board.responses[1].replace('coremqtt-dev','local10')
        with self.assertRaisesRegex(ValueError,'coremqtt-dev'):
            setup_usb.check(board,'fixture','wifi')

    def test_partial_write(self):
        for stage in ('wifi','mqtt'):
            board=MockPico('fixture')
            board.responses[0]='PICOHEAT/2 fixture 0 RECOVERY'
            with self.assertRaisesRegex(ValueError,'Reboot'):
                setup_usb.check(board,'fixture',stage)
            self.assertEqual(board.commands,[b'PICOHEAT?\n'])

    def test_recovery(self):
        for stage in ('wifi','mqtt'):
            board=MockPico('fixture')
            board.responses[0]='PICOHEAT/2 fixture 0 CFG'
            with self.assertRaisesRegex(ValueError,'broker profile'):
                setup_usb.check(board,'fixture',stage)
            self.assertEqual(board.commands,[b'PICOHEAT?\n'])
            board=MockPico('fixture')
            board.responses[1]=board.responses[1].replace('broker_saved=0','broker_saved=1')
            with self.assertRaises(ValueError):
                setup_usb.check(board,'fixture',stage)
        with self.assertRaisesRegex(ValueError,'Save Wi-Fi first'):
            setup_usb.check(MockPico('fixture'),'fixture','mqtt')
        board=MockPico('fixture')
        board.responses[1]=board.responses[1].replace('wifi_saved=0','wifi_saved=1')
        setup_usb.check(board,'fixture','mqtt')


if __name__ == '__main__':
    unittest.main()
