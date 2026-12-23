"""Run the proposed stock sequence policy with disposable Linux host records."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


@unittest.skipUnless(sys.platform.startswith("linux") and shutil.which("c++"),
                     "needs Linux file and process semantics and a C++17 compiler")
class StockSequence(unittest.TestCase):
    def exercise(self, unit):
        source = Path(__file__).resolve().parent / "host" / (unit + ".cpp")
        with tempfile.TemporaryDirectory() as directory:
            program = Path(directory) / unit
            subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-pedantic", str(source), "-o", str(program)], check=True)
            subprocess.run([str(program)], check=True)

    def test_stock_edit_and_recovery(self):
        self.exercise("stock_sequence_test")

    def test_protected_original(self):
        self.exercise("stock_sequence_storage_test")
