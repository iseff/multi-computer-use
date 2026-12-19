"""Provider protocol fixtures. Never send requests or use real credentials."""
import io
import json
import sys
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch, Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'runtime'))
import agent
import cloud


class CloudTests(unittest.TestCase):
    def test_wire_formats_and_request_limit(self):
        fixtures = [
            ('OpenAI', 'computer', {'output': [{'type': 'computer_call', 'actions': [
                {'type': 'click', 'button': 'left', 'x': 100, 'y': 100}]}]}),
            ('Gemini', 'computer_use', {'steps': [{'type': 'function_call', 'name': 'click',
                'arguments': {'x': 500, 'y': 250}}]}),
            ('Anthropic', 'computer_toolset_20260801', {'content': [{'type': 'tool_use',
                'name': 'left_click', 'input': {'coordinate': [100, 100]}}]}),
        ]
        for name, tool, response in fixtures:
            with self.subTest(provider=name), patch.object(cloud, 'credential', return_value='FAKE_KEY'), \
                    patch.object(cloud.urllib.request, 'build_opener') as client:
                provider = cloud.Cloud(name, 20)
                client.return_value.open.side_effect = [io.BytesIO(json.dumps(response).encode()) for _ in range(2)]
                for _ in range(2):
                    proposal = provider.request('Inspect', 'fake_png')
                    self.assertEqual(cloud.translate(name, proposal, 200, 400),
                                     {'click': [.5, .25], 'count': 1})
                wire = client.return_value.open.call_args.args[0]
                self.assertNotIn('FAKE_KEY', str(wire.data) + wire.full_url)
                self.assertIn('fake_png', str(wire.data))
                self.assertEqual(json.loads(wire.data)['tools'][0]['type'], tool)
                with self.assertRaisesRegex(ValueError, 'limit'):
                    provider.request('Inspect')
                self.assertEqual(client.return_value.open.call_count, 2)

    def test_choose_only_from_catalog(self):
        for name, response in [('OpenAI', {'output': [{'type': 'message', 'content': [{'text': 'x.desktop'}]}]}),
                               ('Gemini', {'steps': [{'type': 'model_output', 'content': [{'text': 'x.desktop'}]}]}),
                               ('Anthropic', {'content': [{'type': 'text', 'text': 'x.desktop'}]})]:
            with patch.object(cloud, 'credential', return_value='test'):
                provider = cloud.Cloud(name, 30)
                provider.request = Mock(return_value=cloud.decode(name, response))
                job = {'task': 'Open X'}
                self.assertEqual(provider.choose(job, {'x.desktop': 'X'}), 'x.desktop')
                with self.assertRaises(ValueError):
                    provider.choose(job, {'y.desktop': 'Y'})

    def test_reject_unsafe_or_unknown(self):
        with self.assertRaises(ValueError):
            cloud.decode('OpenAI', {'output': [{'type': 'computer_call', 'pending_safety_checks': [1]}]})
        for item in [{'type': 'shell'}, {'type': 'click', 'x': -1, 'y': 0},
                     {'type': 'key', 'text': 'bad key'}, {'type': 'type', 'text': 'secret', 'safety_decision': 'block'}]:
            with self.assertRaises(ValueError):
                cloud.translate('OpenAI', item, 200, 400)

    def test_approval_is_single_use_and_stale_on_edit(self):
        for decision in ('allow', 'edit', 'decline', 'steer'):
            worker = agent.Agent(SimpleNamespace(stdin=io.BytesIO()), {'task': 'type'}, [])
            worker.cloud = SimpleNamespace(provider='OpenAI', request=Mock(side_effect=[
                {'type': 'type', 'text': 'hello'}, {'message': 'done'}]), calls=1, limit=4)
            worker.action = Mock(return_value={'size': [800, 600], 'png': 'stub'})

            def react(**event):
                if 'approval' in event:
                    self.assertEqual(worker.action.call_count, 1)
                    worker.control({'confirm': True, 'id': 0})
                    if decision == 'edit':
                        worker.control({'human': {'text': 'mine'}})
                    if decision == 'steer':
                        worker.control({'steer': 'change task'})
                    worker.control({'confirm': decision != 'decline', 'id': event['id']})

            with patch.object(agent, 'emit', react), patch.object(agent.time, 'sleep'):
                if decision in ('edit', 'steer'):
                    with self.assertRaises(agent.Edited):
                        worker.remote()
                else:
                    worker.remote()
                writes = [c.kwargs for c in worker.action.call_args_list if 'remote' in c.kwargs]
                self.assertEqual(writes, [{'remote': {'text': 'hello'}}] if decision == 'allow' else [])


if __name__ == '__main__':
    unittest.main()
