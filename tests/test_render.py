"""Focused tests for inline/block rendering gaps (stdlib only)."""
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


class RenderGapTests(unittest.TestCase):
    def test_strikethrough_plain(self) -> None:
        out = md.render_text("a ~~gone~~ b\n", 40, False)
        self.assertIn("a gone b", out)
        self.assertNotIn("~~", out)

    def test_strikethrough_ansi(self) -> None:
        out = md.render_text("a ~~gone~~ b\n", 40, True)
        self.assertIn("\x1b[9mgone\x1b[0m", out)

    def test_task_list(self) -> None:
        out = md.render_text("- [ ] todo\n- [x] done\n", 40, False)
        self.assertIn("☐ todo", out)
        self.assertIn("☑ done", out)
        self.assertNotIn("[ ]", out)

    def test_autolink_plain(self) -> None:
        out = md.render_text("see <https://example.com> now\n", 40, False)
        self.assertIn("see https://example.com now", out)
        self.assertNotIn("<https", out)

    def test_nested_list_wrap_indent(self) -> None:
        text = "- a\n  - wrapped line that must stay indented under parent\n"
        out = md.render_text(text, 30, False)
        lines = out.splitlines()
        self.assertTrue(lines[1].startswith("  - wrapped"))
        self.assertTrue(lines[2].startswith("    "))

    def test_html_gaps(self) -> None:
        page = md.export_html("~~gone~~\n\n- [x] done\n\n<https://example.com>\n")
        self.assertIn("<del>gone</del>", page)
        self.assertIn('type="checkbox"', page)
        self.assertIn("checked", page)
        self.assertIn('<a href="https://example.com">', page)


if __name__ == "__main__":
    unittest.main()
