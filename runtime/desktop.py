"""Private Hyprland only. Line-oriented JSON in and verified terminal events out."""
import json
import os
import socket
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Lock

from headless import Driver, Session, find_window, load, wait_for

output = Lock()


def emit(**data):
    with output:
        print(json.dumps(data), flush=True)


class Pad:
    def __init__(self, session, name):
        self.name = name
        self.lock = Lock()
        root = Path('/out') / name
        root.mkdir(mode=0o700)
        path = str(root / 'readback.sock')
        with socket.socket(socket.AF_UNIX) as server:
            server.settimeout(10)
            server.bind(path)
            server.listen()
            window = session.spawn('deskchoir-' + name, 'python', '/app/pad.py', path)
            self.reader, _ = server.accept()
        self.reader.settimeout(2)
        self.driver = Driver(Path('/deps/usr/lib/cua-driver/cua-driver'), session)
        self.driver.env['HOME'] = str(root)
        self.driver.start()
        info = wait_for(lambda: find_window(self.driver.call('list_windows')[1], window['pid']),
                        12, f'Cannot find {name}')
        self.target = {key: info[key] for key in ('pid', 'window_id')}
        self.failed = False

    def type_line(self, text):
        with self.lock:
            partial = b''
            try:
                if self.failed or not text.isascii() or not text.isprintable() or not 0 < len(text) <= 260:
                    raise ValueError('Restart the session before sending more text.')
                args = dict(self.target, text=text + '\n', session=self.name, delivery_mode='background')
                with ThreadPoolExecutor(max_workers=1) as pool:
                    call = pool.submit(self.driver.call, 'type_text', args, timeout=25)
                    deadline = time.monotonic() + 26
                    while b'\r' not in partial and len(partial) <= len(text):
                        try:
                            data = self.reader.recv(1024)
                        except socket.timeout:
                            if call.done() or time.monotonic() > deadline:
                                break
                            continue
                        if not data:
                            break
                        partial += data
                        emit(lane=self.name, preview=partial.decode('ascii', 'replace').rstrip('\r'))
                    code, result = call.result()
                if code or partial != text.encode() + b'\r':
                    raise ValueError(result.get('reason', 'Terminal readback mismatch'))
                emit(lane=self.name, line=text)
            except Exception as error:
                # Never replay a prefix or promote a failed request to foreground input.
                self.failed = True
                emit(lane=self.name, error=str(error), partial=partial.decode('ascii', 'replace').strip())


def main():
    env = dict(os.environ, WLR_BACKENDS='headless', WLR_LIBINPUT_NO_DEVICES='1',
               WLR_RENDER_DRM_DEVICE=os.environ['DESKCHOIR_RENDER_NODE'], WLR_RENDERER='gles2',
               LD_PRELOAD='/deps/parent.so')
    Path('sway.cfg').write_text('output * resolution 1600x1000\n')
    parent = subprocess.Popen(['sway', '-c', '/out/sway.cfg'], env=env, stdout=sys.stderr)
    session = Session(Path('/out'))
    # Avoid moving the targets during the first background keystrokes.
    with session.config.open('a') as config:
        config.write('hl.config({ animations = { enabled = false } })\n')
    pads = {}
    try:
        wait_for(lambda: Path('/run/private/wayland-1').is_socket(), 8, 'Headless Sway failed')
        session.start()
        _, checks = load(session, Path('/deps/cua-hyprland-plugin.so'))
        if not all(checks.values()):
            raise RuntimeError(f'Incompatible plugin. Rebuild with bin/prepare. {checks}')
        for name in ('alpha', 'beta'):
            pads[name] = Pad(session, name)
        session.spawn('deskchoir-foreground', 'sleep', 'infinity')
        time.sleep(.5)
        emit(ready=True)
        with ThreadPoolExecutor(max_workers=2) as pool:
            for line in sys.stdin:
                request = json.loads(line)
                pool.submit(pads[request['lane']].type_line, request['text'])
    finally:
        for pad in pads.values():
            pad.driver.stop()
        session.stop()
        parent.terminate()


if __name__ == '__main__':
    try:
        main()
    except Exception as exc:
        emit(error=str(exc))
        raise
