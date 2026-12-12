"""Case-insensitive file access for Python plugins (libs/plugin_python/src/runner/fluorine_casefold.py).

Plugins written for Windows probe mod folders by their canonical spelling
(e.g. po3's config updater looks for SKSE/Plugins/po3_*.dll); a mod that ships
skse/plugins must still be found, and writes must reuse the existing folder.
"""

import filecmp
import importlib.util
import io
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

SHIM = Path(__file__).resolve().parents[2] / "libs/plugin_python/src/runner/fluorine_casefold.py"
spec = importlib.util.spec_from_file_location("fluorine_casefold", SHIM)
casefold = importlib.util.module_from_spec(spec)
spec.loader.exec_module(casefold)


class CaseFoldTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = Path(self._tmp.name)
        self.mods = self.base / "mods"
        self.outside = self.base / "outside"
        self.mod = self.mods / "Lock Variations"
        (self.mod / "skse" / "plugins").mkdir(parents=True)
        (self.mod / "skse" / "plugins" / "po3_LockVariations.dll").write_bytes(b"dll")
        (self.mod / "baseobjectswapper").mkdir()
        (self.mod / "baseobjectswapper" / "a_SWAP.ini").write_text("swap")
        (self.outside / "skse").mkdir(parents=True)
        self.roots = [str(self.mods)]
        os.environ.pop("FLUORINE_PLUGIN_CASEFOLD", None)
        self.assertTrue(casefold.install(lambda: self.roots))

    def tearDown(self):
        casefold.uninstall()
        self._tmp.cleanup()

    def test_pathlib_lookups_match_any_case(self):
        plugins = self.mod / "SKSE" / "Plugins"
        self.assertTrue(plugins.is_dir())
        self.assertTrue((plugins / "po3_LockVariations.dll").is_file())
        self.assertTrue((plugins / "PO3_LOCKVARIATIONS.DLL").exists())
        self.assertEqual([p.name for p in plugins.iterdir()], ["po3_LockVariations.dll"])
        self.assertEqual(os.listdir(plugins), ["po3_LockVariations.dll"])
        self.assertTrue(os.path.isdir(str(plugins)))
        self.assertTrue(os.access(plugins / "po3_LockVariations.dll", os.R_OK))

    def test_reads_match_any_case(self):
        config = self.mod / "BaseObjectSwapper" / "a_SWAP.ini"
        self.assertEqual(config.read_text(), "swap")
        with open(str(config)) as f:
            self.assertEqual(f.read(), "swap")
        with io.open(config, "rb") as f:
            self.assertEqual(f.read(), b"swap")
        self.assertTrue(filecmp.cmp(config, self.mod / "baseobjectswapper" / "a_SWAP.ini", shallow=False))

    def test_writes_reuse_the_existing_spelling(self):
        # A new file under a differently-cased folder lands in the existing one.
        (self.mod / "BaseObjectSwapper" / "b_SWAP.ini").write_text("new")
        self.assertEqual(sorted(os.listdir(self.mod)), ["baseobjectswapper", "skse"])
        self.assertEqual((self.mod / "baseobjectswapper" / "b_SWAP.ini").read_text(), "new")

        # Overwriting a file by another spelling replaces it, as on Windows.
        (self.mod / "baseobjectswapper" / "A_swap.INI").write_text("replaced")
        self.assertEqual(sorted(os.listdir(self.mod / "baseobjectswapper")), ["a_SWAP.ini", "b_SWAP.ini"])
        self.assertEqual((self.mod / "baseobjectswapper" / "a_SWAP.ini").read_text(), "replaced")

    def test_mkdir_sees_existing_variant(self):
        (self.mod / "BaseObjectSwapper").mkdir(exist_ok=True)
        with self.assertRaises(FileExistsError):
            (self.mod / "BaseObjectSwapper").mkdir()
        os.makedirs(self.mod / "SKSE" / "Plugins" / "Extra", exist_ok=True)
        self.assertEqual(sorted(os.listdir(self.mod)), ["baseobjectswapper", "skse"])
        self.assertTrue((self.mod / "skse" / "plugins" / "Extra").is_dir())

    def test_po3_config_move(self):
        # What the config updater does when moving configs back to the mod root.
        folder = self.mod / "BaseObjectSwapper"
        for src in [f for f in folder.iterdir() if f.is_file() and f.name.endswith(".ini")]:
            dst = self.mod / src.name
            self.assertFalse(dst.exists())
            src.rename(dst)
        folder.rmdir()
        self.assertEqual(sorted(os.listdir(self.mod)), ["a_SWAP.ini", "skse"])

        # ...and forward again, into a folder it creates.
        folder.mkdir(exist_ok=True)
        (self.mod / "a_SWAP.ini").rename(folder / "a_SWAP.ini")
        shutil.copy(folder / "a_SWAP.ini", folder / "copy_SWAP.ini")
        (folder / "copy_SWAP.ini").unlink()
        self.assertEqual(os.listdir(self.mod / "BaseObjectSwapper"), ["a_SWAP.ini"])

    def test_outside_roots_stays_case_sensitive(self):
        self.assertFalse((self.outside / "SKSE").exists())
        (self.outside / "SKSE").mkdir()
        self.assertEqual(sorted(os.listdir(self.outside)), ["SKSE", "skse"])

    def test_missing_paths_still_fail_with_the_original_path(self):
        missing = self.mod / "SKSE" / "Plugins" / "nope.dll"
        self.assertFalse(missing.exists())
        with self.assertRaises(FileNotFoundError) as raised:
            missing.read_bytes()
        self.assertEqual(raised.exception.filename, str(missing))

    def test_exact_match_wins_then_sorted_first(self):
        # Two spellings can only arise from outside (as on Windows, the shim
        # itself would reuse the first), so build them unscoped.
        both = self.mods / "Both"
        self.roots = []
        (both / "Textures").mkdir(parents=True)
        (both / "textures").mkdir()
        (both / "Textures" / "upper").touch()
        (both / "textures" / "lower").touch()
        self.roots = [str(self.mods)]
        self.assertEqual(os.listdir(both / "textures"), ["lower"])
        self.assertEqual(os.listdir(both / "Textures"), ["upper"])
        self.assertEqual(os.listdir(both / "TEXTURES"), ["upper"])  # "Textures" < "textures"
        self.assertEqual(casefold.resolve(str(both / "TEXTURES" / "UPPER")), str(both / "Textures" / "upper"))
        self.assertEqual(casefold.resolve(str(both / "missing")), str(both / "missing"))

    def test_listing_cache_notices_new_entries(self):
        self.assertFalse((self.mod / "Meshes").exists())
        (self.mod / "meshes").mkdir()
        self.assertTrue((self.mod / "Meshes").is_dir())

    def test_relative_paths_under_a_root(self):
        cwd = os.getcwd()
        os.chdir(self.mod)
        try:
            self.assertTrue(Path("SKSE/Plugins/po3_LockVariations.dll").is_file())
        finally:
            os.chdir(cwd)

    def test_roots_are_read_on_each_lookup(self):
        self.roots = []
        self.assertFalse((self.mod / "SKSE").exists())
        self.roots = [str(self.mods)]
        self.assertTrue((self.mod / "SKSE").exists())

    def test_failing_roots_provider_disables_matching(self):
        casefold.install(lambda: 1 / 0)
        self.assertFalse((self.mod / "SKSE").exists())

    def test_uninstall_restores_originals(self):
        casefold.uninstall()
        self.assertIs(builtins_open(), io.open)
        self.assertFalse((self.mod / "SKSE").exists())
        self.assertFalse(casefold.installed())

    def test_uninstall_by_a_stale_host_keeps_the_current_install(self):
        old = lambda: self.roots
        new = lambda: self.roots
        casefold.install(old)
        casefold.install(new)  # An instance switch: the new host takes over.
        casefold.uninstall(old)  # The old host tears down late.
        self.assertTrue(casefold.installed())
        self.assertTrue((self.mod / "SKSE").exists())
        casefold.uninstall(new)
        self.assertFalse(casefold.installed())

    def test_env_var_disables(self):
        casefold.uninstall()
        os.environ["FLUORINE_PLUGIN_CASEFOLD"] = "0"
        try:
            self.assertFalse(casefold.install(lambda: self.roots))
            self.assertFalse((self.mod / "SKSE").exists())
        finally:
            del os.environ["FLUORINE_PLUGIN_CASEFOLD"]


def builtins_open():
    import builtins
    return builtins.open


if __name__ == "__main__":
    unittest.main(verbosity=2)
