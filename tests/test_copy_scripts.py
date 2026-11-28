#!/usr/bin/env python3
"""Exercise the embedded shell helpers without an X server or clipboard."""

import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]


class CopyScripts(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name)
        self.env = os.environ.copy()
        self.env.update(PATH=f"{self.path}:{self.env['PATH']}",
                        TEST_DIR=str(self.path), PICK="1")
        self.stub("dmenu", '''cat > "$TEST_DIR/menu"
if [ "$PICK" = cancel ]; then exit 1; fi
if [ "$PICK" = invalid ]; then printf 'invalid\\n'; exit 0; fi
sed -n "${PICK}p" "$TEST_DIR/menu"
''')
        self.stub("xclip", '''cat > "$TEST_DIR/clipboard"
''')
        self.stub("setsid", '''printf '%s\\n' "$@" > "$TEST_DIR/opened"
''')

    def stub(self, name, code):
        path = self.path / name
        path.write_text("#!/bin/sh\n" + code)
        path.chmod(0o755)

    def run_helper(self, name, text, pick="1"):
        args = ["sh", str(ROOT / name), "123"]
        env = dict(self.env, PICK=pick)
        return subprocess.run(args, input=text.encode(), env=env,
                              capture_output=True, timeout=10)

    def read(self, name):
        return (self.path / name).read_text()

    def test_long_output_and_duplicate_command(self):
        prompt = "[u@h]$"
        command = f"{prompt} same [x].* \\\\ $foo"
        output = "".join(f"line {i:04d} café\n" for i in range(4000))
        output += "\nmid [u@h]$ is not a prompt\n[u@h]$suffix\n\n"
        text = f"{command}\n{output}{command}\nnew output\n{prompt} \n"
        result = self.run_helper("st2-copy-output.sh", text, pick="2")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.read("clipboard"), command + "\n" + output)
        self.assertEqual(len(self.read("menu").splitlines()), 2)
        result = self.run_helper("st2-copy-output.sh", text)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.read("clipboard"), command + "\nnew output\n")

    def test_no_commands(self):
        result = self.run_helper("st2-copy-output.sh", "p> \n")
        self.assertEqual(result.returncode, 0)
        self.assertFalse((self.path / "clipboard").exists())

    def test_cancel_and_invalid_selection(self):
        text = "p> echo hi\nhi\np> \n"
        for pick in ("cancel", "invalid"):
            self.run_helper("st2-copy-output.sh", text, pick=pick)
            self.assertFalse((self.path / "clipboard").exists())

    def test_url_extraction_and_open(self):
        text = ("│ https://example.com/a(b) │ www.example.org.\n"
                "https://example.com/a(b)\n"
                "https://example.net/a\n?different-line\n"
                "[https://[2001:db8::1]:8080/path]\n"
                "magnet:?xt=urn:btih:abcd&dn=example\n")
        result = self.run_helper("st2-copy-url.sh", text)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.read("menu").splitlines(), [
            "http://www.example.org",
            "https://[2001:db8::1]:8080/path",
            "https://example.com/a(b)",
            "https://example.net/a",
            "magnet:?xt=urn:btih:abcd&dn=example",
        ])
        self.assertEqual(self.read("clipboard"), "http://www.example.org")
        self.assert_opened("http://www.example.org")

    def test_url_open(self):
        url = "https://example.com/" + "x" * 2048 + "?a=b&c=d"
        result = self.run_helper("st2-copy-url.sh", url + "\n")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.read("clipboard"), url)
        self.assert_opened(url)

    def assert_opened(self, url):
        expected = f"xdg-open\n{url}\n"
        # The helper launches the opener asynchronously; wait for the stub.
        for _ in range(100):
            if (self.path / "opened").exists():
                if self.read("opened") == expected:
                    return
            time.sleep(0.01)
        self.assertEqual(self.read("opened"), expected)

    def test_clipboard_failure_still_opens_url(self):
        self.stub("xclip", "exit 1\n")
        url = "https://example.com/"
        result = self.run_helper("st2-copy-url.sh", url + "\n")
        self.assertEqual(result.returncode, 1)
        self.assert_opened(url)

    def test_no_url_or_cancel(self):
        for text, pick in (("no urls\n", "1"),
                           ("https://example.com\n", "cancel"),
                           ("https://example.com\n", "invalid")):
            self.run_helper("st2-copy-url.sh", text, pick=pick)
            self.assertFalse((self.path / "clipboard").exists())
            self.assertFalse((self.path / "opened").exists())


if __name__ == "__main__":
    unittest.main()
