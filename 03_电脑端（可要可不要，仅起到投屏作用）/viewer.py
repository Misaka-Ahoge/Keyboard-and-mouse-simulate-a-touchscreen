"""Standalone low-latency phone viewer for the ESP32 computer-mode wiring."""
import errno
import ipaddress
import struct
import threading
import time
import tkinter as tk
from contextlib import ExitStack
from dataclasses import dataclass
from pathlib import Path
from tempfile import TemporaryDirectory
from tkinter import messagebox, ttk

import av
from PIL import ImageTk

import receiver


UHD = {"超高清 2K": (2560, 30, 20), "超高清 4K": (3840, 30, 36)}
PRESETS = {
    "低延迟": (960, 60, 3),
    "均衡": (1280, 60, 4),
    "高清": (1920, 60, 10),
    **UHD,
}
FPS = (30, 45, 60, 90)
CODECS = {0: ("h264", "H.264"), receiver.HEVC_CONFIG: ("hevc", "H.265")}
QUALITY_MESSAGE = struct.Struct(">4sIHHI")


class Quality:
    def __init__(self):
        self.lock = threading.Lock()
        self.settings = PRESETS["高清"]
        self.prefer_hevc = False
        self.legacy_settings = self.settings
        self.revision = 1
        self.state = "disconnected"
        self.connected_at = 0.0

    def set(self, settings, prefer_hevc):
        with self.lock:
            if (settings, prefer_hevc) == (self.settings, self.prefer_hevc):
                return
            self.settings, self.prefer_hevc = settings, prefer_hevc
            if settings[0] not in (2560, 3840):
                self.legacy_settings = settings
            self.revision += 1
            if self.state != "disconnected":
                self.state = "pending"

    def connected(self):
        with self.lock:
            self.state = "checking"
            self.connected_at = time.monotonic()

    def disconnected(self):
        with self.lock:
            self.state = "disconnected"

    def snapshot(self):
        with self.lock:
            if self.state == "checking" and time.monotonic() - self.connected_at > 2:
                return "legacy"
            return self.state

    def send_pending(self, channel, previous, *, uhd, codec_choice, extended_fps):
        with self.lock:
            if self.revision == previous:
                return previous
            revision = self.revision
            settings = self.settings
            command = b"PMQ1"
            self.state = "pending"
            if settings[0] in (2560, 3840):
                if uhd:
                    command = b"PMQ2"
                else:
                    settings = self.legacy_settings
                    self.state = "update_required"
            elif self.prefer_hevc:
                if codec_choice:
                    command = b"PMQ3"
                else:
                    self.state = "codec_update_required"
            edge, fps, bitrate = settings
            if not extended_fps and fps > 60:
                fps = 60
                if self.state == "pending":
                    self.state = "fps_update_required"
            channel.sendall(QUALITY_MESSAGE.pack(command, revision, edge, fps, bitrate * 1_000_000))
            return revision

    def ack(self, revision, result):
        with self.lock:
            if revision == self.revision:
                self.state = {
                    receiver.QUALITY_OK: "applied",
                    receiver.QUALITY_REJECTED: "rejected",
                    receiver.QUALITY_FALLBACK: "fallback",
                    receiver.QUALITY_FPS_FALLBACK: "fps_fallback",
                }.get(result, self.state)


@dataclass(frozen=True)
class DisplayFrame:
    image: object
    codec: str
    received_at: float
    decoded_at: float


def open_phone_server(address, port):
    for candidate in dict.fromkeys((port, 18765, 0)):
        try:
            return receiver.PhoneServer((address, candidate), receiver.PhoneHandler)
        except OSError as error:
            retry = error.errno in (errno.EACCES, errno.EADDRINUSE) or getattr(error, "winerror", None) in (10013, 10048)
            if candidate == 0 or not retry:
                raise


class CastSession:
    def __init__(self):
        self.quality = Quality()
        self.pairing = receiver.Pairing()
        self.relay = receiver.Relay()
        self.stopping = threading.Event()
        self.presentation = threading.Condition()
        self.presentable = None
        self.address = None
        self.error = None
        threading.Thread(target=self.listen, daemon=True).start()
        threading.Thread(target=self.decode, daemon=True).start()

    def listen(self):
        try:
            address = receiver.lan_address()
            key = receiver.receiver_key()
            with TemporaryDirectory() as folder:
                tls = receiver.pairing_context(Path(folder), key)
                with open_phone_server(address, 8765) as phone:
                    phone.relay = self.relay
                    phone.pairing = self.pairing
                    phone.tls = tls
                    phone.quality = self.quality
                    self.address = f"{address}:{phone.server_address[1]}"
                    while not self.stopping.is_set():
                        phone.handle_request()
        except (OSError, ValueError) as error:
            self.error = error
        finally:
            self.address = None

    def decode(self):
        decoder = None
        encoding = None
        config = None
        for message, received_at in self.relay.stream(self.stopping, timed=True):
            _, stamp, kind = receiver.HEADER.unpack_from(message)
            if kind == 1:
                encoding = CODECS.get(stamp)
                config = message[receiver.HEADER.size:]
                decoder = None
                continue
            if kind == 4:
                decoder = config = encoding = None
                with self.presentation:
                    self.presentable = None
                continue
            if decoder is None and (kind != 2 or not config or encoding is None):
                continue
            try:
                payload = message[receiver.HEADER.size:]
                if decoder is None:
                    decoder = av.CodecContext.create(encoding[0], "r")
                    decoder.thread_count = 1
                    if encoding[0] == "hevc":
                        decoder.thread_type = "SLICE"
                        decoder.thread_count = 4
                    payload = config + payload
                frames = decoder.decode(av.Packet(payload))
            except av.error.FFmpegError:
                decoder = None
                continue
            if frames:
                try:
                    image = frames[-1].to_image()
                except av.error.FFmpegError:
                    continue
                with self.presentation:
                    self.presentable = DisplayFrame(image, encoding[1], received_at, time.monotonic())

    def close(self):
        self.stopping.set()
        with self.relay.condition:
            self.relay.condition.notify_all()
        with self.presentation:
            self.presentation.notify_all()


class Viewer:
    def __init__(self, root):
        self.root = root
        self.root.title("手机投屏查看器")
        self.root.geometry("1280x820")
        self.root.minsize(900, 620)
        self.root.configure(background="#080b12")
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.cast = CastSession()
        self.image = None
        self.photo = None
        self.last_frame = None
        self.quality = tk.StringVar(value="高清")
        self.codec = tk.StringVar(value="H.264")
        self.fps = tk.StringVar(value="60")
        self.bitrate = tk.StringVar(value="10")
        self.status = tk.StringVar(value="正在启动接收端…")
        self._build()
        self.tick()

    def _build(self):
        self.top = ttk.Frame(self.root, padding=12)
        self.top.pack(fill="x")
        ttk.Label(self.top, text="手机投屏查看器", font=("Segoe UI", 16, "bold")).pack(side="left")
        ttk.Label(self.top, textvariable=self.status).pack(side="left", padx=20)
        ttk.Label(self.top, text="画质").pack(side="left")
        ttk.Combobox(self.top, textvariable=self.quality, values=tuple(PRESETS), width=12, state="readonly").pack(side="left", padx=4)
        ttk.Label(self.top, text="编码").pack(side="left")
        ttk.Combobox(self.top, textvariable=self.codec, values=("H.264", "H.265"), width=8, state="readonly").pack(side="left", padx=4)
        ttk.Label(self.top, text="FPS").pack(side="left")
        ttk.Combobox(self.top, textvariable=self.fps, values=tuple(map(str, FPS)), width=4, state="readonly").pack(side="left", padx=4)
        ttk.Label(self.top, text="Mbps").pack(side="left")
        ttk.Entry(self.top, textvariable=self.bitrate, width=5).pack(side="left", padx=4)
        ttk.Button(self.top, text="应用画质", command=self.apply_quality).pack(side="left", padx=8)
        ttk.Button(self.top, text="全屏 F11", command=self.fullscreen).pack(side="right")
        self.canvas = tk.Canvas(self.root, background="#080b12", highlightthickness=0)
        self.canvas.pack(fill="both", expand=True, padx=12, pady=(0, 12))
        self.root.bind("<F11>", lambda _: self.fullscreen())
        self.root.bind("<Escape>", lambda _: self.exit_fullscreen())

    def apply_quality(self):
        try:
            edge, _, default_bitrate = PRESETS[self.quality.get()]
            fps = int(self.fps.get())
            bitrate = int(self.bitrate.get())
            if fps not in FPS or not 2 <= bitrate <= 40:
                raise ValueError
            if edge <= 2400 and fps > 60 and self.quality.get() in ("低延迟", "均衡", "高清"):
                pass
            self.cast.quality.set((edge, fps, bitrate), self.codec.get() == "H.265")
            self.status.set("已提交画质设置，等待手机确认…")
        except (KeyError, ValueError):
            self.status.set("码率请输入 2–40 Mbps，帧率请选择 30–90。")

    def fullscreen(self):
        full = not bool(int(self.root.attributes("-fullscreen")))
        self.root.attributes("-fullscreen", full)
        if full:
            self.top.pack_forget()
            self.canvas.pack_forget()
            self.canvas.pack(fill="both", expand=True)
        else:
            self.canvas.pack_forget()
            self.top.pack(fill="x")
            self.canvas.pack(fill="both", expand=True, padx=12, pady=(0, 12))

    def exit_fullscreen(self):
        if bool(int(self.root.attributes("-fullscreen"))):
            self.fullscreen()

    def tick(self):
        frame = self.cast.presentable
        if frame is not None and frame is not self.last_frame:
            self.last_frame = frame
            self.image = frame.image
            self.photo = ImageTk.PhotoImage(self.image)
            self.canvas.delete("all")
            width, height = self.canvas.winfo_width(), self.canvas.winfo_height()
            scale = min(width / self.image.width, height / self.image.height) if width and height else 1
            draw = self.image.resize((max(1, round(self.image.width * scale)), max(1, round(self.image.height * scale))))
            self.photo = ImageTk.PhotoImage(draw)
            self.canvas.create_image(width // 2, height // 2, image=self.photo)
            self.status.set(f"{self.cast.address or '等待地址'} · {self.image.width}×{self.image.height} · {frame.codec} · {self.cast.quality.snapshot()}")
        elif self.cast.error:
            self.status.set(f"接收端启动失败：{self.cast.error}")
        elif self.cast.address:
            self.status.set(f"地址 {self.cast.address} · 配对码 {self.cast.pairing.code} · 等待手机连接")
        self.root.after(33, self.tick)

    def close(self):
        self.cast.close()
        self.root.destroy()


def main():
    root = tk.Tk()
    try:
        Viewer(root)
        root.mainloop()
    except (OSError, RuntimeError, tk.TclError) as error:
        root.withdraw()
        messagebox.showerror("无法打开手机投屏查看器", str(error), parent=root)
        root.destroy()


if __name__ == "__main__":
    main()
