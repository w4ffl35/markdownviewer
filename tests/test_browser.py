"""Tests for md directory browser (md .) - stdlib only."""
from __future__ import annotations

import contextlib
import importlib.util
import io
import os
import tempfile
import unittest
from unittest import mock

_MD_PATH = os.path.join(os.path.dirname(__file__), "..", "md")
_SPEC = importlib.util.spec_from_loader("md_viewer", loader=None)
assert _SPEC is not None
md = importlib.util.module_from_spec(_SPEC)
with open(_MD_PATH, encoding="utf-8") as _handle:
    exec(compile(_handle.read(), _MD_PATH, "exec"), md.__dict__)


def _make_dir(files: dict[str, str]) -> str:
    tmp = tempfile.mkdtemp()
    for name, text in files.items():
        with open(os.path.join(tmp, name), "w", encoding="utf-8") as handle:
            handle.write(text)
    return tmp


class BrowserTests(unittest.TestCase):
    def test_lists_only_markdown_sorted(self) -> None:
        tmp = _make_dir({
            "b.md": "# B\n",
            "a.md": "# A\n",
            "note.txt": "nope\n",
            "C.MARKDOWN": "# C\n",
        })
        found = [os.path.basename(p) for p in md.list_markdown_files(tmp)]
        self.assertEqual(found, ["a.md", "b.md", "C.MARKDOWN"])

    def test_title_prefers_first_heading(self) -> None:
        tmp = _make_dir({"doc.md": "\n# Hello *world*\n\nbody\n"})
        path = os.path.join(tmp, "doc.md")
        self.assertEqual(md._file_title(path), "Hello world")

    def test_title_falls_back_to_stem(self) -> None:
        tmp = _make_dir({"notes.md": "just some text\n"})
        path = os.path.join(tmp, "notes.md")
        self.assertEqual(md._file_title(path), "notes")

    def test_menu_marks_selection(self) -> None:
        entries = [("a.md", "Alpha"), ("b.md", "Beta")]
        out = md.render_menu(".", entries, 1, 0, 10, 60, False)
        lines = out.splitlines()
        self.assertIn("Alpha (a.md)", out)
        self.assertTrue(lines[2].startswith("  "))
        self.assertTrue(lines[3].startswith("▸"))

    def test_adjust_top_keeps_selection_visible(self) -> None:
        self.assertEqual(md._menu_adjust_top(5, 0, 3), 3)
        self.assertEqual(md._menu_adjust_top(0, 2, 3), 0)
        self.assertEqual(md._menu_adjust_top(1, 0, 3), 0)

    def test_selection_persists_across_views(self) -> None:
        tmp = _make_dir({
            "a.md": "# A\n",
            "b.md": "# B\n",
            "c.md": "# C\n",
        })
        seen: list[str] = []
        code = md.browse_directory(
            tmp, 60, False,
            _keys=["down", "enter", "down", "enter", "quit"],
            _view=lambda path: seen.append(os.path.basename(path)),
        )
        self.assertEqual(code, 0)
        self.assertEqual(seen, ["b.md", "c.md"])

    def test_non_tty_lists_table_of_contents(self) -> None:
        tmp = _make_dir({"a.md": "# Alpha\n", "b.md": "# Beta\n"})
        buf = io.StringIO()
        with mock.patch.object(md.sys.stdin, "isatty", return_value=False):
            with mock.patch.object(md.sys.stdout, "isatty",
                                   return_value=False):
                with contextlib.redirect_stdout(buf):
                    code = md.browse_directory(tmp, 60, False)
        self.assertEqual(code, 0)
        self.assertIn("Alpha", buf.getvalue())
        self.assertIn("a.md", buf.getvalue())

    def test_empty_directory_reports(self) -> None:
        tmp = tempfile.mkdtemp()
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = md.browse_directory(tmp, 60, False)
        self.assertEqual(code, 1)
        self.assertIn("no markdown files", err.getvalue())

    def test_main_routes_directory(self) -> None:
        tmp = _make_dir({"a.md": "# A\n"})
        with mock.patch.object(md.sys, "argv", ["md", tmp]):
            with mock.patch.object(md, "browse_directory",
                                   return_value=0) as brow:
                code = md.main([tmp])
        self.assertEqual(code, 0)
        brow.assert_called_once()

    def test_parse_arrow_bytes(self) -> None:
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[A"), "up")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[B"), "down")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[5~"), "pageup")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[6~"), "pagedown")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[H"), "home")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b"[F"), "end")
        self.assertEqual(md._parse_key_bytes(b"\x1b", b""), "quit")
        self.assertEqual(md._parse_key_bytes(b"q", b""), "quit")
        self.assertEqual(md._parse_key_bytes(b"\r", b""), "enter")
        self.assertEqual(md._parse_key_bytes(b"j", b""), "down")
        self.assertEqual(md._parse_key_bytes(b"k", b""), "up")

    def test_read_menu_key_arrow_up_unbuffered(self) -> None:
        with mock.patch.object(md.sys.stdin, "fileno", return_value=0), \
                mock.patch("termios.tcgetattr", return_value="old"), \
                mock.patch("termios.tcsetattr"), \
                mock.patch("tty.setraw"), \
                mock.patch("os.read", side_effect=[b"\x1b", b"[A"]), \
                mock.patch("select.select",
                           return_value=([0], [], [])):
            self.assertEqual(md._read_menu_key(), "up")

    def test_read_menu_key_bare_esc_quits(self) -> None:
        with mock.patch.object(md.sys.stdin, "fileno", return_value=0), \
                mock.patch("termios.tcgetattr", return_value="old"), \
                mock.patch("termios.tcsetattr"), \
                mock.patch("tty.setraw"), \
                mock.patch("os.read", side_effect=[b"\x1b"]), \
                mock.patch("select.select", return_value=([], [], [])):
            self.assertEqual(md._read_menu_key(), "quit")

    def test_main_rejects_directory_html(self) -> None:
        tmp = _make_dir({"a.md": "# A\n"})
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            code = md.main([tmp, "--html", "out.html"])
        self.assertEqual(code, 1)
        self.assertIn("directory", err.getvalue().lower())


if __name__ == "__main__":
    unittest.main()
