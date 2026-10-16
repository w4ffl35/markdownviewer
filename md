#!/usr/bin/env python3
"""md - pretty terminal markdown viewer (stdlib only).

Usage:
    md <file.md> [--plain] [--width N] [--no-pager]
    md --html [OUT] <file.md>
    cat file.md | md
"""
from __future__ import annotations

import argparse
import html
import os
import pydoc
import re
import shutil
import sys
import textwrap

_RESET = "\x1b[0m"
_BOLD = "\x1b[1m"
_DIM = "\x1b[2m"
_HEADING = "\x1b[1;36m"


def _inline(text: str, ansi: bool) -> str:
    """Render inline markdown (links, emphasis, code)."""
    text = re.sub(r"!\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    if ansi:
        text = re.sub(r"(\*\*|__)(.*?)\1",
                      lambda m: f"{_BOLD}{m.group(2)}{_RESET}",
                      text, flags=re.S)
        text = re.sub(r"`([^`]+)`",
                      lambda m: f"{_DIM}{m.group(1)}{_RESET}", text)
    else:
        text = re.sub(r"(\*\*|__)(.*?)\1", r"\2", text, flags=re.S)
        text = re.sub(r"(\*|_)([^*_]+)\1", r"\2", text)
        text = re.sub(r"`([^`]*)`", r"\1", text)
    return text


def render_text(text: str, width: int, ansi: bool) -> str:
    """Render markdown as wrapped plain text, ANSI when asked."""
    out: list[str] = []
    in_fence = False
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("```"):
            in_fence = not in_fence
            continue
        if in_fence:
            out.append(f"{_DIM}{line}{_RESET}" if ansi else line)
            continue
        heading = re.match(r"^(#{1,6})\s+(.*)", line)
        if heading:
            title = _inline(heading.group(2).strip(), ansi)
            plain = re.sub(r"\x1b\[[0-9;]*m", "", title)
            rule = "=" if len(heading.group(1)) == 1 else "-"
            out.append(f"{_HEADING}{title}{_RESET}" if ansi else title)
            out.append(rule * min(len(plain), width))
            continue
        if re.match(r"^---+\s*$", line):
            out.append("─" * width)
            continue
        if not stripped:
            out.append("")
            continue
        bullet = re.match(r"^(\s*(?:[-*+]|\d+\.)\s+)(.*)", line)
        if bullet:
            marker, rest = bullet.group(1), _inline(bullet.group(2), ansi)
            wrapped = textwrap.wrap(rest, width - len(marker)) or [""]
            out.append(marker + wrapped[0])
            out.extend(" " * len(marker) + item for item in wrapped[1:])
            continue
        quote = re.match(r"^(>\s*)+(.*)", line)
        if quote:
            body = _inline(quote.group(2), ansi)
            out.extend("│ " + item for item in
                       textwrap.wrap(body, width - 2) or [""])
            continue
        out.extend(textwrap.wrap(_inline(line, ansi), width) or [""])
    return "\n".join(out).rstrip() + "\n"


def _inline_html(text: str) -> str:
    """Render inline markdown as HTML."""
    text = html.escape(text, quote=False)
    text = re.sub(r"`([^`]+)`", lambda m: f"<code>{m.group(1)}</code>",
                  text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"\*(.+?)\*", r"<em>\1</em>", text)
    text = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)",
                  r'<img alt="\1" src="\2">', text)
    return re.sub(r"\[([^\]]+)\]\(([^)]+)\)",
                  r'<a href="\2">\1</a>', text)


def export_html(text: str) -> str:
    """Convert markdown to a standalone HTML page (common cases)."""
    body: list[str] = []
    in_fence = False
    fence: list[str] = []
    open_list: str | None = None

    def close_list() -> None:
        nonlocal open_list
        if open_list:
            body.append(f"</{open_list}>")
            open_list = None

    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("```"):
            if in_fence:
                code = "\n".join(html.escape(item) for item in fence)
                body.append(f"<pre><code>{code}</code></pre>")
                fence = []
            else:
                close_list()
            in_fence = not in_fence
            continue
        if in_fence:
            fence.append(line)
            continue
        heading = re.match(r"^(#{1,6})\s+(.*)", line)
        if heading:
            close_list()
            level = len(heading.group(1))
            body.append(f"<h{level}>{_inline_html(heading.group(2))}</h{level}>")
            continue
        if re.match(r"^---+\s*$", line):
            close_list()
            body.append("<hr>")
            continue
        if line.lstrip().startswith(">"):
            close_list()
            quote = re.sub(r"^(>\s*)+", "", line)
            body.append(f"<blockquote>{_inline_html(quote)}</blockquote>")
            continue
        item = re.match(r"^\s*([-*+]|\d+\.)\s+(.*)", line)
        if item:
            kind = "ol" if re.match(r"\d", item.group(1)) else "ul"
            if open_list != kind:
                close_list()
                body.append(f"<{kind}>")
                open_list = kind
            body.append(f"<li>{_inline_html(item.group(2))}</li>")
            continue
        close_list()
        if stripped:
            body.append(f"<p>{_inline_html(line.strip())}</p>")
    close_list()
    return (
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<style>body{max-width:45em;margin:2em auto;font:sans-serif;"
        "line-height:1.6}pre{background:#eee;padding:1em;overflow:auto}"
        "</style></head><body>" + "\n".join(body) + "</body></html>"
    )


def read_source(path: str | None) -> tuple[str, str]:
    """Return (label, text) from a file or stdin."""
    if path is None or path == "-":
        return ("<stdin>", sys.stdin.read())
    if not os.path.exists(path):
        raise FileNotFoundError(f"no such file: {path}")
    if not os.path.isfile(path):
        raise IsADirectoryError(f"not a file: {path}")
    with open(path, encoding="utf-8") as handle:
        return (path, handle.read())


def build_parser() -> argparse.ArgumentParser:
    """Build the CLI parser."""
    parser = argparse.ArgumentParser(
        prog="md", description="Pretty markdown viewer (stdlib only)")
    parser.add_argument("file", nargs="?", help="markdown file (- = stdin)")
    parser.add_argument("--plain", action="store_true",
                        help="plain text, no ANSI")
    parser.add_argument("--width", type=int, default=0,
                        help="wrap width (0 = auto)")
    parser.add_argument("--no-pager", action="store_true",
                        help="never page output")
    parser.add_argument("--html", nargs="?", const="-", metavar="OUT",
                        help="export HTML to OUT (default: stdout)")
    return parser


def main(argv: list[str] | None = None) -> int:
    """Run the viewer."""
    args = build_parser().parse_args(argv)
    try:
        label, text = read_source(args.file)
    except (FileNotFoundError, IsADirectoryError) as exc:
        print(f"md: {exc}", file=sys.stderr)
        return 1
    except UnicodeDecodeError:
        print(f"md: cannot read (binary?): {args.file}", file=sys.stderr)
        return 1
    if not text.strip():
        print(f"md: empty file: {label}", file=sys.stderr)
        return 1
    if args.html is not None:
        page = export_html(text)
        if args.html == "-":
            sys.stdout.write(page)
        else:
            with open(args.html, "w", encoding="utf-8") as handle:
                handle.write(page)
            print(f"wrote {args.html}")
        return 0
    width = args.width or shutil.get_terminal_size().columns
    ansi = sys.stdout.isatty() and not args.plain
    rendered = render_text(text, width, ansi)
    if ansi and not args.no_pager:
        rendered = f"{label}\n{'─' * min(len(label), width)}\n" + rendered
        if rendered.count("\n") > shutil.get_terminal_size().lines - 2:
            pydoc.pager(rendered)
            return 0
    sys.stdout.write(rendered)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
