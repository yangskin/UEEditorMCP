"""Project binding and host action dispatch contracts. No running editor required."""
import os
from pathlib import Path
import sys
from unittest import TestCase, main
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'Python'))
from ue_editor_mcp import server_unified as server
from ue_editor_mcp.connection import CommandResult
from ue_editor_mcp.registry import ActionDef, ActionRegistry


class BoundServerTests(TestCase):
    def test_actor_reflection_is_discoverable_from_both_interfaces(self):
        from ue_editor_mcp.tools.editor import get_tools
        unified = server._handle_tool('ue_actions_schema', {'action_id':'editor.get_actor_properties'})['input_schema']
        legacy = next(tool.inputSchema for tool in get_tools() if tool.name == 'get_actor_properties')
        self.assertEqual(unified, legacy)
        self.assertEqual(unified['required'], ['name'])
        self.assertEqual({k:v['type'] for k,v in unified['properties'].items()},
                         {'name':'string', 'detailed':'boolean', 'editable_only':'boolean', 'category':'string'})

    def test_host_workflow_is_discoverable_without_a_running_editor(self):
        registry = ActionRegistry()
        definition = ActionDef('project.verify','project_verify',('project',),'Verify the project.',{'type':'object'})
        with patch.object(server, 'get_registry', return_value=registry), patch.dict(server._host_handlers,clear=True), \
                patch.object(server, 'get_connection', side_effect=AssertionError('unexpected editor connection')):
            server.register_host_action(definition,lambda params: {'success':True,'value':params['value']})
            self.assertEqual(server._handle_tool('ue_actions_schema',{'action_id':definition.id})['id'],definition.id)
            result = server._handle_tool('ue_actions_run',{'action_id':definition.id,'params':{'value':17}})
            self.assertEqual(result,{'success':True,'value':17})
            batch = server._handle_tool('ue_batch',{'actions':[{'action_id':definition.id}]})
            self.assertEqual(batch['error'],'host_action_requires_single_call')

    def test_bound_dispatch_refuses_another_project(self):
        conn = Mock(is_connected=True)
        conn.send_command.return_value = CommandResult(True,{'project_file':str(Path('other.uproject').resolve())})
        with patch.object(server,'get_connection',return_value=conn), patch.dict(os.environ,UE_MCP_PROJECT='desired.uproject'):
            result = server._send_command('set_actor_transform',{'location':[0,0,0]})
        self.assertEqual(result['error'],'project_mismatch')
        conn.send_command.assert_called_once_with('get_project_identity')

    def test_same_connection_checks_the_expected_project_inside_the_editor_command(self):
        project = str(Path('desired.uproject').resolve())
        conn = Mock(is_connected=True)
        conn.send_command.side_effect = [CommandResult(True,{'project_file':project}),CommandResult(True,{})]
        with patch.object(server,'get_connection',return_value=conn), patch.dict(os.environ,UE_MCP_PROJECT=project):
            self.assertTrue(server._send_command('get_actors',{})['success'])
        conn.send_command.assert_called_with('get_actors',{'_expected_project':project})


if __name__ == '__main__':
    main()
