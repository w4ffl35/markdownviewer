# markdownviewer

[![Python >=3.11](https://img.shields.io/badge/python-%3E%3D3.11-blue)](pyproject.toml)
[![Zero dependencies](https://img.shields.io/badge/dependencies-zero-brightgreen)](pyproject.toml)
[![Release](https://img.shields.io/github/v/release/w4ffl35/markdownviewer?sort=semver)](https://github.com/w4ffl35/markdownviewer/releases)
[![License: BSD-3-Clause](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

BSD-3-Clause, Copyright (c) 2026 Capsize LLC — see [LICENSE](LICENSE).

Pretty terminal markdown viewer: `md <file>` prints a nicely formatted view
in the terminal (stdlib-only, with pager) — tables, syntax highlighting,
HTML export, no browser needed and no third-party packages.

## Install

```sh
ln -sf "$PWD/md" ~/.local/bin/md # symlink: stays in sync with the repo
```

Requires only Python 3.11+ — no third-party packages. The MCP
server needs the `mcp` SDK (`python -m pip install ".[mcp]"`).

## Use

```sh
md README.md                 # pretty view with pager
md .                         # browse directory: arrow keys, Enter opens, q quits
md --plain README.md         # plain text (pipes, agents)
md --html out.html README.md # standalone HTML page
cat file.md | md             # stdin works too
```

In the directory browser, opening a document and quitting its pager
returns to the same menu position.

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
