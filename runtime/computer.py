"""GUI actions and observations. This module runs *inside* the private desktop."""
import base64
import json
import os
import re
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from pathlib import Path

from headless import Driver, wait_for

ROOT = Path('/out/work')
output_lock = threading.Lock()


def emit(**data):
    with output_lock:
        print(json.dumps(data), flush=True)


def read_sheet(path):
    ns = {'t': 'urn:oasis:names:tc:opendocument:xmlns:table:1.0',
          'p': 'urn:oasis:names:tc:opendocument:xmlns:text:1.0'}
    rows = []
    for row in ET.parse(path).findall('.//t:table-row', ns):
        values = []
        for cell in row.findall('t:table-cell', ns):
            values.append(''.join(''.join(p.itertext()) for p in cell.findall('p:p', ns)))
        if any(values):
            rows.append(values)
    return rows


class Computer:
    def __init__(self, session):
        self.session = session
        self.driver = Driver(Path('/deps/usr/lib/cua-driver/cua-driver'), session)
        self.driver.start()
        self.env = dict(self.driver.env, GDK_BACKEND='wayland', QT_QPA_PLATFORM='wayland',
                        SAL_USE_VCLPLUGIN='gtk3', OMP_THREAD_LIMIT='1')
        # Keep a keyboard present between actions. Qt loses dialog focus if the
        # last keyboard disappears when a one-shot virtual input client exits.
        self.launch('wtype', '-s', '2147483647')
        self.app = None
        self.sheet = None
        time.sleep(.2)

    def launch(self, *args):
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, env=self.env, stdout=sys.stderr)
        self.session.clients.append(proc)
        return proc

    def run(self, *args):
        return subprocess.check_output(args, timeout=12, env=self.env, stdin=subprocess.DEVNULL)

    def frames(self):
        previous = None
        while self.session.process.poll() is None:
            try:
                data = self.run('grim', '-c', '-s', '1.5', '-t', 'jpeg', '-q', '82', '-')
                if data != previous:
                    emit(frame=base64.b64encode(data).decode())
                    previous = data
            except subprocess.SubprocessError:
                pass
            time.sleep(.35)

    def open(self, app, url=''):
        self.app = app
        if app == 'Calc':
            for i in range(1, 10000):
                self.sheet = ROOT / f'Sheet-{i}.fods'
                try:
                    with self.sheet.open('xb') as out:
                        out.write(Path('/app/blank.fods').read_bytes())
                    break
                except FileExistsError:
                    continue
            else:
                raise ValueError('Too many sheets')
            self.launch('libreoffice', '--norestore', '--nologo', '--nofirststartwizard', str(self.sheet))
        elif app == 'Files':
            self.launch('folio', str(ROOT))
        elif app == 'Browser':
            self.launch('socat', 'TCP-LISTEN:8080,bind=127.0.0.1,reuseaddr,fork', 'UNIX-CONNECT:/out/relay')
            self.launch('/usr/lib/chromium/chromium', '--ozone-platform=wayland', '--disable-gpu',
                        '--no-first-run', '--no-default-browser-check', '--disable-background-networking',
                        '--blink-settings=scriptEnabled=false', '--disable-sync', '--disable-quic', '--user-data-dir=/out/chrome',
                        '--proxy-server=http://127.0.0.1:8080', '--proxy-bypass-list=<-loopback>', url)
        else:
            raise ValueError('Unknown application')
        wait_for(lambda: self.focused(), 20, 'Application did not open')
        time.sleep(2 if app == 'Browser' else .65)
        threading.Thread(target=self.frames, daemon=True).start()
        if app == 'Calc':
            return wait_for(self.grid, 28, 'Calc did not display a grid')
        return self.observe()

    def grid(self):
        state = self.observe()
        return state if 'Sheet' in state['screen'] and 'File' in state['screen'] else None

    def focused(self):
        active = self.session.json('activewindow')
        expected = {'Files': 'folio', 'Calc': 'libreoffice-calc', 'Browser': 'chromium-browser'}
        return active if active.get('class') == expected[self.app] else None

    def input(self, action):
        if 'click' in action:
            x, y = action['click']
            monitor = self.session.json('monitors')[0]
            params = {'x': int(x * monitor['width'] / monitor['scale']),
                      'y': int(y * monitor['height'] / monitor['scale'])}
            tool = 'click'
        elif 'key' in action:
            tool, params = 'press_key', {'key': action['key']}
        else:
            tool, params = 'type_text', {'text': action['text']}
        code, result = self.driver.call(tool, dict(params, scope='desktop'), timeout=8)
        self.driver.calls.clear()
        if code or 'code' in result:
            raise ValueError(result.get('reason', 'Input failed'))

    def observe(self):
        active = self.session.json('activewindow')
        state = {'title': active.get('title', ''), 'focused': bool(self.focused())}
        if self.app == 'Files':
            state['files'] = sorted(p.name for p in ROOT.iterdir() if p.is_file() and not p.is_symlink())[:80]
            state['folders'] = sorted(p.name for p in ROOT.iterdir() if p.is_dir() and not p.is_symlink())[:80]
        if self.sheet:
            state.update(sheet=self.sheet.name, rows=read_sheet(self.sheet))
        screenshot = self.run('grim', '-t', 'png', '-')
        ocr = subprocess.run(['tesseract', 'stdin', 'stdout', '--psm', '11'], env=self.env,
                             input=screenshot, capture_output=True, timeout=12, check=True)
        state['screen'] = ocr.stdout.decode(errors='replace')[:2200]
        return state

    def files(self, file, folder):
        if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9 _-]{0,48}', folder):
            raise ValueError('Use a simple folder name')
        dest = ROOT / folder
        if dest.is_symlink():
            raise ValueError('Cannot use a link')
        if file:
            src = ROOT / file
            if (not re.fullmatch(r'[\w][\w. -]{0,95}', file, re.ASCII) or not src.is_file()
                    or src.is_symlink() or (dest / file).exists()
                    or sum(file.casefold() in p.name.casefold() for p in ROOT.iterdir()) != 1):
                raise ValueError('The source is ambiguous, missing or already filed')
        self.goto(ROOT)
        if not dest.is_dir():
            self.input({'key': 'ctrl+shift+n'})
            time.sleep(.3)
            self.input({'key': 'ctrl+a'})
            self.input({'text': folder})
            self.input({'key': 'Return'})
            wait_for(dest.is_dir, 3, 'Folder creation was not confirmed')
        if file:
            self.goto(ROOT)
            self.run('wtype', '-s', '80', file, '-s', '350', '-k', 'Down', '-s', '100',
                     '-M', 'ctrl', '-k', 'x', '-m', 'ctrl', '-s', '180', '-k', 'Escape', '-s', '200')
            # Check Folio's actual clipboard selection before pasting anything.
            selection = self.run('wl-paste', '-t', 'text/uri-list').decode().strip()
            if selection != src.as_uri():
                raise ValueError('Folio selected a different item')
            self.goto(dest)
            self.input({'key': 'ctrl+v'})
            wait_for(lambda: (dest / file).is_file() and not src.exists(), 5, 'Move was not confirmed')
            self.goto(dest)
        return {'verified': str((dest / file).relative_to(ROOT))}

    def goto(self, path):
        self.run('wtype', '-s', '80', '-M', 'ctrl', '-k', 'l', '-m', 'ctrl', '-s', '200',
                 str(path), '-k', 'Return', '-s', '400')

    def row(self, values, index):
        modified = self.sheet.stat().st_mtime_ns
        saved = read_sheet(self.sheet)
        if len(saved) != index:
            raise ValueError('The sheet changed during entry')
        args = ['-s', '80', '-M', 'ctrl', '-k', 'Home', '-m', 'ctrl', '-s', '100']
        for _ in range(index):
            args.extend(['-k', 'Down'])
        for col, value in enumerate(values):
            if col:
                args.extend(['-k', 'Tab', '-s', '70'])
            if not re.fullmatch(r'[ -~]{1,64}', value) or value.lstrip().startswith(('=', '+', '@', '-')):
                raise ValueError('Use short, plain text cells without formulas')
            args.extend(['-s', '30', value])
        self.run('wtype', *args, '-k', 'Return', '-s', '150', '-M', 'ctrl', '-k', 's', '-m', 'ctrl', '-s', '350')
        rows = wait_for(lambda: read_sheet(self.sheet) if self.sheet.stat().st_mtime_ns != modified else None,
                        6, 'Calc did not save the sheet')
        if len(rows) != index + 1 or rows[-1][:len(values)] != values:
            raise ValueError(f'Expected {values}, read {rows[-1:]}. Check the saved sheet.')
        return {'verified': rows[-1], 'sheet': self.sheet.name}

    def act(self, a):
        if 'open' in a:
            return self.open(a['open'], a.get('url'))
        if 'human' in a:
            self.input(a['human'])
            return {}
        if 'observe' in a:
            return self.observe()
        if not self.focused():
            raise ValueError('An unexpected window has focus')
        if 'folder' in a and self.app == 'Files':
            return self.files(a.get('file', ''), a['folder'])
        if 'row' in a and self.app == 'Calc':
            return self.row(a['row'], a['index'])
        if self.app == 'Browser' and 'url' in a:
            self.input({'key': 'ctrl+l'})
            self.input({'text': a['url']})
            self.input({'key': 'Return'})
            time.sleep(2)
        elif self.app == 'Browser' and 'find' in a:
            self.input({'key': 'ctrl+f'})
            self.input({'text': a['find']})
            self.input({'key': 'Return'})
            self.input({'key': 'Escape'})
            time.sleep(.45)
        elif 'read' in a and self.app == 'Browser':
            self.run('wl-copy', '--clear')
            self.input({'key': 'ctrl+a'})
            self.input({'key': 'ctrl+c'})
            time.sleep(.25)
            page = self.run('wl-paste', '-n').decode(errors='replace')[:16000]
            self.input({'key': 'ctrl+l'})
            self.input({'key': 'ctrl+c'})
            time.sleep(.2)
            location = self.run('wl-paste', '-n').decode(errors='replace').strip()
            self.input({'key': 'Escape'})
            self.input({'key': 'Escape'})
            self.input({'key': 'ctrl+Home'})
            return {'page': page, 'location': location}
        else:
            self.input(a)
            time.sleep(.35)
        return self.observe()


def start(session):
    computer = Computer(session)
    try:
        emit(ready=True)
        for line in sys.stdin:
            action = json.loads(line)
            try:
                emit(result=computer.act(action), serial=action['serial'])
            except Exception as exc:
                emit(failure=str(exc)[:300], serial=action['serial'])
    finally:
        # A disposable compositor exits without Calc's normal shutdown dialog.
        if computer.sheet:
            lock = ROOT / ('.~lock.' + computer.sheet.name + '#')
            if lock.is_file() and not lock.is_symlink() and lock.read_bytes().endswith(
                    b'file:///out/home/.config/libreoffice/4;'):
                lock.unlink()
        computer.driver.stop()
