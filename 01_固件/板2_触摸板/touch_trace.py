"""Arm board 2 before playing. Press Enter after a jump to save the ring."""
import csv
import sys
import time
from datetime import datetime
from pathlib import Path

import serial
from serial.tools import list_ports


OWNERS = ('None', 'Joystick', 'Camera', 'Cursor', 'Button', 'MouseDrag',
          'Repeat', 'Macro', 'Tap', 'Remote')
EVENTS = dict(D='DOWN', V='MOVE', U='UP', S='HELD', M='MOUSE', X='DISCONNECT')


def command(port, letter):
    value = ord(letter)
    crc = value
    for _ in range(8):
        crc = ((crc << 1) ^ (7 if crc & 128 else 0)) & 255
    message = bytearray([126])
    for b in (value, crc):
        if b in (125, 126):
            message.append(125)
            b ^= 32
        message.append(b)
    message.append(126)
    port.write(message)


def response(port, timeout=3):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = port.readline().decode('ascii', errors='replace').strip()
        if line.startswith('PM2 TRACE '):
            return line[10:]
    raise TimeoutError('板 2 未响应。请检查 COM 口、固件版本和串口占用情况。')


def snapshot(port):
    command(port, 'T')
    header = response(port)
    if not header.startswith('BEGIN '):
        raise ValueError('未收到记录开头，请重新启动采集。')
    count = int(header.split()[1])
    if not 0 <= count <= 4096:
        raise ValueError('记录数量异常。')
    rows = []
    elapsed = 0
    for _ in range(count):
        raw = port.readline().decode('ascii').strip().split(',')
        if len(raw) != 7 or raw[1] not in EVENTS:
            raise ValueError('数据传输中断或混入其他串口输出，请关闭其他诊断程序再试。')
        us, event, ident, kind, index, x, y = raw
        us, ident, kind, index, x, y = map(int, (us, ident, kind, index, x, y))
        if not 0 <= kind < len(OWNERS):
            raise ValueError('无法识别动作来源。')
        if rows:
            elapsed += (us - previous) & 0xffffffff
        previous = us
        contact = event not in ('M', 'X')
        rows.append((elapsed, us, EVENTS[event], ident if contact else '',
                     OWNERS[kind], index if contact else '',
                     x if contact else '', y if contact else '',
                     x if event == 'M' else '', y if event == 'M' else '',
                     ident if event == 'M' else ''))
    if response(port) != 'END':
        raise ValueError('记录不完整。')
    return rows


def save(rows):
    folder = Path(__file__).resolve().parent / 'traces'
    folder.mkdir(exist_ok=True)
    path = folder / datetime.now().strftime('touch_%Y%m%d_%H%M%S_%f.csv')
    with path.open('x', encoding='utf-8-sig', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(('elapsed_us', 'timer_us', 'event', 'hid_id', 'owner',
                         'index_zero_based', 'hid_x', 'hid_y', 'mouse_dx', 'mouse_dy', 'buttons'))
        writer.writerows(rows)
    return path


def main():
    if len(sys.argv) > 1:
        name = sys.argv[1]
    else:
        for item in list_ports.comports():
            print(item.device, item.description)
        name = input('请输入板 2 的 COM 口（例如 COM5）> ').strip()
    if name.isdigit():
        name = 'COM' + name
    if not name.upper().startswith('COM') or not name[3:].isdigit():
        raise ValueError('请输入正确的 COM 口。')
    port = serial.Serial(baudrate=460800, timeout=1, write_timeout=1)
    port.dtr = port.rts = False
    port.port = name
    with port:
        port.reset_input_buffer()
        try:
            command(port, 'A')
            status = response(port)
            if status == 'NO_MEMORY':
                raise RuntimeError('板 2 可用内存不足，未启动记录。')
            if status != 'ARMED':
                raise RuntimeError('未启动记录，请检查板 2 固件版本。')
            while True:
                cmd = input('正在记录。发生猛划后立即按回车保存，输入 q 并回车停止 > ')
                if cmd.strip().lower() == 'q':
                    break
                print('正在导出，期间暂停记录，请稍候…')
                rows = snapshot(port)
                if rows:
                    print(f'已保存 {len(rows)} 条，覆盖 {rows[-1][0]/1e6:.3f} 秒', save(rows))
                else:
                    print('还没有触点或鼠标位移记录。')
        finally:
            command(port, 'E')
            port.flush()


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError, ValueError, EOFError, KeyboardInterrupt) as exc:
        print('采集已停止。', exc)
        sys.exit(1)
