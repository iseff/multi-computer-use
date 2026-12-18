"""Exercise three real desktop applications. Pass --online to include the live route page."""
import json
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

runtime = Path(__file__).resolve().parents[1] / 'runtime'
sys.path.insert(0, str(runtime))
import relay


def exercise(app):
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp) / 'work'
        work.mkdir()
        args = [runtime / 'sandbox', work]
        url = 'https://www.flightsfrom.com/DTW-BOS'
        if app == 'Browser':
            proxy = relay.start(tmp + '/socket', [url])
            args.append(tmp + '/socket')
        if app == 'Files':
            (work / 'ticket.txt').write_text('sample')
        with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL) as proc:
            frames = 0

            def action(**params):
                nonlocal frames
                proc.stdin.write((json.dumps(dict(params, serial=1)) + '\n').encode())
                proc.stdin.flush()
                for raw in proc.stdout:
                    if not raw.startswith(b'{'):
                        continue
                    event = json.loads(raw)
                    if 'frame' in event:
                        frames += 1
                    assert 'error' not in event and 'failure' not in event, event
                    if 'result' in event:
                        return event['result']
                raise AssertionError('Unexpected desktop exit')

            try:
                start = time.monotonic()
                state = action(open=app, url=url)
                assert state['focused'] and state['screen'], state
                if app == 'Calc':
                    rows = [['Item', 'Price'], ['Train', '120'], ['Hotel', '300']]
                    for i, row in enumerate(rows):
                        assert action(row=row, index=i)['verified'] == row
                    assert action(observe=True)['rows'] == rows
                    # Exercise the same driver commands sent from the joined window.
                    action(human={'click': [.45, .45]})
                    for key in ['ctrl+Home', 'Down', 'Down', 'Down']:
                        action(human={'key': key})
                    action(human={'text': 'Human'})
                    action(human={'key': 'Return'})
                    action(human={'key': 'ctrl+s'})
                    time.sleep(.6)
                    assert action(observe=True)['rows'][-1][0] == 'Human'
                elif app == 'Files':
                    assert state['files'] == ['ticket.txt']
                    action(file='ticket.txt', folder='Travel')
                    assert (work / 'Travel/ticket.txt').read_text() == 'sample'
                    assert not (work / 'ticket.txt').exists()
                else:
                    time.sleep(2)
                    page = action(read=True)['page']
                    assert 'Detroit' in page and 'Boston' in page
                    assert proxy.allowed == {'www.flightsfrom.com'}
                assert frames > 0
                print(f'{app} verified with {frames} frames', flush=True)
                return start, time.monotonic()
            finally:
                proc.kill()


with ThreadPoolExecutor(max_workers=3) as pool:
    apps = ['Files', 'Calc']
    if '--online' in sys.argv:
        apps.append('Browser')
    spans = list(pool.map(exercise, apps))
    assert max(s for s, _ in spans) < min(e for _, e in spans)
