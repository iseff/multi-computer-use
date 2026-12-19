"""Verify push-to-talk without opening the real microphone or dictation service."""
import os
from pathlib import Path
import subprocess
import tempfile
import time

script = Path(__file__).resolve().parents[1] / 'runtime/voice.py'
with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    recorder = root / 'pw-record'
    recorder.write_text("""#!/usr/bin/python
import signal, sys
from pathlib import Path
signal.signal(signal.SIGINT, lambda *args: sys.exit(0))
Path(sys.argv[-1]).write_text('simulated')
Path('ready').touch()
signal.pause()
""")
    transcribe = root / 'superwhisper'
    transcribe.write_text("""#!/usr/bin/python
import sys
from pathlib import Path
assert sys.argv[1] == 'transcribe' and len(sys.argv) == 3
assert Path(sys.argv[2]).read_text() == 'simulated'
print('Tell Research to check the date.')
""")
    for binary in [recorder, transcribe]:
        binary.chmod(0o700)
    for command in ['submit', 'cancel']:
        (root / 'ready').unlink(missing_ok=True)
        with subprocess.Popen([script], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              cwd=root, env=dict(os.environ, PATH=folder, TMPDIR=folder)) as process:
            for _ in range(150):
                if (root / 'ready').exists():
                    break
                time.sleep(.02)
            assert (root / 'ready').exists()
            output, _ = process.communicate(command + '\n', timeout=6)
            assert process.returncode == 0
            assert output == ('transcribing\nTell Research to check the date.\n' if command == 'submit' else '')
            assert not list(root.glob('deskchoir-voice-*'))
print('Push-to-talk submission, cancellation and temporary audio cleanup verified.')
