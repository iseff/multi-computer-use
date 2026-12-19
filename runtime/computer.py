"""GUI actions and observations. This module runs *inside* the private desktop."""
import base64
import struct
import json
import os
import re
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZipFile

import catalog
from headless import Driver, wait_for

ROOT = Path('/out/work')
output_lock = threading.Lock()


def emit(**data):
    with output_lock:
        print(json.dumps(data), flush=True)


def blank_document(path):
    # Seed only an empty OpenDocument file. Writer handles all edits and saves.
    mime = 'application/vnd.oasis.opendocument.text'
    with ZipFile(path, 'x') as doc:
        doc.writestr('mimetype', mime)
        doc.writestr('META-INF/manifest.xml', f"""
          <manifest:manifest xmlns:manifest="urn:oasis:names:tc:opendocument:xmlns:manifest:1.0"
                             manifest:version="1.3">
            <manifest:file-entry manifest:full-path="/" manifest:media-type="{mime}"/>
            <manifest:file-entry manifest:full-path="content.xml" manifest:media-type="text/xml"/>
          </manifest:manifest>""")
        doc.writestr('content.xml', """
          <office:document-content xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0"
                                   xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0"
                                   office:version="1.3">
            <office:body><office:text><text:p/></office:text></office:body>
          </office:document-content>""")


def read_document(path):
    text = '{urn:oasis:names:tc:opendocument:xmlns:text:1.0}'
    with ZipFile(path) as doc:
        content = ET.fromstring(doc.read('content.xml'))
    return [''.join(element.itertext()) for element in content.iter()
            if element.tag in (text + 'p', text + 'h') and ''.join(element.itertext())]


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


def contiguous(path):
    # Calc encodes gaps and duplicate rows using repeat counts. Never overwrite them.
    ns = '{urn:oasis:names:tc:opendocument:xmlns:table:1.0}'
    rows = ET.parse(path).findall('.//' + ns + 'table-row')
    for row in rows[:len(read_sheet(path))]:
        if row.get(ns + 'number-rows-repeated', '1') != '1' or not ''.join(row.itertext()).strip():
            return False
    return True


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
        self.viewing = False
        self.app = None
        self.office = None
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
            time.sleep(.045 if self.viewing else .24)

    def open(self, app, url='', desktop_id=None):
        self.app = app
        if desktop_id:
            launcher = catalog.installed().get(desktop_id)
            if not launcher or catalog.ADAPTERS.get(desktop_id, 'Desktop') != app:
                raise ValueError('The selected launcher is no longer available')
        if app in ('Calc', 'Writer'):
            for i in range(1, 10000):
                path = ROOT / (f'Document-{i}.odt' if app == 'Writer' else f'Sheet-{i}.fods')
                try:
                    if app == 'Writer':
                        blank_document(path)
                    else:
                        with path.open('xb') as out:
                            out.write(Path('/app/blank.fods').read_bytes())
                    self.office = path
                    break
                except FileExistsError:
                    continue
            else:
                raise ValueError('Too many documents')
            self.launch('libreoffice', '--norestore', '--nologo', '--nofirststartwizard', str(self.office))
        elif app == 'Files':
            self.launch('folio', str(ROOT))
        elif app == 'Browser':
            self.launch('socat', 'TCP-LISTEN:8080,bind=127.0.0.1,reuseaddr,fork', 'UNIX-CONNECT:/out/relay')
            self.launch('/usr/lib/chromium/chromium', '--ozone-platform=wayland', '--disable-gpu',
                        '--no-first-run', '--no-default-browser-check', '--disable-background-networking',
                        '--blink-settings=scriptEnabled=false', '--disable-sync', '--disable-quic', '--user-data-dir=/out/chrome',
                        '--proxy-server=http://127.0.0.1:8080', '--proxy-bypass-list=<-loopback>', url)
        elif app == 'Desktop' and desktop_id:
            # Use the registered launcher with no model-supplied command line.
            self.launch('gio', 'launch', launcher.get_filename())
            window = wait_for(lambda: self.session.json('activewindow').get('address'), 20,
                              f'{launcher.get_name()} did not open a window')
            self.window = window
            self.launcher = launcher.get_name()
        else:
            raise ValueError('Unknown application')
        wait_for(lambda: self.focused(), 20, 'Application did not open')
        time.sleep(2 if app == 'Browser' else .65)
        threading.Thread(target=self.frames, daemon=True).start()
        if self.office:
            return wait_for(self.office_ready, 28, f'{app} did not display the document')
        return self.observe()

    def office_ready(self):
        state = self.observe()
        marker = 'Sheet' if self.app == 'Calc' else 'Edit'
        return state if (state['focused'] and self.office.name in state['title']
                         and marker in state['screen'] and 'File' in state['screen']) else None

    def focused(self):
        active = self.session.json('activewindow')
        if self.app == 'Desktop':
            return active if active.get('address') == self.window else None
        expected = {'Writer': 'libreoffice-writer', 'Files': 'folio', 'Calc': 'libreoffice-calc', 'Browser': 'chromium-browser'}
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
        if self.app == 'Writer':
            state.update(document=self.office.name, paragraphs=read_document(self.office))
        if self.app == 'Calc':
            state.update(sheet=self.office.name, rows=read_sheet(self.office))
        screenshot = self.run('grim', '-t', 'png', '-')
        options = ['tsv'] if self.app == 'Desktop' else []
        ocr = subprocess.run(['tesseract', 'stdin', 'stdout', '--psm', '11', *options], env=self.env,
                             input=screenshot, capture_output=True, timeout=12, check=True)
        if self.app == 'Desktop':
            state['launcher'] = self.launcher
            width, height = struct.unpack('>II', screenshot[16:24])
            self.words = {}
            for line in ocr.stdout.decode(errors='replace').splitlines()[1:]:
                fields = line.split('\t', 11)
                if len(fields) == 12 and fields[11].strip():
                    x, y, w, h = map(int, fields[6:10])
                    center = [(x + w / 2) / width, (y + h / 2) / height]
                    self.words.setdefault(fields[11], []).append(center)
            state['screen'] = ' '.join(self.words)[:2200]
        else:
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

    def paragraph(self, value, index):
        saved = read_document(self.office)
        if len(saved) != index or self.office.name not in self.session.json('activewindow').get('title', ''):
            raise ValueError('The Writer document changed during entry')
        if not value or len(value) > 1200 or not value.isprintable():
            raise ValueError('Use short plain text paragraphs')
        modified = self.office.stat().st_mtime_ns
        # Paste plain text through the private Wayland clipboard to preserve Unicode.
        subprocess.run(['wl-copy', '--type', 'text/plain;charset=utf-8'], env=self.env,
                       input=value.encode(), stdout=subprocess.DEVNULL, check=True, timeout=5)
        self.input({'key': 'ctrl+End'})
        if index:
            self.input({'key': 'Return'})
        if index < 2:
            self.input({'key': 'ctrl+1' if not index else 'ctrl+0'})
        self.input({'key': 'ctrl+v'})
        time.sleep(.2)
        self.input({'key': 'ctrl+s'})
        paragraphs = wait_for(lambda: read_document(self.office)
                              if self.office.stat().st_mtime_ns != modified else None,
                              8, 'Writer did not save the document')
        if paragraphs != saved + [value]:
            raise ValueError('The saved document differs from the requested text. Check Writer.')
        return {'verified': paragraphs[-1]}

    def row(self, values, index):
        modified = self.office.stat().st_mtime_ns
        saved = read_sheet(self.office)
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
        rows = wait_for(lambda: read_sheet(self.office) if self.office.stat().st_mtime_ns != modified else None,
                        6, 'Calc did not save the sheet')
        if len(rows) != index + 1 or rows[-1][:len(values)] != values:
            raise ValueError(f'Expected {values}, read {rows[-1:]}. Check the saved sheet.')
        return {'verified': rows[-1], 'sheet': self.office.name}

    def act(self, a):
        if 'view' in a:
            self.viewing = a['view']
            return {}
        if 'open' in a:
            return self.open(a['open'], a.get('url'), a.get('desktop_id'))
        if 'human' in a:
            self.input(a['human'])
            return {}
        if 'observe' in a:
            return self.observe()
        if not self.focused():
            raise ValueError('An unexpected window has focus')
        if 'capture' in a:
            screen = self.run('grim', '-s', '1', '-t', 'png', '-')
            return {'png': base64.b64encode(screen).decode(), 'size': struct.unpack('>II', screen[16:24])}
        if 'remote' in a:
            for _ in range(a['remote'].get('count', 1)):
                self.input(a['remote'])
            return {}
        if 'sync' in a and self.office:
            if self.office.name not in self.focused().get('title', ''):
                raise ValueError('Return to the original document before continuing.')
            if self.app == 'Calc':
                self.input({'key': 'Return'})
            self.input({'key': 'ctrl+s'})
            time.sleep(.6)
            state = self.observe()
            if self.app == 'Calc' and not contiguous(self.office):
                raise ValueError('Nonadjacent rows found. Review the sheet before continuing.')
            return state
        if 'word' in a and self.app == 'Desktop':
            matches = self.words.get(a['word'], [])
            if len(matches) != 1:
                raise ValueError('The requested label is missing or ambiguous. Join to review.')
            a = {'click': matches[0]}
        if 'folder' in a and self.app == 'Files':
            return self.files(a.get('file', ''), a['folder'])
        if 'paragraph' in a and self.app == 'Writer':
            return self.paragraph(a['paragraph'], a['index'])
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
        # A disposable compositor exits without LibreOffice's normal shutdown dialog.
        if computer.office:
            lock = ROOT / ('.~lock.' + computer.office.name + '#')
            if lock.is_file() and not lock.is_symlink() and lock.read_bytes().endswith(
                    b'file:///out/home/.config/libreoffice/4;'):
                lock.unlink()
        computer.driver.stop()
