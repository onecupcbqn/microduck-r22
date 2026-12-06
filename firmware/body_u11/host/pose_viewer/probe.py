"""ST-LINK v1.9 host library, hot-plug mode. Only the debug memory read API is used."""
import ctypes as C
import os
import hashlib
import json
import shutil
import struct
import time
from pathlib import Path


class ProbeError(Exception):
    pass


OFFSETS = (0, 4, 0x428, 0x7c0, 0x9c8, 0xb08, 0xc18)
# STM32C011F4 BENCH binaries whose ELF symbols and memory layout were checked.
PROFILES = {
    (0x20001800,0x80004c9,0xd0dd2800,0x42a81b00,0x429a7e1b,0x603a21fa,0x201c): "首次 BENCH",
    (0x20001800,0x80004c9,0xd0dd2800,0x42a81b00,0xab0a001e,0x33016ba3,0x2005e5d6): "带宽校验版 BENCH",
    (0x20001800,0x8000501,0x2301fe4b,0xd9fa2818,0xd0012a06,0xf7ff0089,0x2b091a9b): "采样配对版 BENCH",
    (0x20001800,0x8000a65,0xf7ff000d,0x285cf5,0x781b4b08,0x421068a0,0x6a5920ff): "电源回读版 BENCH",
}

# Public stlink 1.9 stlink_t layout up through q_buf (stlink.h).
class ReadBuffers(C.Structure):
    _fields_ = [('backend', C.c_void_p), ('backend_data', C.c_void_p),
                ('c_buf', C.c_ubyte * 32), ('q_buf', C.c_ubyte * 1)]


SAMPLE_BASE = 0x20000068
SAMPLE_LENGTH = 0x4c


def library_path():
    override = os.environ.get('STLINK_DLL')
    if override and Path(override).is_file():
        return Path(override).resolve()
    local = Path(os.environ.get('LOCALAPPDATA', '.'))
    # The deployed copy survives cleanup of the tool download in Temp.
    roots = [Path(__file__).resolve().parent/'sttools', local/'Temp'/'r22g_20261125_sttools']
    for root in roots:
        found = next(root.glob('**/bin/libstlink.dll'), None)
        if found:
            return found
    exe = shutil.which('st-info.exe')
    if exe and Path(exe).with_name('libstlink.dll').is_file():
        return Path(exe).with_name('libstlink.dll')
    raise ProbeError('未找到 stlink-tools 的 64 位 libstlink.dll')


class Library:
    def __init__(self):
        if os.name != 'nt':
            raise ProbeError('采样服务需要在连接下载器的 Windows 电脑上运行')
        dll = library_path()
        self.directory_handle = os.add_dll_directory(str(dll.parent))
        self.lib = C.CDLL(str(dll))
        self.bind('init_chipids', None, C.c_char_p)(os.fsencode(dll.parent.parent/'share/stlink/config/chips'))
        self.open = self.bind('stlink_open_usb', C.c_void_p, C.c_int, C.c_int, C.c_char_p, C.c_int)
        self.close = self.bind('stlink_close', None, C.c_void_p)
        self.read = self.bind('stlink_read_debug32', C.c_int, C.c_void_p, C.c_uint32, C.POINTER(C.c_uint32))
        self.read_memory = self.bind('stlink_read_mem32', C.c_int, C.c_void_p, C.c_uint32, C.c_uint16)
        self.init_ap = (self.bind('_stlink_usb_init_ap', C.c_int, C.c_void_p, C.c_uint8)
                        if hasattr(self.lib, '_stlink_usb_init_ap') else None)

    def bind(self, name, result, *args):
        f = getattr(self.lib, name)
        f.argtypes, f.restype = list(args), result
        return f


class Probe:
    def __init__(self, lib, serial=None):
        self.lib = lib
        self.handle = lib.open(0, 0, serial.encode('ascii') if serial else None, 240)
        if not self.handle:
            raise ProbeError('等待 ST-LINK，检查 USB 和身体板供电')
        try:
            if (self.word(0x40015800) & 0xfff) != 0x443 or (self.word(0x1fff75a0) & 0xffff) != 16:
                raise ProbeError('未识别为身体板的 STM32C011F4')
            layout_file = Path(__file__).with_name("lifecycle-profile.json")
            layout = json.loads(layout_file.read_text()) if layout_file.is_file() else None
            self.lifecycle = None
            for _ in range(3):
                signature = tuple(self.word(0x08000000+i) for i in OFFSETS)
                matched = layout and signature == tuple(layout["signature"])
                if not matched and signature not in PROFILES:
                    continue
                vector = struct.pack('<2I', *signature[:2])
                if self.block(0x08000000, 8) != vector:
                    # If the board power-cycles while the probe stays powered,
                    # the MEM-AP may repeat the first word of every block.
                    # Reinitializing AP0 leaves the running MCU alone.
                    if self.lib.init_ap:
                        self.lib.init_ap(self.handle, 0)
                    if self.block(0x08000000, 8) != vector:
                        raise ProbeError('已识别固件，等待 ST-LINK 恢复连续地址读取')
                if matched:
                    size = layout["size"]
                    if not 0 < size <= 12288:
                        raise ProbeError('联动固件长度无效')
                    digest = hashlib.sha256()
                    for offset in range(0, size, 256):
                        digest.update(self.block(0x08000000 + offset, min(256, size-offset)))
                    if digest.hexdigest() != layout["sha256"]:
                        raise ProbeError('联动固件与当前姿态地址表不匹配')
                    self.lifecycle = layout
                    self.firmware = "身体板联动版"
                else:
                    self.firmware = PROFILES[signature]
                break
            else:
                raise ProbeError('当前固件没有已核对的姿态采样地址')
            # The first sequence is a baseline. A paused MCU can leave a
            # permanently "valid" sample and a frozen millisecond clock.
            self.last_seq = self.word(layout["address"] + layout["offsets"]["imu_seq"] if self.lifecycle else 0x200000ac)
        except Exception:
            self.close()
            raise

    def close(self):
        if self.handle:
            self.lib.close(self.handle)
            self.handle = None

    def word(self, addr):
        value = C.c_uint32()
        if self.lib.read(self.handle, addr, C.byref(value)) != 0:
            raise ProbeError('SWD 读取中断，正在重连')
        return value.value

    def sample(self):
        # Read the writer's sequence FIRST and its published mirror LAST in one
        # transfer. Separate SWD word requests span the entire 10 ms sample period.
        started = time.perf_counter()
        if self.lifecycle:
            return self.lifecycle_sample(started)
        data = self.block(SAMPLE_BASE, SAMPLE_LENGTH)
        seq, stamp = struct.unpack_from('<II', data)
        published, valid, fault = struct.unpack_from('<IBB', data, 0x44)
        if not seq or seq == self.last_seq or published != seq or valid != 1 or fault:
            return fault, None
        axes = data[0x18:0x24]
        if axes != data[0x38:0x44]:
            return fault, None
        age = (self.word(0x2000000c) - stamp) & 0xffffffff
        if age > 50:
            return fault, None
        self.last_seq = seq
        return 0, (seq, stamp, struct.unpack('<6h', axes), age,
                   round((time.perf_counter()-started)*1000, 2))

    def lifecycle_sample(self, started):
        layout = self.lifecycle
        fields = layout["offsets"]
        first = fields["imu_seq"]
        length = ((max(fields["imu_valid"], fields["fault"])+4)//4)*4-first
        def snapshot():
            b = self.block(layout["address"] + first, length)
            seq, stamp = struct.unpack_from("<II", b)
            axes = struct.unpack_from("<6h", b, fields["acc"]-first)
            return seq, stamp, axes, b[fields["imu_valid"]-first], b[fields["fault"]-first]
        value = snapshot()
        seq, stamp, axes, valid, fault = value
        if seq == self.last_seq or not seq or valid != 1 or fault or snapshot() != value:
            return fault, None
        age = (self.word(layout["ticks_ms"]) - stamp) & 0xffffffff
        if age > 50:
            return fault, None
        self.last_seq = seq
        return 0, (seq, stamp, axes, age, round((time.perf_counter()-started)*1000, 2))

    def block(self, address, length):
        if self.lib.read_memory(self.handle, address, length) != 0:
            raise ProbeError('SWD 数据块读取中断，正在重连')
        return C.string_at(self.handle + ReadBuffers.q_buf.offset, length)
