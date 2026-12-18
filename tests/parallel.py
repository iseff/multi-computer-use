"""Measure overlapping Cua input across independent desktops without a model."""
import json
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Barrier

runner = Path(__file__).resolve().parents[1] / 'runtime/sandbox'
texts = [f"Workspace {n} " * 9 + "end." for n in range(1, 4)]
start = Barrier(len(texts), timeout=35)


def verify(text):
    with subprocess.Popen([runner], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as worker:
        try:
            first = last = None
            for raw in worker.stdout:
                if not raw.startswith('{'):
                    continue
                event = json.loads(raw)
                assert 'error' not in event, event
                if event.get('ready'):
                    start.wait()
                    print(json.dumps(dict(text=text)), file=worker.stdin, flush=True)
                elif 'preview' in event:
                    assert text.startswith(event['preview'])
                    last = time.monotonic()
                    first = first or last
                else:
                    assert event['line'] == text
                    assert first and last
                    return first, last
            raise AssertionError('Sandbox ended before delivery')
        finally:
            worker.kill()


with ThreadPoolExecutor(max_workers=len(texts)) as pool:
    measurements = list(pool.map(verify, texts))
overlap = min(end for _, end in measurements) - max(begin for begin, _ in measurements)
assert overlap > 0, 'Input streams were serialized'
print(json.dumps({'verified_desktops': len(measurements), 'overlap_seconds': round(overlap, 3)}))
