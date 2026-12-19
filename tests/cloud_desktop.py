"""Real Writer, simulated OpenAI responses, no credentials or provider traffic."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from zipfile import ZipFile

runtime = Path(__file__).resolve().parents[1] / 'runtime'
fixture = """
import io, sys, json
from unittest.mock import patch
sys.path.insert(0, sys.argv.pop(1))
import agent, cloud

def message(text):
    return {'output': [{'type': 'message', 'content': [{'text': text}]}]}

def call(action):
    return {'output': [{'type': 'computer_call', 'actions': [action]}]}

responses = iter([message('libreoffice-writer.desktop'), call({'type':'type', 'text':'ApprovedText'}),
                  call({'type':'keypress', 'keys':['CTRL','S']}), message('Complete')])

class Fixture:
    def open(self, req, timeout):
        data = json.loads(req.data)
        if 'tools' in data:
            assert data['input'][0]['content'][1]['image_url'].startswith('data:image/png;base64,iVBOR')
        else:
            assert 'libreoffice-writer.desktop' in data['input'][0]['content'][0]['text']
        return io.BytesIO(json.dumps(next(responses)).encode())

with patch.object(cloud, 'credential', return_value='fixture'), \\
        patch.object(cloud.urllib.request, 'build_opener', return_value=Fixture()):
    agent.main()
"""
with tempfile.TemporaryDirectory() as work, subprocess.Popen(
        [sys.executable, '-u', '-c', fixture, str(runtime), work], text=True,
        stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
    def send(**job):
        print(json.dumps(job), file=process.stdin, flush=True)

    send(task='Write and save ApprovedText', provider='OpenAI', budget=40)
    approvals = []
    for line in process.stdout:
        event = json.loads(line)
        assert 'problem' not in event, event
        if 'approval' in event:
            approvals.append(event['approval'])
            send(confirm=True, id=event['id'])
        if 'done' in event:
            assert event['done'].endswith('Complete')
            break
    else:
        raise AssertionError('No report')
    assert approvals == ['OpenAI · Type "ApprovedText"', 'OpenAI · Press ctrl+s'], approvals
    with ZipFile(Path(work) / 'Document-1.odt') as doc:
        assert b'ApprovedText' in doc.read('content.xml')
    print('Verified two approved simulated provider actions in a real Writer document.')
    process.stdin.close()
    process.stdout.read()
    assert process.wait(timeout=5) == 0
