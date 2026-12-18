"""Measure simultaneous Cua input in two applications without sending a model prompt."""
import json
import subprocess
import sys
import time
from pathlib import Path

runner = Path(__file__).resolve().parents[1] / 'runtime/sandbox'
texts = {'alpha': "A " * 48 + "end.", 'beta': "B " * 48 + "end."}
with subprocess.Popen([runner], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                      stderr=sys.stderr) as worker:
    try:
        first, last, done = {}, {}, set()
        for raw in worker.stdout:
            if not raw.startswith('{'):
                continue
            event = json.loads(raw)
            assert 'error' not in event, event
            if event.get('ready'):
                for lane, text in texts.items():
                    print(json.dumps(dict(lane=lane, text=text)), file=worker.stdin, flush=True)
                continue
            name = event['lane']
            if 'preview' in event:
                assert texts[name].startswith(event['preview'])
                first.setdefault(name, time.monotonic())
                last[name] = time.monotonic()
            else:
                assert event['line'] == texts[name]
                done.add(name)
                if len(done) == 2:
                    break
        assert done == set(texts)
        overlap = min(last.values()) - max(first.values())
        assert overlap > 0, 'Input streams were serialized'
        print(json.dumps({'verified': sorted(done), 'overlap_seconds': round(overlap, 3)}))
    finally:
        worker.kill()
