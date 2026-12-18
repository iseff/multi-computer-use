"""Fast controller tests, no model, display or external network required."""
import io
import json
import socket
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
import agent
import relay


class ControllerTests(unittest.TestCase):
    def test_human_input_invalidates_inference(self):
        child = SimpleNamespace(stdin=io.BytesIO())
        worker = agent.Agent(child, {'task': 'Create a folder'}, [])

        def model(*args):
            worker.control({'human': {'key': 'Escape'}})
            return {'action': 'folder', 'folder': 'Travel'}

        with patch.object(agent, 'decide', model), patch.object(agent, 'emit'):
            with self.assertRaises(agent.Edited):
                worker.files({'files': [], 'folders': []})
        self.assertEqual(json.loads(child.stdin.getvalue()), {'human': {'key': 'Escape'}, 'serial': 0})

    def test_browser_only_tunnels_requested_public_hosts(self):
        task = 'Read https://example.org/docs, http://other.org and https://user@bad.org/'
        self.assertEqual(relay.destinations(task), ['https://example.org/docs'])
        with tempfile.TemporaryDirectory() as tmp:
            server = relay.start(tmp + '/socket', ['https://example.org/', 'https://127.0.0.1/'])
            try:
                for target in ['elsewhere.org:443', 'example.org:80', '127.0.0.1:443']:
                    with socket.socket(socket.AF_UNIX) as client:
                        client.settimeout(2)
                        client.connect(tmp + '/socket')
                        client.sendall(f'CONNECT {target} HTTP/1.1\r\n\r\n'.encode())
                        self.assertNotIn(b'200 OK', client.recv(512))
            finally:
                server.shutdown()
                server.server_close()

    def test_launcher_needs_no_extra_click(self):
        worker = agent.Agent(None, {'task': 'Open Example App'}, [])
        with patch.object(worker, 'plan') as plan:
            result = worker.general({'launcher': 'Example App', 'title': 'Untitled'})
            self.assertEqual(result, {'done': 'Opened Example App'})
            plan.assert_not_called()

    def test_generic_input_uses_current_observation(self):
        worker = agent.Agent(None, {'task': 'Show the About panel'}, [])
        observations = [{'focused': True, 'title': 'Example', 'screen': 'Version 2'}]
        plans = [{'action': 'click', 'value': 'About'}, {'action': 'finish', 'value': 'Version 2'}]
        with patch.object(worker, 'plan', side_effect=plans) as plan, patch.object(agent, 'emit'), \
                patch.object(worker, 'action', side_effect=observations) as action:
            result = worker.general({'launcher': 'Example', 'title': 'Example', 'screen': 'About'})
            action.assert_called_once_with(word='About')
            self.assertEqual(plan.call_args.kwargs['desktop'], observations[0])
            self.assertEqual(result['done'], 'Version 2')

    def test_writer_requires_verified_text(self):
        worker = agent.Agent(None, {}, [])
        plan = {'title': 'Hello', 'paragraphs': ['World']}
        with patch.object(worker, 'plan', return_value=plan), patch.object(agent, 'emit'), \
                patch.object(worker, 'action', return_value={'paragraphs': ['Hello']}):
            with self.assertRaisesRegex(ValueError, 'changed'):
                worker.writer({'document': 'Document-1.odt'})

    def test_malformed_sheet_is_rejected_before_typing(self):
        worker = agent.Agent(None, {}, [])
        result = dict(columns=['Item'], records=[['Bus'], ['=1+2']], question='')
        with patch.object(worker, 'plan', return_value=result), patch.object(worker, 'action') as action:
            with self.assertRaises(ValueError):
                worker.calc({'title': 'Calc', 'rows': []})
            action.assert_not_called()


if __name__ == '__main__':
    unittest.main()
