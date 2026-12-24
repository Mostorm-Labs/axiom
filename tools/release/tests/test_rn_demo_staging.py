"""Exercise relative Demo imports after npm staging rewrites their paths."""
from pathlib import Path
import re
from tempfile import TemporaryDirectory
import unittest

from tools.release.demo_package import stage_react_native_sources


class ReactNativeDemoStagingTest(unittest.TestCase):
    def test_staged_windows_demo_imports_resolve(self):
        with TemporaryDirectory() as directory:
            output = Path(directory)
            stage_react_native_sources(Path(__file__).resolve().parents[3], output)
            live = output / "src/live-windows"
            modules = [output / "example.tsx", *live.iterdir(), *output.glob("src/windows-*.mjs")]
            for module in modules:
                source = module.read_text(encoding="utf-8")
                for specifier in re.findall(r"""(?:from\s*|import\s*\(?\s*)['"](\.[^'"]+)['"]""", source):
                    base = module.parent / specifier
                    candidates = [base, *(Path(str(base) + ext) for ext in (".ts", ".tsx", ".mjs", ".js"))]
                    with self.subTest(module=module.name, specifier=specifier):
                        self.assertTrue(any(path.is_file() and path.resolve().is_relative_to(output.resolve())
                                            for path in candidates))
