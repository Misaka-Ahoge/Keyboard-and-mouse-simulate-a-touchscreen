import datetime as dt
import ipaddress
import os
import secrets
import socket
import socketserver
import ssl
import struct
import subprocess
import threading
import time
from collections import deque
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.x509.oid import NameOID


ROOT = Path(__file__).resolve().parent
HEADER = struct.Struct('>IQB')
MAX_PACKET = 4 * 1024 * 1024
CODE_LENGTH = 6
QUALITY_HELLO = 0x504D510100000000
QUALITY_OK = 0x504D510200000000
QUALITY_REJECTED = 0x504D510300000000
QUALITY_UHD = 0x504D510400000000
QUALITY_FALLBACK = 0x504D510500000000
QUALITY_CODEC_CHOICE = 0x504D510600000000
QUALITY_EXTENDED_FPS = 0x504D510700000000
QUALITY_FPS_FALLBACK = 0x504D510800000000
HEVC_CONFIG = 1


def lan_address():
    if os.name == 'nt':
        # Prefer Wi-Fi over VPN and virtual adapters that own the default route.
        command = (
            'Get-NetAdapter -Physical | Where-Object Status -EQ Up | '
            'Sort-Object { if ($_.NdisPhysicalMedium -in 1,9) { 0 } else { 1 } } | '
            'ForEach-Object { Get-NetIPAddress -InterfaceIndex $_.ifIndex -AddressFamily IPv4 '
            '-ErrorAction SilentlyContinue } | Where-Object { $_.AddressState -eq "Preferred" '
            '-and $_.IPAddress -notlike "169.254.*" } | Select-Object -First 1 -ExpandProperty IPAddress'
        )
        try:
            result = subprocess.run(['powershell.exe', '-NoProfile', '-Command', command],
                                    capture_output=True, text=True, timeout=15, check=True,
                                    creationflags=subprocess.CREATE_NO_WINDOW)
            return str(ipaddress.IPv4Address(result.stdout.strip()))
        except (OSError, subprocess.SubprocessError, ValueError):
            pass
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.connect(('1.1.1.1', 53))
        return probe.getsockname()[0]


def receiver_key():
    return serialization.load_pem_private_key((ROOT / 'receiver-identity.pem').read_bytes(), password=None)


def pairing_context(folder, key):
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, 'Phone Mirror')])
    now = dt.datetime.now(dt.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - dt.timedelta(hours=1))
            .not_valid_after(now + dt.timedelta(days=7)).sign(key, hashes.SHA256()))
    cert_path, key_path = folder / 'cast.crt', folder / 'cast.key'
    cert_path.write_bytes(cert.public_bytes(serialization.Encoding.PEM))
    key_path.write_bytes(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                           serialization.NoEncryption()))
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(cert_path, key_path)
    return context


class Pairing:
    def __init__(self):
        self.code = f'{secrets.randbelow(10 ** CODE_LENGTH):0{CODE_LENGTH}d}'
        self.lock = threading.Lock()
        self.failures = 0
        self.retry_at = 0.

    def accept(self, code):
        with self.lock:
            now = time.monotonic()
            if now < self.retry_at:
                return False
            if secrets.compare_digest(code, self.code.encode('ascii')):
                self.failures = 0
                return True
            self.failures += 1
            if self.failures == 5:
                self.retry_at = now + 30
                self.failures = 0
            return False


class Relay:
    def __init__(self):
        self.condition = threading.Condition()
        self.packets = deque(maxlen=8)
        self.config = None
        self.sequence = 0
        self.publisher = threading.Lock()

    def publish(self, kind, message):
        received_at = time.monotonic()
        with self.condition:
            if kind == 1:
                self.config = message
                self.packets.clear()
            self.sequence += 1
            self.packets.append((self.sequence, kind, message, received_at))
            self.condition.notify_all()

    def end(self):
        with self.condition:
            self.config = None
            self.packets.clear()
            self.publish(4, HEADER.pack(0, 0, 4))

    def stream(self, stop=None, *, timed=False):
        after, needs_key = 0, True
        while True:
            with self.condition:
                self.condition.wait_for(lambda: self.sequence > after or (stop is not None and stop.is_set()))
                if stop is not None and stop.is_set():
                    return
                if not self.packets:
                    after = self.sequence
                    continue
                if self.packets[0][0] > after + 1:
                    needs_key = True
                packets = tuple(packet for packet in self.packets if packet[0] > after)
                config = self.config
            for after, kind, message, received_at in packets:
                if kind == 4:
                    needs_key = True
                    yield (message, received_at) if timed else message
                elif kind == 1:
                    needs_key = True
                elif kind == 2 and config:
                    if needs_key:
                        yield (config, received_at) if timed else config
                    needs_key = False
                    yield (message, received_at) if timed else message
                elif kind == 3 and not needs_key:
                    yield (message, received_at) if timed else message


def read_bytes(stream, count):
    data = stream.read(count)
    if len(data) != count:
        raise EOFError
    return data


class PhoneHandler(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        relay = self.server.relay
        try:
            with self.server.tls.wrap_socket(self.request, server_side=True) as phone, phone.makefile('rb') as stream:
                if not self.server.pairing.accept(read_bytes(stream, CODE_LENGTH)):
                    phone.sendall(b'\x00')
                    return
                if not relay.publisher.acquire(blocking=False):
                    phone.sendall(b'\x00')
                    return
                control = getattr(self.server, 'quality', None)
                try:
                    phone.sendall(b'\x01')
                    if control is not None:
                        control.connected()
                    revision, uhd, codec_choice, extended_fps = None, False, False, False
                    phone.settimeout(20)
                    while True:
                        header = read_bytes(stream, HEADER.size)
                        length, stamp, kind = HEADER.unpack(header)
                        if length == 0 and kind == 5:
                            if control is not None:
                                if stamp == QUALITY_HELLO:
                                    revision = 0
                                elif stamp == QUALITY_UHD:
                                    uhd = True
                                elif stamp == QUALITY_CODEC_CHOICE:
                                    codec_choice = True
                                elif stamp == QUALITY_EXTENDED_FPS:
                                    extended_fps = True
                                elif (result := stamp & 0xffffffff00000000) in (
                                        QUALITY_OK, QUALITY_REJECTED, QUALITY_FALLBACK, QUALITY_FPS_FALLBACK):
                                    control.ack(stamp & 0xffffffff, result)
                        elif kind in (1, 2, 3) and 1 <= length <= MAX_PACKET:
                            relay.publish(kind, header + read_bytes(stream, length))
                        else:
                            break
                        if revision is not None:
                            revision = control.send_pending(phone, revision, uhd=uhd, codec_choice=codec_choice,
                                                            extended_fps=extended_fps)
                finally:
                    if control is not None:
                        control.disconnected()
                    relay.end()
                    relay.publisher.release()
        except (OSError, EOFError):
            pass


class PhoneServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
