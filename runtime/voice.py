#!/usr/bin/python
"""Record until the second press, EOF or a 45 second timeout."""
import select
import signal
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix='deskchoir-voice-') as temp:
    path = temp + '/command.wav'
    recorder = subprocess.Popen(['pw-record', '--rate=16000', '--channels=1', path],
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    try:
        ready, _, _ = select.select([sys.stdin], [], [], 45)
        submit = not ready or sys.stdin.readline().strip() == 'submit'
    finally:
        recorder.send_signal(signal.SIGINT)
        try:
            recorder.wait(timeout=3)
        except subprocess.TimeoutExpired:
            recorder.kill()
            recorder.wait()
    if submit:
        print('transcribing', flush=True)
        subprocess.run(['superwhisper', 'transcribe', path], stdin=subprocess.DEVNULL,
                       check=True, timeout=90)
