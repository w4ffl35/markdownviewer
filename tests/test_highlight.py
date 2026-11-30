"""Focused tests for fenced code-block highlighting (stdlib only)."""
from __future__ import annotations

import importlib.util
import os
import unittest

_MD_PATH = os.path.join(os.path.dirname(__file__), "..", "md")
_SPEC = importlib.util.spec_from_loader("md_viewer", loader=None)
assert _SPEC is not None
md = importlib.util.module_from_spec(_SPEC)
with open(_MD_PATH, encoding="utf-8") as _handle:
    exec(compile(_handle.read(), _MD_PATH, "exec"), md.__dict__)

KW = "\x1b[1;35m"
STR = "\x1b[32m"
COM = "\x1b[2m"
NUM = "\x1b[33m"
RST = "\x1b[0m"

PY = "```python\ndef foo():\n    return 1  # done\n```\n"


class HighlightTests(unittest.TestCase):
    def test_python_keywords_ansi(self) -> None:
        out = md.render_text(PY, 40, True)
        self.assertIn(f"{KW}def{RST}", out)
        self.assertIn(f"{KW}return{RST}", out)

    def test_python_string_comment_number_ansi(self) -> None:
        text = '```python\nx = "hi"  # c\nn = 42\n```\n'
        out = md.render_text(text, 40, True)
        self.assertIn(f'{STR}"hi"{RST}', out)
        self.assertIn(f"{COM}# c{RST}", out)
        self.assertIn(f"{NUM}42{RST}", out)

    def test_comment_char_inside_string_not_comment(self) -> None:
        out = md.render_text('```python\nurl = "https://x.com/#y"\n```\n',
                             60, True)
        self.assertIn(f'{STR}"https://x.com/#y"{RST}', out)

    def test_multiline_triple_quoted_string(self) -> None:
        text = '```python\ns = """one\ntwo"""\n```\n'
        out = md.render_text(text, 40, True)
        lines = out.splitlines()
        self.assertEqual(len(lines), 2)
        self.assertIn(STR, lines[0])
        self.assertIn(STR, lines[1])

    def test_shell_comment(self) -> None:
        out = md.render_text("```sh\necho hi  # c\n```\n", 40, True)
        self.assertIn(f"{COM}# c{RST}", out)

    def test_unknown_language_stays_dim(self) -> None:
        out = md.render_text("```zzz\nsome code\n```\n", 40, True)
        self.assertIn(f"{COM}some code{RST}", out)
        self.assertNotIn(KW, out)

    def test_plain_mode_has_no_escapes(self) -> None:
        out = md.render_text(PY, 40, False)
        self.assertNotIn("\x1b", out)
        self.assertIn("def foo():", out)

    def test_html_spans(self) -> None:
        page = md.export_html(PY)
        self.assertIn('<span class="tok-kw">def</span>', page)
        self.assertIn('<span class="tok-com"># done</span>', page)
        self.assertIn("tok-str", page)

    def test_html_escapes_code(self) -> None:
        page = md.export_html("```python\nif a < b:\n```\n")
        self.assertIn("a &lt; b", page)


if __name__ == "__main__":
    unittest.main()
