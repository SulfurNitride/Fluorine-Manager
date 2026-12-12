"""Case-insensitive file access for Python plugins, inside the instance's folders.

Plugins are written for Windows, where `SKSE/Plugins` and `skse/plugins` are the
same folder. On Linux they aren't, so a plugin that probes a mod folder by its
canonical spelling misses a mod that shipped it in another case.

This wraps the os/io calls that pathlib, os.path, open() and shutil go through:

* A lookup that fails with FileNotFoundError is retried once with each path
  component matched case-insensitively against what is on disk.
* A call that creates something (open for writing, mkdir, rename's target)
  lands on an existing case variant if there is one, as it would on Windows,
  instead of creating a second spelling beside it.

Only absolute paths under the roots the host reports are touched (mods,
overwrite, profiles, game folders); everything else keeps POSIX behaviour.
An exact match always wins; between several case variants, the first in sorted
order does, so the choice is stable. Set FLUORINE_PLUGIN_CASEFOLD=0 to disable.
"""

import builtins
import io
import logging
import os
import threading

__all__ = ["install", "uninstall", "resolve", "installed"]

log = logging.getLogger("fluorine.casefold")

_lock = threading.RLock()
_originals = {}
_roots_provider = None
_listings = {}  # dir -> (mtime_ns, {casefolded name: sorted names})
_logged = 0
_LOG_LIMIT = 50

# Captured at import, before install() wraps them, so the resolver never recurses.
_orig_stat = os.stat
_orig_lstat = os.lstat
_orig_listdir = os.listdir


def _roots():
    provider = _roots_provider
    if provider is None:
        return ()
    try:
        roots = provider() or ()
    except Exception:  # The host is mid-switch or gone; act as if unscoped.
        return ()
    roots = (os.path.normpath(r) for r in roots if isinstance(r, str) and os.path.isabs(r))
    return [r for r in roots if r != "/"]  # Never widen the scope to everything.


def _root_for(path):
    """The longest root containing path, or None."""
    best = None
    for root in _roots():
        if path == root or path.startswith(root.rstrip("/") + "/"):
            if best is None or len(root) > len(best):
                best = root
    return best


def _entries(directory):
    """Case-folded name -> real names in directory, cached until it changes."""
    try:
        mtime = _orig_stat(directory).st_mtime_ns
    except OSError:
        return None
    with _lock:
        cached = _listings.get(directory)
        if cached is not None and cached[0] == mtime:
            return cached[1]
    try:
        names = _orig_listdir(directory)
    except OSError:
        return None
    folded = {}
    for name in sorted(names):
        folded.setdefault(name.casefold(), []).append(name)
    with _lock:
        if len(_listings) > 4096:
            _listings.clear()
        _listings[directory] = (mtime, folded)
    return folded


def _exists(path):
    try:
        _orig_lstat(path)
        return True
    except OSError:
        return False


def _match(directory, name):
    """The on-disk spelling of name in directory: exact first, else first sorted."""
    if _exists(os.path.join(directory, name)):
        return name
    entries = _entries(directory)
    if not entries:
        return None
    variants = entries.get(name.casefold())
    return variants[0] if variants else None


def _resolve(path, for_create):
    """Case-resolve an absolute, normalised path under a root.

    Returns the path as it exists on disk, or None. With for_create, the last
    component may be missing (it is kept as given) once its parent resolves.
    """
    root = _root_for(path)
    if root is None:
        return None
    rest = path[len(root):].strip("/")
    current = root
    parts = rest.split("/") if rest else []
    for index, part in enumerate(parts):
        found = _match(current, part)
        if found is None:
            if for_create and index == len(parts) - 1:
                found = part
            else:
                return None
        current = os.path.join(current, found)
    return current


def resolve(path):
    """Public helper: path's on-disk spelling under the roots, else path unchanged."""
    text = _as_text(path)
    if text is None:
        return path
    resolved = _resolve(text, for_create=False)
    return resolved if resolved is not None else path


def _as_text(path):
    """An absolute, normalised str for a str/PathLike path, else None (fds, bytes)."""
    if isinstance(path, int):
        return None
    try:
        path = os.fspath(path)
    except TypeError:
        return None
    if not isinstance(path, str) or not path:
        return None
    return os.path.normpath(os.path.abspath(path))


def _note(original, resolved):
    global _logged
    if _logged < _LOG_LIMIT:
        _logged += 1
        log.debug("case-insensitive match: %s -> %s", original, resolved)


def _lookup_retry(fn, path_arg=0):
    """Retry fn with a case-resolved path when it fails with FileNotFoundError."""

    def wrapper(*args, **kwargs):
        try:
            return fn(*args, **kwargs)
        except (FileNotFoundError, NotADirectoryError):
            if kwargs.get("dir_fd") is not None or len(args) <= path_arg:
                raise
            text = _as_text(args[path_arg])
            resolved = text and _resolve(text, for_create=False)
            if not resolved or resolved == text:
                raise
            _note(text, resolved)
            args = list(args)
            args[path_arg] = resolved
            return fn(*args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = getattr(fn, "__name__", "wrapper")
    wrapper.__doc__ = getattr(fn, "__doc__", None)
    return wrapper


def _create_target(path):
    """For a path about to be created: an existing case variant, or the path with
    its parent case-resolved; None to leave the call alone."""
    text = _as_text(path)
    if text is None or _exists(text):
        return None
    resolved = _resolve(text, for_create=True)
    if not resolved or resolved == text:
        return None
    _note(text, resolved)
    return resolved


def _creating(fn, path_arg=0):
    """Point fn at an existing case variant (or a case-resolved parent) first."""

    def wrapper(*args, **kwargs):
        if kwargs.get("dir_fd") is None and len(args) > path_arg:
            resolved = _create_target(args[path_arg])
            if resolved is not None:
                args = list(args)
                args[path_arg] = resolved
        return fn(*args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = getattr(fn, "__name__", "wrapper")
    wrapper.__doc__ = getattr(fn, "__doc__", None)
    return wrapper


def _wrap_open(fn):
    """open()/io.open(): reads retry on a miss; writes reuse an existing variant."""
    read_only = _lookup_retry(fn)
    create = _creating(fn)

    def wrapper(file, mode="r", *args, **kwargs):
        mode_text = mode if isinstance(mode, str) else "r"
        if any(flag in mode_text for flag in "wax+"):
            return create(file, mode, *args, **kwargs)
        return read_only(file, mode, *args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = getattr(fn, "__name__", "open")
    wrapper.__doc__ = getattr(fn, "__doc__", None)
    return wrapper


def _wrap_os_open(fn):
    read_only = _lookup_retry(fn)
    create = _creating(fn)

    def wrapper(path, flags, *args, **kwargs):
        if flags & os.O_CREAT:
            return create(path, flags, *args, **kwargs)
        return read_only(path, flags, *args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = "open"
    return wrapper


def _wrap_rename(fn):
    """rename/replace: the source is looked up, the target is created."""
    source = _lookup_retry(fn)

    def wrapper(src, dst, *args, **kwargs):
        if kwargs.get("src_dir_fd") is None and kwargs.get("dst_dir_fd") is None:
            resolved = _create_target(dst)
            if resolved is not None:
                dst = resolved
        return source(src, dst, *args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = getattr(fn, "__name__", "rename")
    return wrapper


def _wrap_access(fn):
    def wrapper(path, mode, *args, **kwargs):
        if fn(path, mode, *args, **kwargs):
            return True
        if kwargs.get("dir_fd") is not None:
            return False
        text = _as_text(path)
        if text is None or _exists(text):
            return False
        resolved = _resolve(text, for_create=False)
        return bool(resolved) and resolved != text and fn(resolved, mode, *args, **kwargs)

    wrapper.__wrapped__ = fn
    wrapper.__name__ = "access"
    return wrapper


_LOOKUPS = ("stat", "lstat", "listdir", "scandir", "chmod", "utime", "readlink",
            "unlink", "remove", "rmdir", "truncate")


def installed():
    return bool(_originals)


def install(roots_provider):
    """Enable the wrappers; roots_provider() returns the folders they apply to."""
    global _roots_provider
    if os.environ.get("FLUORINE_PLUGIN_CASEFOLD", "1").strip().lower() in ("0", "false", "off", "no"):
        log.info("case-insensitive plugin file access disabled by FLUORINE_PLUGIN_CASEFOLD")
        return False
    with _lock:
        _roots_provider = roots_provider
        if _originals:
            return True
        for name in _LOOKUPS:
            fn = getattr(os, name, None)
            if fn is not None:
                _originals[(os, name)] = fn
                setattr(os, name, _lookup_retry(fn))
        _originals[(os, "open")] = os.open
        os.open = _wrap_os_open(os.open)
        _originals[(os, "mkdir")] = os.mkdir
        os.mkdir = _creating(os.mkdir)
        for name in ("rename", "replace"):
            _originals[(os, name)] = getattr(os, name)
            setattr(os, name, _wrap_rename(getattr(os, name)))
        _originals[(os, "access")] = os.access
        os.access = _wrap_access(os.access)
        _originals[(io, "open")] = io.open
        _originals[(builtins, "open")] = builtins.open
        wrapped_open = _wrap_open(io.open)
        io.open = wrapped_open
        builtins.open = wrapped_open
    return True


def uninstall(roots_provider=None):
    """Restore the originals; with roots_provider, only if it is still the one in
    use (so a host tearing down late can't undo its successor's install)."""
    global _roots_provider
    with _lock:
        if roots_provider is not None and roots_provider is not _roots_provider:
            return
        for (module, name), fn in _originals.items():
            setattr(module, name, fn)
        _originals.clear()
        _listings.clear()
        _roots_provider = None
