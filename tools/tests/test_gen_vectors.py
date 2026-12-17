"""Argument handling of tools/gen_vectors.py."""
import contextlib
import io
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import gen_vectors


def run_main(argv, vectors_dir):
    err = io.StringIO()
    with mock.patch.object(gen_vectors, "VECTORS_DIR", Path(vectors_dir)), \
            contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        rc = gen_vectors.main(argv)
    return rc, err.getvalue()


class ArgumentTests(unittest.TestCase):
    def test_unknown_arguments_exit_64_and_write_nothing(self):
        for argv in (["--help"], ["-h"], ["--bogus"], ["--check", "extra"], ["x"]):
            with self.subTest(argv=argv), tempfile.TemporaryDirectory() as d:
                rc, err = run_main(argv, d)
                self.assertEqual(rc, 64)
                self.assertIn("usage", err)
                self.assertEqual(list(Path(d).iterdir()), [])

    def test_no_arguments_writes_and_check_then_passes(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(run_main([], d)[0], 0)
            self.assertEqual(len(list(Path(d).iterdir())), 3)
            self.assertEqual(run_main(["--check"], d)[0], 0)

    def test_check_reports_stale_and_does_not_write(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(run_main([], d)[0], 0)
            target = Path(d) / "crc16.json"
            target.write_text("{}\n")
            rc, err = run_main(["--check"], d)
            self.assertEqual(rc, 1)
            self.assertIn("stale", err)
            self.assertEqual(target.read_text(), "{}\n")

    def test_committed_vectors_are_current(self):
        self.assertEqual(run_main(["--check"], gen_vectors.VECTORS_DIR)[0], 0)


if __name__ == "__main__":
    unittest.main()
