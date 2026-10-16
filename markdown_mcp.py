"""MCP server exposing the md markdown viewer to agents."""
from __future__ import annotations

import functools
import os
import shutil
import subprocess
from collections.abc import Callable
from typing import Any

from mcp.server.fastmcp import FastMCP
from mcp.server.fastmcp.exceptions import ToolError
from mcp.types import ToolAnnotations

SERVER = FastMCP("markdown-viewer")

MD_BIN = os.environ.get("MD_BIN") or shutil.which("md") or "md"


def _tool_errors(func: Callable[..., Any]) -> Callable[..., Any]:
    """Report viewer failures as MCP tool errors, never tracebacks."""

    @functools.wraps(func)
    def _run(*args: Any, **kwargs: Any) -> Any:
        try:
            return func(*args, **kwargs)
        except (OSError, ValueError) as error:
            raise ToolError(str(error)) from error

    return _run


@SERVER.tool(annotations=ToolAnnotations(readOnlyHint=True))
@_tool_errors
def view_markdown(path: str, max_chars: int = 20000) -> str:
    """Render a markdown file as readable plain text.

    Uses the md binary (MD_BIN env override). Output is truncated
    to max_chars (1-100000) with a marker.
    """
    if not path or not isinstance(path, str):
        raise ValueError("Provide a file path to view")
    if not 1 <= max_chars <= 100000:
        raise ValueError("Use max_chars between 1 and 100000")
    if not os.path.isfile(path):
        raise ValueError(f"No such file: {path}")
    try:
        rendered = subprocess.run(
            [MD_BIN, "--plain", "--no-pager", path],
            capture_output=True,
            text=True,
            timeout=30,
            check=True,
        ).stdout
    except FileNotFoundError as error:
        raise ValueError(f"md binary not found: {MD_BIN}") from error
    except subprocess.CalledProcessError as error:
        detail = (error.stderr or error.stdout or "").strip()
        raise ValueError(f"md failed for {path}: {detail}") from error
    if len(rendered) > max_chars:
        rendered = rendered[:max_chars] + "\n…[truncated]"
    return rendered


def main() -> None:
    """Run the MCP server over stdio."""
    SERVER.run(transport="stdio")


if __name__ == "__main__":
    main()
