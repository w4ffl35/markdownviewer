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
_STRIKE = "\x1b[9m"
_HEADING = "\x1b[1;36m"
_ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")
_DELIM_CELL_RE = re.compile(r"^:?-{1,}:?$")


def _visible_len(text: str) -> int:
    """Width of text as shown, ignoring ANSI escapes."""
    return len(_ANSI_RE.sub("", text))


def _split_table_row(line: str) -> list[str]:
    """Split a markdown table row on unescaped pipes outside code spans."""
    cells: list[str] = []
    current: list[str] = []
    escaped = False
    in_code = False
    for char in line.strip():
        if escaped:
            current.append(char)
            escaped = False
        elif char == "\\":
            escaped = True
            current.append(char)
        elif char == "`":
            in_code = not in_code
            current.append(char)
        elif char == "|" and not in_code:
            cells.append("".join(current))
            current = []
        else:
            current.append(char)
    cells.append("".join(current))
    stripped = line.strip()
    if stripped.startswith("|") and cells and not cells[0].strip():
        cells.pop(0)
    if (stripped.endswith("|") and not stripped.endswith("\\|")
            and cells and not cells[-1].strip()):
        cells.pop()
    return [cell.strip().replace("\\|", "|") for cell in cells]


def _is_delim_row(cells: list[str]) -> bool:
    """True when every cell looks like ---, :-: or a :--- alignment."""
    return bool(cells) and all(_DELIM_CELL_RE.match(cell) for cell in cells)


def _delim_alignments(cells: list[str]) -> list[str]:
    """Map delimiter cells to left/center/right alignment."""
    aligns: list[str] = []
    for cell in cells:
        left, right = cell.startswith(":"), cell.endswith(":")
        aligns.append("center" if left and right
                      else "right" if right else "left")
    return aligns


def _wrap_ansi(text: str, width: int) -> list[str]:
    """Greedy word wrap that measures visible width, keeping ANSI state."""
    width = max(width, 1)
    words = text.split(" ")
    lines: list[str] = []
    current = ""
    current_len = 0
    active = ""

    def close(line: str) -> str:
        return line + _RESET if active and _ANSI_RE.search(line) else line

    for word in words:
        for code in _ANSI_RE.findall(word + " "):
            active = "" if code == _RESET else code
        plain = _ANSI_RE.sub("", word)
        if not plain:
            current += word + " "
            continue
        if current_len == 0:
            budget = width
        else:
            budget = width - current_len - 1
        if _visible_len(word) <= budget:
            if current_len:
                current += " "
                current_len += 1
            current += word
            current_len += len(plain)
            continue
        if current:
            lines.append(close(current))
            current, current_len = "", 0
            if active:
                current = active
        while len(plain) > width:
            lines.append(close(current + plain[:width]))
            plain = plain[width:]
            current = active if active else ""
        current += plain
        current_len = len(plain)
    lines.append(close(current) if current or not lines else "")
    return [line.strip(" ") if not _ANSI_RE.search(line)
            else line for line in lines]


def _fit_column_widths(natural: list[int], available: int) -> list[int]:
    """Shrink columns proportionally to fit, never below 1."""
    widths = [max(n, 1) for n in natural]
    while sum(widths) > available:
        widest = max(range(len(widths)),
                     key=lambda i: (widths[i], -i))
        if widths[widest] <= 1:
            break
        widths[widest] -= 1
    return widths


def _pad_cell(text: str, width: int, align: str) -> str:
    """Pad rendered cell text to width following its alignment."""
    gap = width - _visible_len(text)
    if align == "right":
        return " " * gap + text
    if align == "center":
        left = gap // 2
        return " " * left + text + " " * (gap - left)
    return text + " " * gap


def render_table(header: list[str], aligns: list[str],
                 rows: list[list[str]], width: int, ansi: bool) -> str:
    """Render a parsed table as a unicode box grid fitting width."""
    count = max(len(header), len(aligns), 1)
    header = (header + [""] * count)[:count]
    aligns = (aligns + ["left"] * count)[:count]
    fixed: list[list[str]] = []
    for row in rows:
        fixed.append((row + [""] * count)[:count])
    rendered = [[_inline(cell, ansi) for cell in header]]
    rendered += [[_inline(cell, ansi) for cell in row] for row in fixed]
    natural = [1] * count
    for row in rendered:
        for index, cell in enumerate(row):
            natural[index] = max(natural[index], _visible_len(cell))
    available = max(width - (3 * count + 1), count)
    widths = _fit_column_widths(natural, available)
    wrapped: list[list[list[str]]] = []
    for row in rendered:
        wrapped.append([_wrap_ansi(cell, widths[index])
                        for index, cell in enumerate(row)])
    top = "┌" + "┬".join("─" * (item + 2) for item in widths) + "┐"
    mid = "├" + "┼".join("─" * (item + 2) for item in widths) + "┤"
    bottom = "└" + "┴".join("─" * (item + 2) for item in widths) + "┘"

    def row_lines(cells: list[list[str]]) -> list[str]:
        height = max(len(item) for item in cells)
        lines = []
        for depth in range(height):
            parts = []
            for index, cell in enumerate(cells):
                chunk = cell[depth] if depth < len(cell) else ""
                parts.append(" " + _pad_cell(chunk, widths[index],
                                             aligns[index]) + " ")
            lines.append("│" + "│".join(parts) + "│")
        return lines

    out = [top]
    head = wrapped[0]
    if ansi:
        head = [[f"{_BOLD}{chunk}{_RESET}" if _visible_len(chunk) else chunk
                 for chunk in cell] for cell in head]
    out.extend(row_lines(head))
    out.append(mid)
    for index, row in enumerate(wrapped[1:]):
        out.extend(row_lines(row))
        if index < len(wrapped[1:]) - 1:
            out.append(mid)
    out.append(bottom)
    return "\n".join(out)


def _parse_table(lines: list[str], start: int) -> tuple[
        list[str], list[str], list[list[str]], int] | None:
    """Parse a GFM table at lines[start]; None when not a table."""
    if "|" not in lines[start] or start + 1 >= len(lines):
        return None
    header = _split_table_row(lines[start])
    delim = _split_table_row(lines[start + 1])
    if not _is_delim_row(delim) or len(header) != len(delim):
        return None
    count = len(header)
    aligns = _delim_alignments(delim)
    rows: list[list[str]] = []
    pos = start + 2
    while pos < len(lines):
        line = lines[pos]
        if not line.strip() or "|" not in line:
            break
        if line.strip().startswith("```"):
            break
        cells = _split_table_row(line)
        if _is_delim_row(cells):
            break
        rows.append(cells)
        pos += 1
    return header, aligns, rows, pos


def _inline(text: str, ansi: bool) -> str:
    """Render inline markdown (links, emphasis, code)."""
    text = re.sub(r"<((?:https?|ftp):[^<>\s]+)>", r"\1", text)
    text = re.sub(r"<([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,})>",
                  r"\1", text)
    text = re.sub(r"!\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    if ansi:
        text = re.sub(r"(\*\*|__)(.*?)\1",
                      lambda m: f"{_BOLD}{m.group(2)}{_RESET}",
                      text, flags=re.S)
        text = re.sub(r"~~(.+?)~~",
                      lambda m: f"{_STRIKE}{m.group(1)}{_RESET}", text)
        text = re.sub(r"`([^`]+)`",
                      lambda m: f"{_DIM}{m.group(1)}{_RESET}", text)
    else:
        text = re.sub(r"(\*\*|__)(.*?)\1", r"\2", text, flags=re.S)
        text = re.sub(r"~~(.*?)~~", r"\1", text)
        text = re.sub(r"(\*|_)([^*_]+)\1", r"\2", text)
        text = re.sub(r"`([^`]*)`", r"\1", text)
    return text


_HL_KW = "\x1b[1;35m"
_HL_STR = "\x1b[32m"
_HL_COM = "\x1b[2m"
_HL_NUM = "\x1b[33m"
_HL_ANSI = {"kw": _HL_KW, "str": _HL_STR, "com": _HL_COM, "num": _HL_NUM}

_HL_CONFIGS = {
    "python": {
        "triple": True, "quotes": "\"'", "block": False,
        "comments": ("#",),
        "keywords": {
            "False", "None", "True", "and", "as", "assert", "async",
            "await", "break", "case", "class", "continue", "def", "del",
            "elif", "else", "except", "finally", "for", "from", "global",
            "if", "import", "in", "is", "lambda", "match", "nonlocal",
            "not", "or", "pass", "raise", "return", "try", "while",
            "with", "yield",
        },
    },
    "javascript": {
        "triple": False, "quotes": "\"'`", "block": True,
        "comments": ("//",),
        "keywords": {
            "async", "await", "break", "case", "catch", "class", "const",
            "continue", "debugger", "default", "delete", "do", "else",
            "export", "extends", "false", "finally", "for", "function",
            "if", "import", "in", "instanceof", "let", "new", "null",
            "of", "return", "static", "super", "switch", "this", "throw",
            "true", "try", "typeof", "undefined", "var", "void", "while",
            "with", "yield",
        },
    },
    "shell": {
        "triple": False, "quotes": "\"'`", "block": False,
        "comments": ("#",),
        "keywords": {
            "case", "coproc", "do", "done", "echo", "elif", "else",
            "esac", "exit", "export", "fi", "for", "function", "if",
            "in", "local", "printf", "return", "select", "test", "then",
            "time", "until", "while",
        },
    },
    "c": {
        "triple": False, "quotes": "\"'", "block": True,
        "comments": ("//",),
        "keywords": {
            "NULL", "_Bool", "_Complex", "_Imaginary", "auto", "break",
            "case", "char", "const", "continue", "default", "do",
            "double", "else", "enum", "extern", "false", "float", "for",
            "goto", "if", "inline", "int", "long", "register",
            "restrict", "return", "short", "signed", "sizeof", "static",
            "struct", "switch", "true", "typedef", "union", "unsigned",
            "void", "volatile", "while",
        },
    },
    "json": {
        "triple": False, "quotes": "\"", "block": False,
        "comments": (),
        "keywords": {"false", "null", "true"},
    },
}
_HL_CONFIGS["ts"] = _HL_CONFIGS["javascript"]
_HL_ALIASES = {
    "py": "python", "js": "javascript", "ts": "javascript",
    "sh": "shell", "bash": "shell", "zsh": "shell",
    "h": "c", "cpp": "c", "hpp": "c", "cc": "c",
}

_HL_MASTER_RE = re.compile(
    r'(?P<triple>"""|\'\'\')|(?P<quote>"|\'|`)|(?P<block>/\*)'
    r"|(?P<comment>\#|//)|(?P<word>[A-Za-z_]\w*)"
    r"|(?P<num>0[xX][0-9a-fA-F]+|\b\d+(?:\.\d+)?\b)|(?P<any>.)"
)


def _hl_config(lang: str) -> dict | None:
    """Return the highlight config for a fence language, if known."""
    lang = _HL_ALIASES.get(lang, lang)
    return _HL_CONFIGS.get(lang)


def _hl_find_close(text: str, start: int, closer: str) -> int:
    """Index of an unescaped closer, or -1 when the line never closes."""
    pos = start
    while True:
        pos = text.find(closer, pos)
        if pos == -1:
            return -1
        backslashes = 0
        check = pos - 1
        while check >= start and text[check] == "\\":
            backslashes += 1
            check -= 1
        if backslashes % 2 == 0:
            return pos
        pos += len(closer)


def _hl_line(line: str, cfg: dict, cont: str | None
             ) -> tuple[list[tuple[str, str]], str | None]:
    """Split one line into (kind, text) tokens, tracking open spans."""
    toks: list[tuple[str, str]] = []
    if cont is not None:
        end = line.find(cont)
        if end == -1:
            return [("str" if cont != "*/" else "com", line)], cont
        kind = "str" if cont != "*/" else "com"
        toks.append((kind, line[:end + len(cont)]))
        line = line[end + len(cont):]
        cont = None
    pos = 0
    while pos < len(line):
        match = _HL_MASTER_RE.match(line, pos)
        assert match is not None
        kind = match.lastgroup or "any"
        if kind == "triple":
            opener = match.group(0)
            if not cfg["triple"]:
                toks.append(("plain", opener))
            else:
                close = line.find(opener, match.end())
                if close == -1:
                    toks.append(("str", line[match.start():]))
                    cont = opener
                    break
                toks.append(("str", line[match.start():
                                        close + len(opener)]))
                pos = close + len(opener)
                continue
        elif kind == "quote":
            opener = match.group(0)
            if opener not in cfg["quotes"]:
                toks.append(("plain", opener))
            else:
                close = _hl_find_close(line, match.end(), opener)
                if close == -1:
                    toks.append(("str", line[match.start():]))
                    break
                toks.append(("str", line[match.start():
                                        close + len(opener)]))
                pos = close + len(opener)
                continue
        elif kind == "block" and cfg["block"]:
            close = line.find("*/", match.end())
            if close == -1:
                toks.append(("com", line[match.start():]))
                cont = "*/"
                break
            toks.append(("com", line[match.start():close + 2]))
            pos = close + 2
            continue
        elif kind == "comment" and match.group(0) in cfg["comments"]:
            toks.append(("com", line[match.start():]))
            break
        elif kind == "word":
            word = match.group(0)
            toks.append(("kw" if word in cfg["keywords"] else "plain",
                         word))
        elif kind == "num":
            toks.append(("num", match.group(0)))
        else:
            toks.append(("plain", match.group(0)))
        pos = match.end()
    return toks, cont


def _hl_render_ansi(toks: list[tuple[str, str]]) -> str:
    """Render highlight tokens with ANSI colors."""
    parts = []
    for kind, text in toks:
        if not text:
            continue
        parts.append(f"{_HL_ANSI[kind]}{text}{_RESET}"
                     if kind in _HL_ANSI else text)
    return "".join(parts)


def _highlight_block(lines: list[str], lang: str, ansi: bool
                     ) -> list[str]:
    """Render a fenced code block, highlighted when the language is known."""
    cfg = _hl_config(lang)
    if cfg is None:
        return [f"{_DIM}{line}{_RESET}" if ansi else line
                for line in lines]
    out: list[str] = []
    cont: str | None = None
    for line in lines:
        toks, cont = _hl_line(line, cfg, cont)
        out.append(_hl_render_ansi(toks) if ansi
                   else "".join(text for _, text in toks))
    return out


def _highlight_block_html(lines: list[str], lang: str) -> str:
    """Render a fenced code block as escaped HTML, spans when known."""
    cfg = _hl_config(lang)
    if cfg is None:
        return "\n".join(html.escape(item) for item in lines)
    out: list[str] = []
    cont: str | None = None
    for line in lines:
        toks, cont = _hl_line(line, cfg, cont)
        parts = []
        for kind, text in toks:
            if not text:
                continue
            escaped = html.escape(text, quote=False)
            parts.append(f'<span class="tok-{kind}">{escaped}</span>'
                         if kind != "plain" else escaped)
        out.append("".join(parts))
    return "\n".join(out)


def render_text(text: str, width: int, ansi: bool) -> str:
    """Render markdown as wrapped plain text, ANSI when asked."""
    out: list[str] = []
    in_fence = False
    fence_lines: list[str] = []
    fence_lang = ""
    lines = text.splitlines()
    pos = 0
    while pos < len(lines):
        line = lines[pos]
        stripped = line.strip()
        if stripped.startswith("```"):
            if in_fence:
                out.extend(_highlight_block(fence_lines, fence_lang, ansi))
                fence_lines = []
            else:
                info = stripped[3:].strip()
                fence_lang = info.split()[0].lower() if info else ""
            in_fence = not in_fence
            pos += 1
            continue
        if in_fence:
            fence_lines.append(line)
            pos += 1
            continue
        heading = re.match(r"^(#{1,6})\s+(.*)", line)
        if heading:
            title = _inline(heading.group(2).strip(), ansi)
            plain = re.sub(r"\x1b\[[0-9;]*m", "", title)
            rule = "=" if len(heading.group(1)) == 1 else "-"
            out.append(f"{_HEADING}{title}{_RESET}" if ansi else title)
            out.append(rule * min(len(plain), width))
            pos += 1
            continue
        if re.match(r"^---+\s*$", line):
            out.append("─" * width)
            pos += 1
            continue
        if not stripped:
            out.append("")
            pos += 1
            continue
        parsed = _parse_table(lines, pos)
        if parsed is not None:
            header, aligns, rows, pos = parsed
            out.append(render_table(header, aligns, rows, width, ansi))
            continue
        bullet = re.match(r"^(\s*(?:[-*+]|\d+\.)\s+)(.*)", line)
        if bullet:
            marker, raw = bullet.group(1), bullet.group(2)
            task = re.match(r"\[([ xX])\]\s+(.*)", raw)
            if task is not None:
                box = "☑" if task.group(1).lower() == "x" else "☐"
                raw = f"{box} {task.group(2)}"
            rest = _inline(raw, ansi)
            wrapped = textwrap.wrap(rest, width - len(marker)) or [""]
            out.append(marker + wrapped[0])
            out.extend(" " * len(marker) + item for item in wrapped[1:])
            pos += 1
            continue
        quote = re.match(r"^(>\s*)+(.*)", line)
        if quote:
            body = _inline(quote.group(2), ansi)
            out.extend("│ " + item for item in
                       textwrap.wrap(body, width - 2) or [""])
            pos += 1
            continue
        out.extend(textwrap.wrap(_inline(line, ansi), width) or [""])
        pos += 1
    if in_fence:
        out.extend(_highlight_block(fence_lines, fence_lang, ansi))
    return "\n".join(out).rstrip() + "\n"


def _inline_html(text: str) -> str:
    """Render inline markdown as HTML."""
    text = html.escape(text, quote=False)
    text = re.sub(r"&lt;((?:https?|ftp):[^<>\s]+)&gt;",
                  r'<a href="\1">\1</a>', text)
    text = re.sub(r"&lt;([A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,})&gt;",
                  r'<a href="mailto:\1">\1</a>', text)
    text = re.sub(r"`([^`]+)`", lambda m: f"<code>{m.group(1)}</code>",
                  text)
    text = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", text)
    text = re.sub(r"~~(.+?)~~", r"<del>\1</del>", text)
    text = re.sub(r"\*(.+?)\*", r"<em>\1</em>", text)
    text = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)",
                  r'<img alt="\1" src="\2">', text)
    return re.sub(r"\[([^\]]+)\]\(([^)]+)\)",
                  r'<a href="\2">\1</a>', text)


def _render_table_html(header: list[str], aligns: list[str],
                       rows: list[list[str]]) -> str:
    """Render a parsed table as an HTML table element."""
    count = max(len(header), len(aligns), 1)
    header = (header + [""] * count)[:count]
    aligns = (aligns + ["left"] * count)[:count]

    def style(align: str) -> str:
        return (f' style="text-align:{align}"'
                if align in ("center", "right") else "")

    parts = ["<table>", "<thead><tr>"]
    parts.extend(f"<th{style(align)}>{_inline_html(cell)}</th>"
                 for cell, align in zip(header, aligns))
    parts.append("</tr></thead>")
    parts.append("<tbody>")
    for row in rows:
        row = (row + [""] * count)[:count]
        parts.append("<tr>")
        parts.extend(f"<td{style(align)}>{_inline_html(cell)}</td>"
                     for cell, align in zip(row, aligns))
        parts.append("</tr>")
    parts.append("</tbody>")
    parts.append("</table>")
    return "".join(parts)


def export_html(text: str) -> str:
    """Convert markdown to a standalone HTML page (common cases)."""
    body: list[str] = []
    in_fence = False
    fence: list[str] = []
    fence_lang = ""
    open_list: str | None = None

    def close_list() -> None:
        nonlocal open_list
        if open_list:
            body.append(f"</{open_list}>")
            open_list = None

    lines = text.splitlines()
    pos = 0
    while pos < len(lines):
        line = lines[pos]
        stripped = line.strip()
        if stripped.startswith("```"):
            if in_fence:
                code = _highlight_block_html(fence, fence_lang)
                body.append(f"<pre><code>{code}</code></pre>")
                fence = []
            else:
                close_list()
                info = stripped[3:].strip()
                fence_lang = info.split()[0].lower() if info else ""
            in_fence = not in_fence
            pos += 1
            continue
        if in_fence:
            fence.append(line)
            pos += 1
            continue
        heading = re.match(r"^(#{1,6})\s+(.*)", line)
        if heading:
            close_list()
            level = len(heading.group(1))
            body.append(f"<h{level}>{_inline_html(heading.group(2))}</h{level}>")
            pos += 1
            continue
        if re.match(r"^---+\s*$", line):
            close_list()
            body.append("<hr>")
            pos += 1
            continue
        if line.lstrip().startswith(">"):
            close_list()
            quote = re.sub(r"^(>\s*)+", "", line)
            body.append(f"<blockquote>{_inline_html(quote)}</blockquote>")
            pos += 1
            continue
        parsed = _parse_table(lines, pos)
        if parsed is not None:
            header, aligns, rows, pos = parsed
            close_list()
            body.append(_render_table_html(header, aligns, rows))
            continue
        item = re.match(r"^\s*([-*+]|\d+\.)\s+(.*)", line)
        if item:
            kind = "ol" if re.match(r"\d", item.group(1)) else "ul"
            if open_list != kind:
                close_list()
                body.append(f"<{kind}>")
                open_list = kind
            task = re.match(r"\[([ xX])\]\s+(.*)", item.group(2))
            if task is not None:
                checked = " checked" if task.group(1).lower() == "x" else ""
                cell = (f'<input type="checkbox" disabled{checked}> '
                        f"{_inline_html(task.group(2))}")
                body.append(f"<li>{cell}</li>")
            else:
                body.append(f"<li>{_inline_html(item.group(2))}</li>")
            pos += 1
            continue
        close_list()
        if stripped:
            body.append(f"<p>{_inline_html(line.strip())}</p>")
        pos += 1
    close_list()
    return (
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<style>body{max-width:45em;margin:2em auto;font:sans-serif;"
        "line-height:1.6}pre{background:#eee;padding:1em;overflow:auto}"
        ".tok-kw{color:#d73a49;font-weight:bold}"
        ".tok-str{color:#032f62}.tok-com{color:#6a737d;font-style:italic}"
        ".tok-num{color:#005cc5}"
        "table{border-collapse:collapse;margin:1em 0}"
        "th,td{border:1px solid #ccc;padding:.3em .6em;text-align:left}"
        "</style></head><body>" + "\n".join(body) + "</body></html>"
    )


_MARKDOWN_EXTS = (".md", ".markdown", ".mdown", ".mkd")


def list_markdown_files(directory: str) -> list[str]:
    """Return sorted full paths of markdown files directly in directory."""
    names = os.listdir(directory)
    out = []
    for name in names:
        full = os.path.join(directory, name)
        try:
            if not os.path.isfile(full):
                continue
        except OSError:
            continue
        if name.lower().endswith(_MARKDOWN_EXTS):
            out.append(full)
    out.sort(key=lambda item: os.path.basename(item).lower())
    return out


def _file_title(path: str) -> str:
    """Return the first ATX heading, else the filename stem."""
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            for _ in range(30):
                line = handle.readline()
                if not line:
                    break
                stripped = line.strip()
                if not stripped:
                    continue
                match = re.match(r"^#{1,6}\s+(.*)", stripped)
                if match:
                    title = _inline(match.group(1).strip(), False).strip()
                    title = re.sub(r"\s+", " ", title)
                    if title:
                        return title[:100]
    except OSError:
        pass
    stem = os.path.splitext(os.path.basename(path))[0]
    return stem or os.path.basename(path)


def _menu_adjust_top(selected: int, top: int, visible: int) -> int:
    """Shift the scroll offset so the selection stays visible."""
    if visible <= 0:
        return 0
    if selected < top:
        return selected
    if selected >= top + visible:
        return selected - visible + 1
    return top


def render_menu(label: str, entries: list[tuple[str, str]], selected: int,
                top: int, visible: int, width: int, ansi: bool) -> str:
    """Render the directory table of contents as text (no clear codes)."""
    width = max(width, 20)
    count = len(entries)
    noun = "file" if count == 1 else "files"
    header = f"{label} ({count} {noun})"
    lines = [f"{_BOLD}{header}{_RESET}" if ansi else header]
    lines.append("─" * min(len(header), width))
    end = min(count, top + max(visible, 1))
    for index in range(top, end):
        fname, title = entries[index]
        suffix = f" ({fname})"
        budget = width - 4
        if budget < 1:
            text = ""
        elif len(title) + len(suffix) <= budget:
            text = title + suffix
        elif budget > len(suffix) + 4:
            text = title[:budget - len(suffix) - 1] + "…" + suffix
        else:
            text = (fname if len(fname) <= budget
                    else fname[:budget - 1] + "…")
        marker = "▸" if index == selected else " "
        row = f"{marker} {text}"
        if ansi and index == selected:
            row = f"\x1b[7m{row}\x1b[0m"
        lines.append(row)
    lines.append("")
    hint = "↑↓ navigate · Enter open · q quit"
    lines.append(f"{_DIM}{hint}{_RESET}" if ansi else hint)
    return "\n".join(lines)


def _parse_key_bytes(first: bytes, rest: bytes) -> str:
    """Map raw key bytes to a menu action (pure, testable)."""
    if first == b"":
        return "quit"
    if first == b"\x1b":
        if not rest:
            return "quit"
        try:
            seq = rest.decode("utf-8")
        except UnicodeDecodeError:
            return "unknown"
        if seq in ("[A", "OA"):
            return "up"
        if seq in ("[B", "OB"):
            return "down"
        if seq in ("[H", "[1~", "[7~", "OH"):
            return "home"
        if seq in ("[F", "[4~", "[8~", "OF"):
            return "end"
        if seq == "[5~":
            return "pageup"
        if seq == "[6~":
            return "pagedown"
        if seq.startswith("[5") or seq.startswith("[6"):
            return "pageup" if seq[1] == "5" else "pagedown"
        if seq.startswith(("[1", "[7")):
            return "home"
        if seq.startswith(("[4", "[8")):
            return "end"
        if seq in ("[C", "[D", "OC", "OD"):
            return "unknown"
        if len(seq) == 1:
            return "quit"
        return "unknown"
    try:
        char = first.decode("utf-8")
    except UnicodeDecodeError:
        return "unknown"
    if char in ("\r", "\n"):
        return "enter"
    if char in ("q", "Q", "\x03", "\x04"):
        return "quit"
    if char in ("k", "K"):
        return "up"
    if char in ("j", "J"):
        return "down"
    if char == " ":
        return "pagedown"
    if char == "g":
        return "home"
    if char == "G":
        return "end"
    return "unknown"


def _read_menu_key() -> str:
    """Read one menu key in raw mode; caller must be on a tty.

    Uses unbuffered os.read so escape sequences are never stranded in
    the text wrapper's buffer (which made arrow keys read as bare ESC).
    """
    import select
    import termios
    import tty
    fd = sys.stdin.fileno()
    old = termios.tcgetattr(fd)
    try:
        tty.setraw(fd)
        first = os.read(fd, 1)
        if first == b"":
            return "quit"
        if first != b"\x1b":
            return _parse_key_bytes(first, b"")
        ready, _, _ = select.select([fd], [], [], 0.15)
        if not ready:
            return "quit"
        rest = os.read(fd, 16)
        while (len(rest) < 8 and len(rest) >= 2
               and rest[:1] == b"[" and 48 <= rest[1] <= 57
               and not rest.endswith(b"~")):
            ready, _, _ = select.select([fd], [], [], 0.1)
            if not ready:
                break
            more = os.read(fd, 8)
            if not more:
                break
            rest += more
        return _parse_key_bytes(first, rest)
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, old)


def _view_file_paused(path: str, width: int, ansi: bool,
                       use_pager: bool) -> None:
    """Render one file with the pager, else pause so it can be read."""
    try:
        with open(path, encoding="utf-8") as handle:
            text = handle.read()
    except (OSError, UnicodeDecodeError) as exc:
        print(f"md: {exc}", file=sys.stderr)
        return
    if not text.strip():
        print(f"md: empty file: {path}", file=sys.stderr)
        return
    render_width = width or shutil.get_terminal_size().columns
    rendered = render_text(text, render_width, ansi)
    if ansi:
        rendered = (f"{path}\n{'─' * min(len(path), render_width)}\n"
                    + rendered)
    if ansi and use_pager and (rendered.count("\n") >
                               shutil.get_terminal_size().lines - 2):
        pydoc.pager(rendered)
        return
    sys.stdout.write("\x1b[2J\x1b[H")
    sys.stdout.write(rendered)
    if not rendered.endswith("\n"):
        sys.stdout.write("\n")
    hint = "— Press q or Enter to return —"
    sys.stdout.write(f"\n{_DIM}{hint}{_RESET}\n" if ansi else f"\n{hint}\n")
    sys.stdout.flush()
    try:
        _read_menu_key()
    except Exception:
        try:
            input()
        except EOFError:
            pass


def _browse_numbered(directory: str, full_paths: list[str],
                     entries: list[tuple[str, str]], width: int, ansi: bool,
                     use_pager: bool) -> int:
    """Fallback browser when raw arrow-key mode is unavailable."""
    while True:
        for pos, (fname, title) in enumerate(entries, 1):
            print(f"{pos}. {title} ({fname})")
        try:
            choice = input("Open file number (q to quit): ").strip()
        except EOFError:
            return 0
        if choice.lower() in ("", "q", "quit", "exit"):
            return 0
        try:
            index = int(choice) - 1
        except ValueError:
            continue
        if 0 <= index < len(full_paths):
            _view_file_paused(full_paths[index], width, ansi, use_pager)


def browse_directory(directory: str, width: int, ansi: bool,
                     use_pager: bool = True, _keys: list[str] | None = None,
                     _view=None) -> int:
    """Browse markdown files with an arrow-key menu; selection persists."""
    try:
        full_paths = list_markdown_files(directory)
    except OSError as exc:
        print(f"md: cannot list {directory}: {exc}", file=sys.stderr)
        return 1
    if not full_paths:
        print(f"md: no markdown files in {directory}", file=sys.stderr)
        return 1
    entries = [(os.path.basename(item), _file_title(item))
               for item in full_paths]
    if _keys is not None:
        selected = 0
        for key in _keys:
            if key == "up":
                selected = (selected - 1) % len(entries)
            elif key == "down":
                selected = (selected + 1) % len(entries)
            elif key == "home":
                selected = 0
            elif key == "end":
                selected = len(entries) - 1
            elif key == "enter" and _view is not None:
                _view(full_paths[selected])
            elif key == "quit":
                break
        return 0
    if not sys.stdin.isatty() or not sys.stdout.isatty():
        for fname, title in entries:
            sys.stdout.write(f"{title} — {fname}\n")
        return 0
    try:
        import termios  # noqa: F401
        import tty  # noqa: F401
    except ImportError:
        return _browse_numbered(directory, full_paths, entries,
                                width, ansi, use_pager)
    selected = 0
    top = 0
    sys.stdout.write("\x1b[?25l")
    sys.stdout.flush()
    try:
        while True:
            size = shutil.get_terminal_size()
            render_width = width or size.columns
            visible = max(size.lines - 6, 1)
            top = _menu_adjust_top(selected, top, visible)
            sys.stdout.write("\x1b[2J\x1b[H")
            sys.stdout.write(render_menu(directory, entries, selected,
                                         top, visible, render_width,
                                         ansi))
            sys.stdout.write("\n")
            sys.stdout.flush()
            try:
                key = _read_menu_key()
            except Exception:
                break
            if key == "up":
                selected = (selected - 1) % len(entries)
            elif key == "down":
                selected = (selected + 1) % len(entries)
            elif key == "pageup":
                selected = max(0, selected - visible)
            elif key == "pagedown":
                selected = min(len(entries) - 1, selected + visible)
            elif key == "home":
                selected = 0
            elif key == "end":
                selected = len(entries) - 1
            elif key == "enter":
                sys.stdout.write("\x1b[?25h")
                sys.stdout.flush()
                _view_file_paused(full_paths[selected], width, ansi,
                                  use_pager)
                sys.stdout.write("\x1b[?25l")
                sys.stdout.flush()
            elif key == "quit":
                break
    finally:
        sys.stdout.write("\x1b[?25h")
        sys.stdout.flush()
    return 0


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
        prog="md",
        description="Pretty terminal markdown viewer (stdlib only): "
                    "tables, syntax highlighting, pager, HTML export, "
                    "directory browser.",
        epilog="examples:\n"
               "  md README.md\n"
               "  md .                          # browse directory\n"
               "  cat file.md | md\n"
               "  md --html out.html README.md",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", nargs="?",
                        help="markdown file, directory, or -/omitted for stdin")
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
    if args.file is None and sys.stdin.isatty():
        print("md: no input: pass a markdown file or directory, "
              "or pipe one on stdin", file=sys.stderr)
        print("try `md --help` for usage", file=sys.stderr)
        return 2
    if args.file is not None and os.path.isdir(args.file):
        if args.html is not None:
            print("md: cannot export a directory to HTML",
                  file=sys.stderr)
            return 1
        width = args.width or shutil.get_terminal_size().columns
        ansi = sys.stdout.isatty() and not args.plain
        return browse_directory(args.file, width, ansi,
                                use_pager=not args.no_pager)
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
