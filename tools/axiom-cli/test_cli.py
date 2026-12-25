import copy
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
import struct

EXE = sys.argv.pop(1)
SHAPE = {"id": "1" * 32, "kind": "shape", "transform": [1, 0, 0, 1, 2, 3],
         "shape": "rectangle", "width": 20, "height": 30,
         "style": {"fill": [1, 0, 0, 1], "stroke": [0, 0, 0, 1],
                   "fillEnabled": True, "strokeEnabled": True, "strokeWidth": 1, "opacity": 1}}
STROKE = {"id": "2" * 32, "kind": "roundStroke", "transform": [1, 0, 0, 1, 0, 0],
          "brush": {"size": 2, "color": [0, 0, 0, 1], "opacity": 1, "roundMode": 1, "pressureSource": 1},
          "seed": "18446744073709551615", "knots": [[1, 2, 65535], [3, 4, 0]]}


class Cli(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.scene = self.root / "scene.json"
        self.value = {"version": 1, "objects": [SHAPE, STROKE]}
        self.scene.write_text(json.dumps(self.value), encoding="utf-8")

    def run_cli(self, *args, data=None, status=0):
        r = subprocess.run([EXE, "scene", *map(str, args)], input=data, capture_output=True)
        self.assertEqual(r.returncode, status, r.stderr.decode())
        if status:
            self.assertEqual(r.stdout, b"")
            return json.loads(r.stderr)
        return r

    def test_validate_query_and_stdin(self):
        self.run_cli("validate", self.scene, "--json")
        r = self.run_cli("query", "-", "--kind", "roundStroke", data=self.scene.read_bytes())
        self.assertEqual(json.loads(r.stdout)["objects"], [STROKE])

    def test_patch_complete_before_and_no_overwrite(self):
        changes = self.root / "changes.json"
        after = copy.deepcopy(SHAPE)
        after["transform"][4] = 50
        changes.write_text(json.dumps([{"action": "update", "before": SHAPE, "after": after}]))
        out = self.root / "out.json"
        self.run_cli("patch", self.scene, "--changes", changes, "--output", out)
        self.assertEqual(json.loads(out.read_text())["objects"], [after, STROKE])
        self.run_cli("patch", self.scene, "--changes", changes, "--output", out, status=4)
        self.assertEqual(json.loads(out.read_text())["objects"], [after, STROKE])
        broken = copy.deepcopy(SHAPE)
        broken["style"]["opacity"] = 0.5
        changes.write_text(json.dumps([{"action": "update", "before": broken, "after": after}]))
        missing = self.root / "missing.json"
        self.assertEqual(self.run_cli("patch", self.scene, "--changes", changes, "--output", missing, status=4)["code"], "CONFLICT")
        self.assertFalse(missing.exists())

    def test_no_symlink_follow_or_partial_output(self):
        target = self.root / "target"
        link = self.root / "link"
        if os.name == "nt":
            target.mkdir()
            subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", str(link), str(target)],
                           check=True, capture_output=True)
            target = target / "marker"
        else:
            link.symlink_to(target)
        target.write_text("untouched")
        self.run_cli("new", "--output", link, status=4)
        self.assertEqual(target.read_text(), "untouched")
        if os.name == "nt":
            self.assertTrue(link.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT)
        else:
            self.assertTrue(link.is_symlink())
        self.assertFalse(any(self.root.glob(".axiom-cli-*")))

    @unittest.skipUnless(os.environ.get("AXIOM_TEST_NATIVE"), "Native SDK required")
    def test_unicode_paths_and_binary_stdout(self):
        directory = self.root / "\u753b\u677f with space"
        directory.mkdir()
        empty = directory / "\u7a7a.json"
        edited = directory / "\u5df2\u4fee\u6539.json"
        changes = directory / "changes.json"
        png = directory / "preview.png"
        self.run_cli("new", "--output", empty)
        changes.write_text(json.dumps([{"action": "add", "after": SHAPE}]))
        self.run_cli("patch", empty, "--changes", changes, "--output", edited)
        self.assertEqual(json.loads(empty.read_bytes())["objects"], [])
        self.assertEqual(json.loads(self.run_cli("query", edited).stdout)["objects"], [SHAPE])
        self.run_cli("render", edited, "--bounds", "0,0,100,100", "--output", png)
        streamed = self.run_cli("render", edited, "--bounds", "0,0,100,100", "--output", "-").stdout
        self.assertEqual(streamed, png.read_bytes())
        self.assertEqual(streamed[:8], b"\x89PNG\r\n\x1a\n")

    @unittest.skipUnless(shutil.which("node"), "Project helper requires Node")
    def test_project_helper_preserves_arguments_and_exit(self):
        helper = self.root / "\u63a2\u9488 helper.mjs"
        helper.write_text("process.stdout.write(JSON.stringify(process.argv.slice(2))); process.exitCode = 7;\n",
                          encoding="utf-8")
        args = ["scene with space", "\u4e2d\u6587", 'embedded "quote"', "path with trailing slash\\", ""]
        result = subprocess.run([EXE, "project", *args], capture_output=True,
                                env={**os.environ, "AXIOM_CLI_PROJECT_HELPER": str(helper)})
        self.assertEqual(result.returncode, 7, result.stderr)
        self.assertEqual(json.loads(result.stdout), args)

    def test_rejects_invalid_scene(self):
        for bad in [b'{"version":1,"version":1,"objects":[]}', b'{"version":1,"objects":[', b'\xff']:
            self.run_cli("validate", "-", data=bad, status=2)
        for modify in (lambda s: s["objects"].append(copy.deepcopy(SHAPE)),
                       lambda s: s["objects"][0].update(extra=True),
                       lambda s: s["objects"][1].update(seed="18446744073709551616")):
            s = copy.deepcopy(self.value)
            modify(s)
            self.run_cli("validate", "-", data=json.dumps(s).encode(), status=2)

    def test_rejects_dangling_connector_and_bad_before(self):
        connector = {"id": "3" * 32, "kind": "connector", "transform": [1, 0, 0, 1, 0, 0],
                     "start": {"objectId": "4" * 32}, "end": {"point": [0, 0]}, "routing": 1,
                     "bend": 0, "startMarker": 1, "endMarker": 1, "style": {"stroke": None, "opacity": 1}}
        scene = {"version": 1, "objects": [connector]}
        self.assertEqual(self.run_cli("validate", "-", data=json.dumps(scene).encode(), status=2)["code"], "DANGLING_REFERENCE")
        changes = self.root / "changes.json"
        changes.write_text(json.dumps([{"action": "remove", "before": {"id": SHAPE["id"]}}]))
        self.run_cli("patch", self.scene, "--changes", changes, "--output", self.root / "out", status=2)
        self.assertFalse((self.root / "out").exists())

    def test_render_failure_does_not_publish(self):
        out = self.root / "image.png"
        # An SDK-less build must fail closed; a native build may render successfully.
        r = subprocess.run([EXE, "scene", "render", str(self.scene), "--bounds", "0,0,100,100", "--output", str(out)], capture_output=True)
        if os.environ.get("AXIOM_TEST_NATIVE"):
            self.assertEqual(r.returncode, 0, r.stderr.decode())
        if r.returncode:
            self.assertEqual(r.stdout, b"")
            self.assertFalse(out.exists())
            self.assertFalse(json.loads(r.stderr)["ok"])
        else:
            image = out.read_bytes()
            self.assertTrue(image.startswith(b"\x89PNG\r\n\x1a\n"))
            self.assertEqual(struct.unpack(">II", image[16:24]), (100, 100))
            self.assertGreater(len(image), 100)

    @unittest.skipUnless(os.environ.get("AXIOM_TEST_NATIVE"), "Native SDK required")
    def test_connector_import_and_unsupported_transform(self):
        connector = {"id": "3" * 32, "kind": "connector", "transform": [1, 0, 0, 1, 0, 0],
                     "start": {"point": [0, 0]}, "end": {"point": [50, 50]}, "routing": 1,
                     "bend": 0, "startMarker": 1, "endMarker": 1, "style": {"stroke": None, "opacity": 1}}
        self.scene.write_text(json.dumps({"version": 1, "objects": [SHAPE, connector]}))
        out = self.root / "connector.png"
        self.run_cli("render", self.scene, "--bounds", "0,0,100,100", "--output", out)
        self.assertTrue(out.read_bytes().startswith(b"\x89PNG"))
        shape = copy.deepcopy(SHAPE)
        shape["transform"][0] = 2
        self.scene.write_text(json.dumps({"version": 1, "objects": [shape]}))
        self.run_cli("render", self.scene, "--bounds", "0,0,100,100", "--output", self.root / "bad.png", status=3)
        self.assertFalse((self.root / "bad.png").exists())

    @unittest.skipUnless(os.environ.get("AXIOM_TEST_NATIVE"), "Native SDK required")
    def test_text_font_resource(self):
        text = {"id": "4" * 32, "kind": "text", "transform": [1, 0, 0, 1, 4, 5],
                "content": "Hello", "width": 80, "fontId": "bd33d3f01e91dea357eb3d95bbcfd0f5"}
        self.scene.write_text(json.dumps({"version": 1, "objects": [text]}))
        self.run_cli("render", self.scene, "--bounds", "0,0,100,100", "--output", self.root / "text.png")
        text["fontId"] = "f" * 32
        self.scene.write_text(json.dumps({"version": 1, "objects": [text]}))
        out = self.root / "missing-font.png"
        result = subprocess.run([EXE, "scene", "render", str(self.scene), "--bounds", "0,0,100,100", "--output", str(out)], capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b"")
        self.assertFalse(out.exists())

    @unittest.skipUnless(os.environ.get("AXIOM_TEST_NATIVE"), "Native SDK required")
    def test_native_patch_add_style_delete_and_unsupported(self):
        changed = copy.deepcopy(SHAPE)
        changed["style"]["fill"] = [0, 1, 0, 1]
        new = copy.deepcopy(SHAPE)
        new["id"] = "5" * 32
        changes = [{"action": "update", "before": SHAPE, "after": changed},
                   {"action": "remove", "before": STROKE},
                   {"action": "add", "after": new}]
        change_path = self.root / "changes.json"
        change_path.write_text(json.dumps(changes))
        out = self.root / "patched.json"
        self.run_cli("patch", self.scene, "--changes", change_path, "--output", out)
        self.assertEqual(json.loads(out.read_text())["objects"], [changed, new])
        changed["width"] = 99
        change_path.write_text(json.dumps([{"action": "update", "before": SHAPE, "after": changed}]))
        missing = self.root / "unsupported.json"
        self.run_cli("patch", self.scene, "--changes", change_path, "--output", missing, status=3)
        self.assertFalse(missing.exists())


if __name__ == "__main__":
    unittest.main()
