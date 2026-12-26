"""Build and run the PicoHeat host tests, with no attached board or HA server."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
TESTS = ROOT / 'tests'
OUT = ROOT / 'build' / 'host'


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--zig', default='zig', help='Path to Zig 0.14.1')
    parser.add_argument('--core', required=True, type=Path,
                        help='Arduino-Pico core directory containing tools/libbearssl')
    args = parser.parse_args()
    ssl = args.core.resolve() / 'tools' / 'libbearssl' / 'bearssl'
    if not (ssl / 'inc' / 'bearssl.h').is_file():
        parser.error('Cannot find BearSSL. Pass the directory of the installed Arduino-Pico version.')
    if not __debug__ or os.getenv('PYTHONOPTIMIZE'):
        parser.error('Tests require Python assertions')
    OUT.mkdir(parents=True, exist_ok=True)
    vendor=ROOT/'vendor'/'src'
    for name in ('mqtt_input','network','check', 'banks', 'history', 'setback', 'direct', 'remote', 'availability', 'reader'):
        extra = []
        if name == 'reader':
            extra = ['-I'+str(TESTS/'mocks')]
        if name in ('remote', 'availability', 'network'):
            extra = ['-I' + str(d) for d in (TESTS / 'mocks', ssl / 'inc', ssl / 'src')]
            extra += [ssl / 'src' / f for f in (
                'hash/sha2small.c', 'mac/hmac.c', 'codec/enc32be.c', 'codec/dec32be.c')]
        if name in ('network','mqtt_input','history','direct','availability'):
            extra += ['-I'+str(vendor),*sorted(vendor.glob('*.c'))]
        print('Compiling', name, flush=True)
        run(args.zig, 'c++', '-O0', TESTS / (name + '.cpp'), *extra,
            '-o', OUT / (name + '114ha.exe'))
    run(OUT/'mqtt_input114ha.exe')
    run(OUT/'network114ha.exe')
    run(sys.executable, '-B', TESTS / 'verify.py', OUT)
    run(sys.executable, '-B', TESTS / 'loopback.py', OUT / 'history114ha.exe', OUT / 'direct114ha.exe', OUT / 'mqtt_input114ha.exe')


if __name__ == '__main__':
    main()
