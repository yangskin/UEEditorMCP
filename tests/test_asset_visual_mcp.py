"""Exercise asset actions through UEEditorMCP stdio against an isolated project."""
import argparse
import asyncio
import json
import hashlib
import os
import sys
import time
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument('--project', required=True)
parser.add_argument('--fbx', required=True)
parser.add_argument('--custom-png', required=True)
parser.add_argument('--output-dir', required=True)
parser.add_argument('--operation-id', required=True)
parser.add_argument('--asset-name', default='SM_Deck')
parser.add_argument('--server-command', default=sys.executable,
                    help='MCP server executable (default: current Python)')
parser.add_argument('--server-arg', action='append', default=None,
                    help='Server argument; repeat for each argument (default: -m ue_editor_mcp.server_unified)')
options = parser.parse_args()
project = Path(options.project).resolve()
out = Path(options.output_dir).resolve()
out.mkdir(parents=True, exist_ok=True)
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

env = dict(os.environ)
env['UE_MCP_PROJECT'] = str(project)
params = StdioServerParameters(command=options.server_command,
                               args=options.server_arg or ['-m', 'ue_editor_mcp.server_unified'], env=env)


async def main():
    async with stdio_client(params) as (read, write):
        async with ClientSession(read, write) as session:
            await session.initialize()
            async def call(action, arguments):
                response = await session.call_tool('ue_actions_run', {'action_id':action, 'params':arguments})
                if response.isError:
                    raise RuntimeError(str(response))
                data = json.loads('\n'.join(block.text for block in response.content if block.type == 'text'))
                return data
            identity = await call('editor.get_project_identity', {})
            assert identity['success'] and Path(identity['project_file']).resolve() == project, identity
            asset = '/Game/VisualQA/' + options.asset_name
            request = {'input_file':str(Path(options.fbx).resolve()), 'destination':'/Game/VisualQA', 'name':options.asset_name,
                       'operation_id':options.operation_id, '_evidence_id':options.operation_id}
            started = await call('editor.import_static_mesh', request)
            assert started['success'] and started['status'] in ('pending', 'completed'), started
            retry = await call('editor.import_static_mesh', request)
            assert retry['success'] and retry['operation_id'].lower() == options.operation_id.lower(), retry
            conflict = await call('editor.import_static_mesh', {**request, 'name':'Different'})
            assert not conflict['success'] and conflict.get('error_type') == 'operation_conflict', conflict
            deadline = time.monotonic() + 240
            while True:
                state = await call('editor.get_asset_import_status', {'operation_id':options.operation_id})
                assert state['success'], state
                if state['status'] != 'pending':
                    break
                if time.monotonic() > deadline:
                    raise TimeoutError('Import remains pending; retain the same operation_id and check later')
                await asyncio.sleep(1)
            assert state['status'] == 'completed' and state['triangles'] > 0, state
            duplicate = await call('editor.import_static_mesh', {k:v for k,v in request.items() if k != 'operation_id'})
            assert not duplicate['success'] and duplicate.get('error_type') == 'asset_exists', duplicate
            rendered = await call('editor.render_asset_preview', {'asset_path':asset,'output_file':str(out/'rendered.png'),'size':256,'_evidence_id':options.operation_id})
            assert rendered['success'] and rendered['width'] == 256 and rendered['height'] == 256, rendered
            custom = await call('editor.set_asset_thumbnail', {'asset_path':asset,'input_file':str(Path(options.custom_png).resolve()),'_evidence_id':options.operation_id})
            assert custom['success'] and custom['saved'], custom
            exported = await call('editor.export_asset_thumbnail', {'asset_path':asset,'output_file':str(out/'saved.png'),'_evidence_id':options.operation_id})
            assert exported['success'] and exported['width'] == 64 and exported['height'] == 64, exported
            missing = await call('editor.export_asset_thumbnail', {'asset_path':'/Game/VisualQA/Missing','output_file':str(out/'missing.png')})
            assert not missing['success'] and missing.get('error_type') == 'asset_not_found', missing
            before = hashlib.sha256((out/'saved.png').read_bytes()).hexdigest()
            occupied = await call('editor.export_asset_thumbnail', {'asset_path':asset,'output_file':str(out/'saved.png')})
            assert not occupied['success'] and occupied.get('error_type') == 'output_exists', occupied
            assert hashlib.sha256((out/'saved.png').read_bytes()).hexdigest() == before
            bad_suffix = await call('editor.export_asset_thumbnail', {'asset_path':asset,'output_file':str(out/'not-a-png.txt')})
            assert not bad_suffix['success'] and bad_suffix.get('error_type') == 'invalid_request', bad_suffix
            bad_target = await call('editor.import_static_mesh', {**request,'destination':'/Game/../Invalid','operation_id':'f'*32})
            assert not bad_target['success'] and bad_target.get('error_type') == 'invalid_request', bad_target
            report = {'status':'passed','identity':identity,'import':state,'duplicate':duplicate,'render':rendered,'set':custom,'export':exported,'missing':missing}
            (out/'asset-mcp-results.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
            print('ASSET_MCP_TEST_OK')

asyncio.run(main())
