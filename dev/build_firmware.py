"""Compile and package one ordinary-edition board. Never flash or publish."""
import argparse
import hashlib
from pathlib import Path
import subprocess

DEV = Path(__file__).resolve().parent
ARDUINO = Path(r'D:\gongju\arduino_IDE\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe')
PACKAGES = Path(r'C:\Users\22912\AppData\Local\Arduino15\packages\esp32')
LIBRARIES = Path(r'C:\Users\22912\OneDrive\文档\Arduino\libraries')
FQBN = 'esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=default,UploadMode=default,FlashSize=16M,EraseFlash=none'


def compile_board(name, build):
    args = [ARDUINO, 'compile', '--fqbn', FQBN, '--build-path', build,
            '--build-property', 'compiler.optimization_flags=-Os', '--libraries', LIBRARIES]
    if name == 'touch_board':
        args.extend(['--build-property', 'build.partitions=partitions'])
    subprocess.run([*args, DEV / 'firmware' / name], check=True)


def package(name, build):
    app = build / (name + '.ino.bin')
    marker = b'PM1 BUILD ' if name == 'input_board' else b'PM2 OPTIONS build='
    image = app.read_bytes()
    version = image.partition(marker)[2].split(b'\0', 1)[0].split(b' ', 1)[0]
    if not version or b'-pro' in version:
        raise ValueError('Unexpected firmware build identifier')
    table = build / (name + '.ino.partitions.bin')
    previous, = DEV.parent.glob('01_*/*/' + name + '.full.bin')
    if previous.read_bytes()[0x8000:0x8000 + table.stat().st_size] != table.read_bytes():
        raise ValueError('Partition table has changed. Review the upgrade procedure first.')
    full = build / (name + '.full.bin')
    subprocess.run([PACKAGES / 'tools/esptool_py/5.3.1/esptool.exe', '--chip', 'esp32s3',
                    'merge-bin', '-o', full, '--flash-mode', 'dio', '--flash-size', '16MB',
                    '--flash-freq', '80m', '0x0', build / (name + '.ino.bootloader.bin'),
                    '0x8000', table, '0xe000', PACKAGES / 'hardware/esp32/3.3.12/tools/partitions/boot_app0.bin',
                    '0x10000', app], check=True)
    if full.read_bytes()[0x10000:] != image:
        raise ValueError('Merged image does not contain the expected application')
    print(name, version.decode('ascii'))
    for path in (app, full, table):
        print(path, hashlib.sha256(path.read_bytes()).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('board', choices=['1', '2'])
    name = 'input_board' if parser.parse_args().board == '1' else 'touch_board'
    build = DEV / '.build' / name
    compile_board(name, build)
    package(name, build)
