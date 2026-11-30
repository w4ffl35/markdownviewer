"""Focused tests for markdown table rendering (stdlib only)."""
from __future__ import annotations

import importlib.util
import os
import re
import unittest

_MD_PATH = os.path.join(os.path.dirname(__file__), "..", "md")
_SPEC = importlib.util.spec_from_loader("md_viewer", loader=None)
assert _SPEC is not None
md = importlib.util.module_from_spec(_SPEC)
with open(_MD_PATH, encoding="utf-8") as _handle:
    exec(compile(_handle.read(), _MD_PATH, "exec"), md.__dict__)

ANSI = re.compile(r"\x1b\[[0-9;]*m")


def visible(text: str) -> str:
    return ANSI.sub("", text)


SAMPLE = (
    "| Name | Age |\n"
    "| --- | ---: |\n"
    "| Alice | 30 |\n"
    "| Bob | 4 |\n"
)


class TableTests(unittest.TestCase):
    def test_text_renders_grid_not_raw_pipes(self) -> None:
        out = md.render_text(SAMPLE, 40, False)
        self.assertIn("┌", out)
        self.assertIn("┐", out)
        self.assertIn("└", out)
        self.assertIn("┘", out)
        self.assertIn("Alice", out)
        self.assertNotIn("---", out)

    def test_text_right_alignment(self) -> None:
        out = md.render_text(SAMPLE, 40, False)
        age_lines = [line for line in out.splitlines() if "30" in line]
        self.assertTrue(age_lines)
        # Right-aligned: value hugs the right border, padding on the left.
        self.assertRegex(age_lines[0], r"│\s+30 │")

    def test_text_lines_fit_width(self) -> None:
        out = md.render_text(SAMPLE, 24, False)
        for line in out.splitlines():
            self.assertLessEqual(len(visible(line)), 24, line)

    def test_pipes_in_code_or_escaped_do_not_split(self) -> None:
        text = (
            "| Cmd | Desc |\n"
            "| --- | --- |\n"
            "| `a | b` | x |\n"
            "| a\\|b | y |\n"
        )
        out = md.render_text(text, 60, False)
        # Header + 2 body rows = mid after header + mid between rows.
        self.assertEqual(out.count("├"), 2)
        self.assertIn("a | b", out)

    def test_html_renders_table(self) -> None:
        page = md.export_html(SAMPLE)
        self.assertIn("<table>", page)
        self.assertIn("<th", page)
        self.assertIn("<td", page)
        self.assertNotIn("| ---", page)

    def test_html_alignment(self) -> None:
        page = md.export_html(SAMPLE)
        self.assertIn("text-align:right", page)


if __name__ == "__main__":
    unittest.main()
