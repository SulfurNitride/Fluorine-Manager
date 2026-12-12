"""Reports what a plugin sees of a mod folder shipped as skse/plugins (lowercase).

The test copies this next to the mods folder it builds (os.environ is fixed once
the embedded interpreter starts, so it can't carry the path)."""
import os
from pathlib import Path

import mobase


class CaseFoldProbe(mobase.IPlugin):
    def __init__(self, report: str):
        super().__init__()
        self._report = report

    def init(self, organizer: mobase.IOrganizer) -> bool:
        return True

    def author(self) -> str:
        return "Test"

    def name(self) -> str:
        return self._report

    def description(self) -> str:
        return "Case-insensitive path fixture"

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo("1.0.0")


def createPlugin() -> mobase.IPlugin:
    mod = Path(__file__).resolve().parent / "mods" / "Lock Variations"
    plugins = mod / "SKSE" / "Plugins"
    resolved = mobase.resolvePathCaseInsensitive(plugins / "PO3_TEST.DLL")
    report = (f"dir={plugins.is_dir()} "
              f"file={(plugins / 'po3_Test.dll').is_file()} "
              f"resolved={os.path.relpath(resolved, mod)}")
    return CaseFoldProbe(report)
