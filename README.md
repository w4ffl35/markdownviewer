# markdownviewer

BSD-3-Clause, Copyright (c) 2026 Capsize LLC — see [LICENSE](LICENSE).

Pretty markdown viewer: `md <file>` prints a nicely formatted view
in the terminal (rich-powered, with pager). No browser needed.

## Install

```sh
cp md ~/.local/bin/md && chmod +x ~/.local/bin/md
```

Requires only Python 3.11+ — no third-party packages. The MCP
server needs the `mcp` SDK (`python -m pip install ".[mcp]"`).

## Use

```sh
md README.md                 # pretty view with pager
md --plain README.md         # plain text (pipes, agents)
md --html out.html README.md # standalone HTML page
cat file.md | md             # stdin works too
```

## MCP server (agents)

`markdown_mcp.py` exposes the viewer as a `view_markdown` tool over
stdio, mirroring `packages/uwuchat-mcp/uwuchat_mcp.py`:

```sh
python -m pip install ".[mcp]"
markdown-mcp
```

```json
{ "mcpServers": { "markdown": { "command": "markdown-mcp" } } }
```

Set `MD_BIN` to override the `md` binary location.

## UwUChat agent tool

The agent also has a native `view_markdown` tool (no MCP hop):
`server/src/airunner_engine/llm/tools/markdown_tools.py` in the
airunner tree, registered under the FILE category. Ask the agent to
"view <file>" and it renders any `.md` file as readable text.
