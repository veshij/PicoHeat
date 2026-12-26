"""Initial USB setup for an unconfigured PicoHeat 1.14.7 bench board."""
import argparse
from getpass import getpass, GetPassWarning
import ipaddress
import re
import secrets
import struct
import time
import warnings


def wifi_record(ssid, password):
    name, key = ssid.encode(), password.encode()
    if not name or len(name) > 32 or len(key) > 64 or b'\0' in name + key:
        raise ValueError('Invalid Wi-Fi field length or embedded NUL')
    # Direct profile lives separately. Leave legacy broker fields blank.
    raw = struct.pack('<I33s65s64s65s97sHBB', 0x484d4302, name, key,
                      b'', b'', b'', 1883, 0, 0)
    crc = 65535
    for byte in raw:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xa001 if crc & 1 else 0)
    return (raw + struct.pack('<Hxx', crc)).hex()


def profile(host, user, password):
    address = ipaddress.IPv4Address(host)
    if not re.fullmatch('[!-~]{1,64}', user) or not re.fullmatch('[!-~]{1,96}', password):
        raise ValueError('Use printable ASCII without spaces for MQTT credentials')
    return f'HA DIRECT {address} {user} {password}'


def ask(board, command):
    board.write(command.encode('ascii') + b'\n')
    return board.readline().decode('ascii', errors='replace').strip()


def check(board, chip, stage):
    time.sleep(0.4)
    board.reset_input_buffer()
    ident = ask(board, 'PICOHEAT?').split()
    if len(ident)==4 and ident[:2]==['PICOHEAT/2',chip] and ident[3]=='RECOVERY':
        raise ValueError('Profile write failed. Reboot with the bench interface disconnected, then check INFO.')
    if ident == ['PICOHEAT/2', chip, '0', 'CFG']:
        raise ValueError('A broker profile is stored. Check INFO before repairing Wi-Fi.')
    if ident != ['PICOHEAT/2', chip, '0', 'USB']:
        raise ValueError('Wrong device, configured profile or autostart enabled')
    info = ask(board, 'INFO')
    if not (info.startswith('PicoHeat 1.14.7 ') and ' broker=unset ' in info
            and ' broker_saved=0 ' in info and ' build=coremqtt-dev ' in info
            and info.endswith(' read_only=0 auto=0 boot_auto=0')):
        raise ValueError('Expected a paused PicoHeat 1.14.7 coremqtt-dev without a direct profile')
    if stage == 'mqtt' and ' wifi_saved=1 ' not in info:
        raise ValueError('Save Wi-Fi first. Pairing and broker settings were left unchanged.')


def pairing_key(key):
    if not key:
        return secrets.token_hex(32)
    if not re.fullmatch('[0-9a-fA-F]{64}',key):
        raise ValueError('Invalid key length or format')
    return key.lower()

def main():
    import serial
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', choices=['wifi', 'mqtt'])
    parser.add_argument('--port', required=True)
    parser.add_argument('--chip', required=True, help='ID returned by PICOHEAT?')
    args = parser.parse_args()
    warnings.simplefilter('error', GetPassWarning)
    if args.stage == 'wifi':
        commands = [('SAVE ' + wifi_record(input('SSID: '), getpass('Wi-Fi password: ')), 'SAVED')]
    else:
        direct = profile(input('MQTT IPv4: '), input('MQTT user: '), getpass('MQTT password: '))
        key = getpass('New pairing key (64 hex digits, blank for random HA-only setup): ')
        key = pairing_key(key)
        commands = [('PAIR TEST ' + key, 'PAIRED'), (direct, 'HA SAVED')]
    with serial.Serial(args.port, 115200, timeout=5, write_timeout=3) as board:
        check(board, args.chip, args.stage)
        prompt = 'Wi-Fi data' if args.stage == 'wifi' else 'pairing key and broker data'
        if input(f'Replace {prompt} on {args.chip}? Type YES: ') != 'YES':
            return
        for command, expected in commands:
            if ask(board, command) != expected:
                raise SystemExit('Save not confirmed. Reboot with the bench interface disconnected, then check INFO.')
            print(expected)


if __name__ == '__main__':
    main()
