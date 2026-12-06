"""Local, read-only R22G live attitude viewer. Requires 64-bit Python 3.8+ on Windows."""
import argparse
import ctypes
import json
import mimetypes
import os
import threading
import time
import urllib.request
import webbrowser
from collections import deque
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit

from fusion import Attitude
from probe import Library, Probe, ProbeError

ROOT = Path(__file__).resolve().parent
STATIC = {('/'+p.name): p for p in (ROOT/'web').iterdir() if p.is_file()}
STATIC['/'] = STATIC['/index.html']
APP = 'microduck-r22g-pose'


@contextmanager
def sampling_timer():
    # On Windows with Python 3.8 a 1 ms sleep can otherwise consume an
    # entire scheduler tick. Request fine timing only while sampling.
    timer = ctypes.WinDLL('winmm') if os.name == 'nt' else None
    fine = timer is not None and timer.timeBeginPeriod(1) == 0
    try:
        yield
    finally:
        if fine:
            timer.timeEndPeriod(1)


class LiveBoard:
    def __init__(self, serial):
        self.serial = serial
        self.changed = threading.Condition()
        self.clients = 0
        self.version = 0
        self.state = dict(status='idle', message='等待打开监视器', sample=None)
        self.published_at = time.perf_counter()
        self.session = 0
        threading.Thread(target=self.worker, name='swd-reader', daemon=True).start()

    def publish(self, state):
        with self.changed:
            self.state = state
            self.published_at = time.perf_counter()
            self.version += 1
            self.changed.notify_all()

    def snapshot(self):
        # A USB operation can block. A heartbeat must never re-publish an old
        # live frame as fresh while the reader is still inside the driver.
        state = self.state
        if state['status'] == 'live':
            age = state['age_ms'] + round((time.perf_counter() - self.published_at) * 1000)
            if age > 350:
                return dict(state, status='waiting', message='等待新的实板样本', sample=None, age_ms=age)
        return state

    def subscribe(self, delta):
        with self.changed:
            self.clients += delta
            self.changed.notify_all()

    def worker(self):
        library = None
        while True:
            with self.changed:
                self.changed.wait_for(lambda: self.clients > 0)
            probe = None
            try:
                self.publish(dict(status='connecting', message='正在通过 ST-LINK 读取芯片', sample=None))
                if library is None:
                    library = Library()
                probe = Probe(library, self.serial)
                self.session += 1
                with sampling_timer():
                    self.collect(probe)
            except (OSError, ProbeError, AttributeError) as exc:
                self.publish(dict(status='disconnected', message=str(exc), sample=None))
                with self.changed:
                    self.changed.wait_for(lambda: self.clients == 0, timeout=1.4)
            finally:
                if probe:
                    probe.close()
            if not self.clients:
                self.publish(dict(status='idle', message='采样已暂停', sample=None))

    def collect(self, probe):
        filter_ = Attitude()
        last_time = None
        previous_seq = None
        rate_window = deque()
        last_emit = 0.0
        last_host_sample = time.perf_counter()
        hz = None
        latest = None
        failures = 0
        self.publish(dict(status='waiting', message='等候第一组有效六轴数据', firmware=probe.firmware, sample=None))
        while self.clients:
            try:
                fault, item = probe.sample()
                failures = 0
            except ProbeError:
                # Keep the heading and the open session on an isolated USB
                # transfer failure. Reconnect if the link actually stays down.
                failures += 1
                if failures >= 3:
                    raise
                time.sleep(.001)
                continue
            host = time.perf_counter()
            if item is not None:
                seq, stamp, raw, age_at_host, read_ms = item
                if last_time is not None and (((stamp-last_time) & 0xffffffff) > 3000 or
                                              ((seq-previous_seq) & 0xffffffff) > 1000):
                    filter_ = Attitude()
                    self.session += 1
                    rate_window.clear()
                    hz = None
                last_time, previous_seq, last_host_sample = stamp, seq, host
                rate_window.append((host, seq))
                while len(rate_window) > 2 and host-rate_window[0][0] > 1.5:
                    rate_window.popleft()
                span = host-rate_window[0][0]
                if span > 0.65:
                    hz = round(((seq-rate_window[0][1]) & 0xffffffff)/span, 1)
                latest = filter_.update(stamp, raw)
                latest.update(seq=seq, stamp=stamp, session=self.session, hz=hz,
                              age_at_host_ms=age_at_host, read_ms=read_ms,
                              host_ms=round(host*1000, 3))
            lag = host-last_host_sample
            # No stale or duplicate sample advances the quaternion or the plots.
            if item or host-last_emit >= .12:
                fresh = latest is not None and lag < .35
                message = '实板在线' if fresh else ('等待两路采样配对' if fault == 6 else '等待有效样本')
                self.publish(dict(status='live' if fresh else 'waiting', message=message,
                                  firmware=probe.firmware, fault=fault, age_ms=round(lag*1000),
                                  sample=latest if fresh else None))
                last_emit = host
            if lag > 2.5:
                # Recheck the target after a board power cycle or an unplug.
                if (probe.word(0x40015800) & 0xfff) != 0x443:
                    raise ProbeError('目标板离线，检查板子供电和三根信号线')
                if lag > 7:
                    raise ProbeError('未收到新的有效样本，重新核对目标板')
            time.sleep(.001)


class Handler(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    disable_nagle_algorithm = True

    def log_message(self, *args):
        pass

    def send_bytes(self, content, kind, cache='no-store'):
        self.send_response(200)
        self.send_header('Content-Type', kind)
        self.send_header('Content-Length', str(len(content)))
        self.send_header('Cache-Control', cache)
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.end_headers()
        self.wfile.write(content)

    def do_GET(self):
        port = self.server.server_port
        if self.headers.get('Host','') not in {f'127.0.0.1:{port}', f'localhost:{port}'}:
            self.send_error(403)
            return
        path = urlsplit(self.path).path
        board = self.server.board
        try:
            if path == '/events':
                self.events(board)
            elif path == '/api/clock':
                # A local browser can bound its clock offset by the round-trip
                # time and compare a draw timestamp with sample.host_ms.
                self.send_bytes(json.dumps({'host_ms': time.perf_counter()*1000}).encode(),
                                'application/json; charset=utf-8')
            elif path == '/api/state':
                with board.changed:
                    state = dict(board.snapshot(), app=APP, clients=board.clients)
                self.send_bytes(json.dumps(state).encode(), 'application/json; charset=utf-8')
            elif path in STATIC:
                file = STATIC[path]
                kind = {'.js':'text/javascript; charset=utf-8','.glb':'model/gltf-binary',
                        '.woff2':'font/woff2'}.get(file.suffix) or mimetypes.guess_type(file.name)[0] or 'application/octet-stream'
                # Revalidate local assets on restart so replacing the viewer never mixes versions.
                self.send_bytes(file.read_bytes(), kind, 'no-cache')
            else:
                self.send_error(404)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, TimeoutError):
            pass

    def events(self, board):
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream; charset=utf-8')
        self.send_header('Cache-Control', 'no-store')
        self.send_header('Connection', 'close')
        self.end_headers()
        self.close_connection = True
        board.subscribe(1)
        try:
            version = -1
            while True:
                with board.changed:
                    board.changed.wait_for(lambda: version != board.version, timeout=.6)
                    version, snapshot = board.version, board.snapshot()
                self.wfile.write(('data: '+json.dumps(snapshot, separators=(',',':'))+'\n\n').encode())
                self.wfile.flush()
        finally:
            board.subscribe(-1)


def main():
    parser = argparse.ArgumentParser(description='R22G 实时姿态 · 本机工作台')
    parser.add_argument('--port', type=int, default=8876)
    parser.add_argument('--open', action='store_true', help='打开或重新打开监视器')
    parser.add_argument('--serial', default=os.environ.get('STLINK_SERIAL'))
    args = parser.parse_args()
    url = f'http://127.0.0.1:{args.port}/'
    try:
        http = ThreadingHTTPServer(('127.0.0.1', args.port), Handler)
    except OSError:
        try:
            with urllib.request.urlopen(url+'api/state', timeout=1.2) as response:
                running = json.load(response).get('app') == APP
        except (ValueError, OSError):
            running = False
        if not running:
            raise
        if args.open:
            webbrowser.open(url)
        return
    http.board = LiveBoard(args.serial)
    if args.open:
        threading.Timer(.3, lambda: webbrowser.open(url)).start()
    try:
        http.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        http.server_close()


if __name__ == '__main__':
    main()
