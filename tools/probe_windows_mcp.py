"""Connect to the installed Windows-MCP over stdio; never send shell commands."""
import argparse
import asyncio
import base64
import json
from pathlib import Path

async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--server', type=Path,
                        default=Path.home() / '.codex/mcp/windows-mcp-venv/Scripts/windows-mcp.exe')
    parser.add_argument('--tool')
    parser.add_argument('--arguments', default='{}')
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    try:
        arguments = json.loads(args.arguments)
    except json.JSONDecodeError as error:
        parser.error(f'Invalid --arguments JSON: {error}')
    if not isinstance(arguments, dict):
        parser.error('--arguments must be a JSON object')
    if not args.server.is_file():
        parser.error(f'Windows-MCP executable not found: {args.server}')
    try:
        from fastmcp import Client
    except ModuleNotFoundError as error:
        if error.name != 'fastmcp':
            raise
        parser.error('This probe requires fastmcp in the Python environment')
    config = {'mcpServers': {'windows-mcp': {
        'command': str(args.server.resolve()),
        'args': ['serve', '--tools', 'Screenshot,Snapshot,App,Click,Type,Shortcut,Scroll,Drag,Move,Wait,DisplayInventory,ControlStatus'],
        'env': {'ANONYMIZED_TELEMETRY': 'false', 'PYTHONIOENCODING': 'utf-8'},
    }}}
    async with Client(config, timeout=45) as client:
        if not args.tool:
            print(json.dumps([{'name': t.name, 'schema': t.input_schema}
                              for t in await client.list_tools()], ensure_ascii=False))
            return
        result = await client.call_tool(args.tool, arguments)
        for content in result.content:
            if content.type == 'text':
                print(content.text)
            elif content.type == 'image' and args.output:
                args.output.parent.mkdir(parents=True, exist_ok=True)
                args.output.write_bytes(base64.b64decode(content.data))
                print(f'Screenshot saved: {args.output.resolve()}')


if __name__ == '__main__':
    asyncio.run(main())
