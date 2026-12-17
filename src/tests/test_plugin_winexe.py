"""Windows programs started by Python plugins (libs/plugin_python/src/runner/fluorine_winexe.py).

Plugins such as EasyLod's lodlite start a helper .exe they ship with QProcess
or subprocess; the shim sends it through the resolver (Proton in Fluorine).
Here a fake resolver runs /bin/sh instead, which echoes what it was given, so
the plugin-facing behaviour (stdout, exit code, environment, kill) is checked
without Wine. The QProcess tests need PyQt6 and are skipped without it.
"""

import importlib.util
import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

SHIM = Path(__file__).resolve().parents[2] / "libs/plugin_python/src/runner/fluorine_winexe.py"
spec = importlib.util.spec_from_file_location("fluorine_winexe", SHIM)
winexe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(winexe)

try:
    from PyQt6 import QtCore as _QtCore  # noqa: F401
    HAVE_QT = True
except ImportError:
    HAVE_QT = False

# argv: sh -c SCRIPT sh <program> <args...>
SCRIPT = r"""
program=$1; shift
printf 'program=%s\n' "$(basename "$program")"
for a in "$@"; do printf 'arg=%s\n' "$a"; done
printf 'foo=%s\n' "${FOO-unset}"
printf 'kept=%s\n' "${FLUORINE_TEST_KEPT-unset}"
case "$1" in
  exit3) exit 3 ;;
  spawn) sleep 30 & printf 'child=%s\n' "$!"; wait ;;
esac
exit 0
"""


class WinExeTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = Path(self._tmp.name)
        self.plugin = self.base / "plugins" / "lodlite"
        self.plugin.mkdir(parents=True)
        self.exe = self.plugin / "lodlite_cli.exe"
        self.exe.write_bytes(b"MZ")
        self.calls = []
        self.token = "test-token-%d" % os.getpid()
        os.environ.pop("FLUORINE_PLUGIN_WINDOWS_PROGRAMS", None)
        self.assertTrue(winexe.install(self.resolve))

    def tearDown(self):
        winexe.uninstall()
        self._tmp.cleanup()

    def resolve(self, program, arguments, cwd):
        self.calls.append((program, list(arguments), cwd))
        if Path(program).name.startswith("broken"):
            raise RuntimeError("No Wine prefix configured")
        environment = dict(os.environ)
        environment["FLUORINE_TEST_KEPT"] = "launcher"
        environment["FLUORINE_LAUNCH_TOKEN"] = self.token
        return {
            "program": "/bin/sh",
            "arguments": ["-c", SCRIPT, "sh", program, *arguments],
            "environment": environment,
        }

    # --- subprocess -------------------------------------------------------

    def test_subprocess_runs_windows_program_through_resolver(self):
        result = subprocess.run([str(self.exe), "world", "--force", "1"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0)
        self.assertIn("program=lodlite_cli.exe", result.stdout)
        self.assertIn("arg=world\narg=--force\narg=1\n", result.stdout)
        self.assertEqual(self.calls[0][0], str(self.exe))
        self.assertEqual(self.calls[0][1], ["world", "--force", "1"])

    def test_subprocess_exit_code_and_check_output(self):
        result = subprocess.run([self.exe, "exit3"], capture_output=True)
        self.assertEqual(result.returncode, 3)
        self.assertIn(b"program=lodlite_cli.exe", subprocess.check_output([self.exe]))

    def test_subprocess_env_changes_are_passed_on(self):
        out = subprocess.check_output([str(self.exe)], env={**os.environ, "FOO": "bar"}, text=True)
        self.assertIn("foo=bar", out)
        # A variable the plugin merely copied from its environment does not
        # override what the launcher set.
        self.assertIn("kept=launcher", out)

    def test_subprocess_relative_program_uses_cwd(self):
        out = subprocess.check_output(["./lodlite_cli.exe", "x"], cwd=self.plugin, text=True)
        self.assertIn("arg=x", out)
        self.assertEqual(self.calls[0][2], str(self.plugin))

    def test_native_programs_and_missing_exes_are_untouched(self):
        self.assertEqual(subprocess.check_output(["/bin/echo", "hi"], text=True), "hi\n")
        with self.assertRaises(OSError):
            subprocess.run([str(self.plugin / "missing.exe")])
        with self.assertRaises(OSError):
            subprocess.run(["lodlite_cli.exe"])  # bare name: a PATH lookup
        self.assertEqual(self.calls, [])

    def test_shell_commands_are_untouched(self):
        out = subprocess.check_output("echo shell", shell=True, text=True)
        self.assertEqual(out, "shell\n")
        self.assertEqual(self.calls, [])

    def test_resolver_failure_starts_program_as_asked(self):
        broken = self.plugin / "broken.exe"
        broken.write_bytes(b"MZ")
        with self.assertLogs("fluorine.winexe", "ERROR") as logs:
            with self.assertRaises(OSError):  # Exec format error, as before
                subprocess.run([str(broken)])
        self.assertIn("No Wine prefix configured", logs.output[0])

    def test_subprocess_kill_stops_the_launch_tree(self):
        process = subprocess.Popen([str(self.exe), "spawn"], stdout=subprocess.PIPE, text=True)
        child = None
        for line in process.stdout:
            if line.startswith("child="):
                child = int(line.split("=", 1)[1])
                break
        self.assertIsNotNone(child)
        process.kill()
        process.wait(5)
        process.stdout.close()
        self.assertTrue(_gone(child), "the program's own child survived kill()")

    def test_disabled_by_environment(self):
        winexe.uninstall()
        os.environ["FLUORINE_PLUGIN_WINDOWS_PROGRAMS"] = "0"
        try:
            self.assertFalse(winexe.install(self.resolve))
            self.assertFalse(winexe.installed())
        finally:
            os.environ.pop("FLUORINE_PLUGIN_WINDOWS_PROGRAMS", None)

    def test_uninstall_restores_originals(self):
        wrapped = subprocess.Popen
        winexe.uninstall()
        self.assertIsNot(subprocess.Popen, wrapped)
        self.assertEqual(subprocess.Popen.__module__, "subprocess")
        self.assertTrue(winexe.install(self.resolve))

    # --- QProcess ---------------------------------------------------------

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_start_reads_output_and_exit_code(self):
        from PyQt6.QtCore import QProcess

        process = QProcess()
        process.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        process.setWorkingDirectory(str(self.plugin))
        process.start(str(self.exe), ["world", "--out", str(self.base)])
        self.assertTrue(process.waitForStarted(5000))
        self.assertTrue(process.waitForFinished(5000))
        out = bytes(process.readAllStandardOutput()).decode()
        self.assertIn("program=lodlite_cli.exe", out)
        self.assertIn("arg=--out\narg=%s\n" % self.base, out)
        self.assertEqual(process.exitStatus(), QProcess.ExitStatus.NormalExit)
        self.assertEqual(process.exitCode(), 0)
        self.assertEqual(self.calls[0][2], str(self.plugin))

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_set_program_then_start_and_environment(self):
        from PyQt6.QtCore import QProcess, QProcessEnvironment

        process = QProcess()
        process.setProgram(str(self.exe))
        process.setArguments(["exit3"])
        env = QProcessEnvironment.systemEnvironment()
        env.insert("FOO", "qt")
        process.setProcessEnvironment(env)
        process.start()
        self.assertTrue(process.waitForFinished(5000))
        out = bytes(process.readAllStandardOutput()).decode()
        self.assertIn("foo=qt", out)
        self.assertIn("kept=launcher", out)
        self.assertEqual(process.exitCode(), 3)

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_start_with_mode(self):
        from PyQt6.QtCore import QIODevice, QProcess

        process = QProcess()
        process.start(str(self.exe), [], QIODevice.OpenModeFlag.ReadOnly)
        self.assertTrue(process.waitForFinished(5000))
        self.assertIn(b"program=lodlite_cli.exe", bytes(process.readAllStandardOutput()))

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_execute_and_start_detached(self):
        from PyQt6.QtCore import QProcess

        self.assertEqual(QProcess.execute(str(self.exe), ["exit3"]), 3)
        ok, pid = QProcess.startDetached(str(self.exe), ["arg"], str(self.plugin))
        self.assertTrue(ok)
        self.assertGreater(pid, 0)
        process = QProcess()
        process.setProgram(str(self.exe))
        ok, pid = process.startDetached()
        self.assertTrue(ok)
        self.assertEqual(len(self.calls), 3)

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_kill_stops_the_launch_tree(self):
        from PyQt6.QtCore import QProcess

        process = QProcess()
        process.start(str(self.exe), ["spawn"])
        child = None
        deadline = time.monotonic() + 5
        buffer = b""
        while child is None and time.monotonic() < deadline:
            process.waitForReadyRead(500)
            buffer += bytes(process.readAllStandardOutput())
            for line in buffer.decode().splitlines():
                if line.startswith("child="):
                    child = int(line.split("=", 1)[1])
        self.assertIsNotNone(child)
        process.kill()
        self.assertTrue(process.waitForFinished(5000))
        self.assertTrue(_gone(child), "the program's own child survived kill()")

    @unittest.skipUnless(HAVE_QT, "PyQt6 is not available")
    def test_qprocess_native_program_untouched(self):
        from PyQt6.QtCore import QProcess

        process = QProcess()
        process.start("/bin/echo", ["native"])
        self.assertTrue(process.waitForFinished(5000))
        self.assertEqual(bytes(process.readAllStandardOutput()), b"native\n")
        self.assertEqual(self.calls, [])


def _gone(pid, timeout=5.0):
    """pid has exited (missing or a zombie awaiting its new parent)."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            with open(f"/proc/{pid}/stat") as f:
                if f.read().rsplit(")", 1)[1].split()[0] == "Z":
                    return True
        except OSError:
            return True
        time.sleep(0.05)
    try:
        os.kill(pid, signal.SIGKILL)
    except OSError:
        pass
    return False


if __name__ == "__main__":
    unittest.main()
