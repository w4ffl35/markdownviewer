"""Focused tests for CLI behavior: no-input message and --help (stdlib)."""
from __future__ import annotations

import contextlib
import importlib.util
import io
import os
import unittest
from unittest import mock

_MD_PATH = os.path.join(os.path.dirname(__file__), "..", "md")
_SPEC = importlib.util.spec_from_loader("md_viewer", loader=None)
assert _SPEC is not None
md = importlib.util.module_from_spec(_SPEC)
with open(_MD_PATH, encoding="utf-8") as _handle:
    exec(compile(_handle.read(), _MD_PATH, "exec"), md.__dict__)


class CliTests(unittest.TestCase):
    def test_bare_with_tty_stdin_explains_and_exits_2(self) -> None:
        with mock.patch.object(md.sys.stdin, "isatty", return_value=True):
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = md.main([])
        self.assertEqual(code, 2)
        self.assertIn("--help", err.getvalue())

    def test_bare_with_empty_pipe_reports_empty(self) -> None:
        fake = io.StringIO("")
        with mock.patch.object(md.sys, "stdin", fake):
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = md.main([])
        self.assertEqual(code, 1)
        self.assertIn("empty file", err.getvalue())

    def test_help_mentions_features(self) -> None:
        text = md.build_parser().format_help()
        self.assertIn("tabl", text)
        self.assertIn("--html", text)
        self.assertIn("stdin", text)


if __name__ == "__main__":
    unittest.main()
