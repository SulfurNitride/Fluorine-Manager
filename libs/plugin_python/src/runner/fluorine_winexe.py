"""Windows programs that Python plugins start themselves run through Proton.

Plugins are written for Windows, where a plugin can start a helper program it
ships (say plugins/lodlite/lodlite_cli.exe) with QProcess or subprocess. On
Linux that fails with "Exec format error". This wraps both:

* PyQt6.QtCore.QProcess becomes a subclass whose start, startDetached and
  execute run an existing .exe/.bat/.cmd/.com through the instance's Proton,
  the same command Fluorine builds for a game launch (minus the Steam bridge,
  wrappers and saves mount), in Proton's "run" mode so it works beside a
  running game. The plugin keeps its own process object: stdout, signals,
  exitCode and kill work as they do on Windows.
* subprocess.Popen (and so run, call, check_output) does the same.

Arguments that are absolute Linux paths become Z:\\... paths. Environment
variables the plugin sets on top of its own environment are passed on. The
program does not see the VFS, as on Windows a plugin's own child process is
not hooked either. Anything that is not a Windows program is left alone.
Set FLUORINE_PLUGIN_WINDOWS_PROGRAMS=0 to disable.
"""

import logging
import os
import signal
import subprocess
import threading
import time

__all__ = ["install", "uninstall", "installed", "wrap"]

log = logging.getLogger("fluorine.winexe")

_SUFFIXES = (".exe", ".bat", ".cmd", ".com")
_TOKEN = "FLUORINE_LAUNCH_TOKEN"

_lock = threading.RLock()
_resolver = None
_originals = {}


def _disabled():
    value = os.environ.get("FLUORINE_PLUGIN_WINDOWS_PROGRAMS", "1").strip().lower()
    return value in ("0", "false", "off", "no")


def _text(value):
    if isinstance(value, bytes):
        return os.fsdecode(value)
    return os.fspath(value) if isinstance(value, os.PathLike) else str(value)


def _program_path(program, cwd):
    """program as an absolute path when it names an existing Windows program."""
    try:
        program = _text(program)
    except TypeError:
        return None
    if not program or not program.lower().endswith(_SUFFIXES):
        return None
    if not os.path.isabs(program):
        if os.sep not in program:
            return None  # A bare name is a PATH lookup; Wine has no such PATH here.
        program = os.path.join(cwd or os.getcwd(), program)
    program = os.path.normpath(program)
    return program if os.path.isfile(program) else None


def wrap(program, arguments, cwd=None):
    """The Proton command for program: {"program", "arguments", "environment"},
    or None to start program unchanged (not a Windows program, or Fluorine
    cannot run it, which is logged)."""
    resolver = _resolver
    if resolver is None:
        return None
    cwd = _text(cwd) if cwd else os.getcwd()
    path = _program_path(program, cwd)
    if path is None:
        return None
    try:
        command = resolver(path, [_text(a) for a in arguments], cwd)
    except Exception as error:  # noqa: BLE001 - reported, then started as asked
        log.error("cannot run %s through Proton: %s", path, error)
        return None
    log.info("running %s through Proton", path)
    return command


def _overlay(environment, changes, base):
    """environment with the variables changes sets differently from base."""
    merged = dict(environment)
    for key, value in changes.items():
        if base.get(key) != value:
            merged[key] = value
    return merged


def _read(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError:
        return None


def _launch_pids(root, token):
    """The processes of a launch: root's descendants, and every process that
    carries the launch token (Proton and the runtime container reparent some),
    but never the wineserver, which may serve the running game too and exits
    by itself once unused. Collect before signalling root: its children lose
    their ancestry once it dies."""
    own = os.getpid()
    try:
        pids = [int(name) for name in os.listdir("/proc") if name.isdigit()]
    except OSError:
        return set()

    children = {}
    for pid in pids:
        stat = _read(f"/proc/{pid}/stat")
        if stat:
            try:
                parent = int(stat.rsplit(b")", 1)[1].split()[1])
            except (IndexError, ValueError):
                continue
            children.setdefault(parent, []).append(pid)

    found = set()
    pending = [root] if root else []
    while pending:
        for child in children.get(pending.pop(), ()):
            if child not in found:
                found.add(child)
                pending.append(child)

    if token:
        needle = f"{_TOKEN}={token}".encode() + b"\0"
        unread = []
        for pid in pids:
            environ = _read(f"/proc/{pid}/environ")
            if environ is not None and not environ:
                unread.append(pid)  # Mid-exec, or a kernel thread.
            elif environ and needle in environ + b"\0":
                found.add(pid)
        if unread:
            time.sleep(0.02)
            for pid in unread:
                environ = _read(f"/proc/{pid}/environ")
                if environ and needle in environ + b"\0":
                    found.add(pid)

    found.discard(own)
    found.discard(root)
    return {pid for pid in found if (_read(f"/proc/{pid}/comm") or b"").strip() != b"wineserver"}


def _signal_pids(pids, sig):
    for pid in pids:
        try:
            os.kill(pid, sig)
        except OSError:
            pass


def _make_qprocess(QtCore):
    base = QtCore.QProcess
    QProcessEnvironment = QtCore.QProcessEnvironment

    class QProcess(base):
        __doc__ = base.__doc__

        def _fluorine_prepare(self):
            command = wrap(self.program(), self.arguments(), self.workingDirectory())
            if command is None:
                self._fluorine_token = None
                return
            environment = dict(command["environment"])
            own = self.processEnvironment()
            if not own.isEmpty():
                system = QProcessEnvironment.systemEnvironment()
                environment = _overlay(
                    environment,
                    {key: own.value(key) for key in own.keys()},
                    {key: system.value(key) for key in system.keys()},
                )
            qenv = QProcessEnvironment()
            for key, value in environment.items():
                qenv.insert(key, value)
            base.setProgram(self, command["program"])
            base.setArguments(self, list(command["arguments"]))
            base.setProcessEnvironment(self, qenv)
            self._fluorine_token = environment.get(_TOKEN)

        def start(self, *args, **kwargs):
            # start(program, arguments=[], mode=ReadWrite) or start(mode=ReadWrite)
            args = list(args)
            if args and isinstance(args[0], str) or "program" in kwargs:
                program = args.pop(0) if args and isinstance(args[0], str) else kwargs.pop("program")
                if args and not isinstance(args[0], base.OpenModeFlag):
                    arguments = args.pop(0)
                else:
                    arguments = kwargs.pop("arguments", [])
                base.setProgram(self, program)
                base.setArguments(self, list(arguments))
            self._fluorine_prepare()
            return base.start(self, *args, **kwargs)

        def _fluorine_signal(self, stop, sig):
            token = getattr(self, "_fluorine_token", None)
            pids = _launch_pids(self.processId(), token) if token else set()
            stop(self)
            _signal_pids(pids, sig)

        def kill(self):
            self._fluorine_signal(base.kill, signal.SIGKILL)

        def terminate(self):
            self._fluorine_signal(base.terminate, signal.SIGTERM)

        @staticmethod
        def execute(program, arguments=()):
            process = QProcess()
            process.setProcessChannelMode(base.ProcessChannelMode.ForwardedChannels)
            process.start(program, list(arguments))
            if not process.waitForFinished(-1):
                return -2 if process.error() == base.ProcessError.FailedToStart else -1
            if process.exitStatus() != base.ExitStatus.NormalExit:
                return -1
            return process.exitCode()

    def startDetached(*args, **kwargs):
        # Instance form: process.startDetached(); static form:
        # QProcess.startDetached(program, arguments=[], workingDirectory="")
        if args and isinstance(args[0], base):
            process = args[0]
            if isinstance(process, QProcess):
                process._fluorine_prepare()
            return base.startDetached(process)
        args = list(args)
        program = args.pop(0) if args else kwargs.pop("program")
        arguments = args.pop(0) if args else kwargs.pop("arguments", [])
        directory = args.pop(0) if args else kwargs.pop("workingDirectory", "")
        process = QProcess()
        process.setProgram(program)
        process.setArguments(list(arguments))
        if directory:
            process.setWorkingDirectory(directory)
        process._fluorine_prepare()
        return base.startDetached(process)

    class _HybridMethod:
        """Calls func with the instance first when called on one, as is."""

        def __init__(self, func):
            self.func = func

        def __get__(self, instance, owner):
            if instance is None:
                return self.func
            return lambda *args, **kwargs: self.func(instance, *args, **kwargs)

    QProcess.startDetached = _HybridMethod(startDetached)
    QProcess.__name__ = QProcess.__qualname__ = "QProcess"
    QProcess.__module__ = base.__module__
    return QProcess


def _make_popen(base):
    class Popen(base):
        __doc__ = base.__doc__

        def __init__(self, args, *rest, **kwargs):
            self._fluorine_token = None
            # Positional executable/shell/cwd/env (rest[1:]) are left alone.
            if len(rest) <= 1 and not kwargs.get("shell"):
                command = None
                try:
                    argv = [args] if isinstance(args, (str, bytes, os.PathLike)) else list(args)
                    if argv:
                        program = kwargs.get("executable") or argv[0]
                        command = wrap(program, argv[1:], kwargs.get("cwd"))
                except TypeError:
                    command = None
                if command is not None:
                    environment = dict(command["environment"])
                    own = kwargs.get("env")
                    if own is not None:
                        environment = _overlay(
                            environment,
                            {_text(k): _text(v) for k, v in own.items()},
                            dict(os.environ),
                        )
                    args = [command["program"], *command["arguments"]]
                    kwargs["executable"] = None
                    kwargs["env"] = environment
                    self._fluorine_token = environment.get(_TOKEN)
            super().__init__(args, *rest, **kwargs)

        def send_signal(self, sig):
            token = self._fluorine_token
            pids = _launch_pids(self.pid, token) if token and self.returncode is None else set()
            super().send_signal(sig)
            _signal_pids(pids, sig)

        def terminate(self):
            self.send_signal(signal.SIGTERM)

        def kill(self):
            self.send_signal(signal.SIGKILL)

    Popen.__name__ = Popen.__qualname__ = "Popen"
    Popen.__module__ = base.__module__
    return Popen


def installed():
    return bool(_originals)


def install(resolver):
    """Enable the wrappers; resolver(program, arguments, cwd) returns the
    command dict for a Windows program or raises with the reason it cannot."""
    global _resolver
    if _disabled():
        log.info("Windows programs started by plugins: disabled by FLUORINE_PLUGIN_WINDOWS_PROGRAMS")
        return False
    with _lock:
        _resolver = resolver
        if _originals:
            return True
        _originals[(subprocess, "Popen")] = subprocess.Popen
        subprocess.Popen = _make_popen(subprocess.Popen)
        try:
            from PyQt6 import QtCore
        except ImportError:
            QtCore = None
        if QtCore is not None:
            _originals[(QtCore, "QProcess")] = QtCore.QProcess
            QtCore.QProcess = _make_qprocess(QtCore)
    return True


def uninstall(resolver=None):
    """Restore the originals; with resolver, only if it is still the one in use."""
    global _resolver
    with _lock:
        if resolver is not None and resolver is not _resolver:
            return
        for (module, name), original in _originals.items():
            setattr(module, name, original)
        _originals.clear()
        _resolver = None
