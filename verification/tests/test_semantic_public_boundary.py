import importlib.util
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[2]
PUBLIC_HEADERS = ROOT / "runtime/semantic/include/canvas/semantic"
BOUNDARY_SCRIPT = ROOT / "tools/check_runtime_boundaries.py"
SPEC = importlib.util.spec_from_file_location("runtime_boundaries", BOUNDARY_SCRIPT)
assert SPEC and SPEC.loader
boundary = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(boundary)


BYTE_VECTOR = re.compile(r"(?:std::)?vector\s*<\s*(?:std::)?uint8_t")
RICH_TEXT_DELTA = re.compile(r"^struct RichTextDelta final \{\n(?P<body>.*?)^\};", re.M | re.S)
RICH_TEXT_DIGEST = re.compile(
    r"^[ \t]*std::vector<std::uint8_t> expected_state_digest\{\};$", re.M
)


def find_opaque_leaf_bytes(header_name, text):
    if header_name == "object_content.hpp":
        # FC02_SEMANTIC_CONTRACT.md specifies this operation precondition as a
        # 32-byte digest. It is not a value in the ObjectContent leaf variants.
        delta = RICH_TEXT_DELTA.search(text)
        if delta:
            start, end = delta.span("body")
            body = RICH_TEXT_DIGEST.sub("", delta["body"], count=1)
            text = text[:start] + body + text[end:]
    return BYTE_VECTOR.search(text)


class SemanticPublicBoundaryTest(unittest.TestCase):
    def test_old_semantic_revision_is_not_a_public_contract(self):
        self.assertFalse((PUBLIC_HEADERS / "semantic_revision.hpp").exists())
        for header in PUBLIC_HEADERS.glob("*.hpp"):
            self.assertNotIn("SemanticRevision", header.read_text(encoding="utf-8"))

    def test_semantic_read_view_is_a_supported_public_contract(self):
        header = PUBLIC_HEADERS / "semantic_read_view.hpp"
        self.assertTrue(header.is_file(), "SemanticReadView public header is required")
        text = header.read_text(encoding="utf-8")
        self.assertIn("SemanticReadView", text)
        self.assertIn("SemanticGeneration", text)
        self.assertNotIn("ObjectStoreMutator", text)
        self.assertNotIn("OperationEngine", text)

    def test_public_semantic_headers_do_not_leak_derived_or_platform_layers(self):
        forbidden = ("RuntimeScene", "Skia", "Arc", "jni.h", "UIKit", "windows.h", "emscripten/")
        for header in PUBLIC_HEADERS.glob("*.hpp"):
            text = header.read_text(encoding="utf-8")
            for token in forbidden:
                self.assertNotIn(token, text, f"{header.relative_to(ROOT)} leaks {token}")

    def test_runtime_boundary_checker_explicitly_rejects_derived_scene_and_arc_symbols(self):
        patterns = boundary.FORBIDDEN_CONTRACT_PATTERNS
        self.assertIsNotNone(patterns["derived scene"].search("RuntimeScene"))
        self.assertIsNotNone(patterns["Arc"].search("ArcCanonicalToken"))

    def test_derived_scene_rule_applies_only_to_semantic_public_headers(self):
        scene_header = ROOT / "runtime/scene/include/canvas/scene/scene.hpp"
        semantic_header = PUBLIC_HEADERS / "change_set.hpp"
        scene_failures = boundary.check_files(
            [scene_header], boundary.FORBIDDEN_CONTRACT_PATTERNS, ROOT
        )
        semantic_failures = boundary.check_files(
            [semantic_header], boundary.FORBIDDEN_CONTRACT_PATTERNS, ROOT
        )
        self.assertFalse(any("derived scene" in failure for failure in scene_failures))
        self.assertFalse(any("derived scene" in failure for failure in semantic_failures))

    def test_g1_hosted_workflow_runs_reconciliation_regressions(self):
        workflow = (ROOT / ".github/workflows/g1-semantic-codec.yml").read_text(encoding="utf-8")
        self.assertIn("bash .github/routing/semantic-check.sh", workflow)
        workflow += (ROOT / ".github/routing/semantic-check.sh").read_text()
        self.assertIn("verification.tests.test_semantic_public_boundary", workflow)
        self.assertIn("verification.tests.test_g1_01r_evidence", workflow)

    def test_object_record_leaf_values_are_typed_and_not_opaque_blobs(self):
        contracts = {
            "property_value.hpp": "PropertyValue",
            "object_content.hpp": "ObjectContent",
            "erase_mask.hpp": "EraseMaskGeometry",
        }
        for name, type_name in contracts.items():
            text = (PUBLIC_HEADERS / name).read_text(encoding="utf-8")
            self.assertIn(type_name, text)
            self.assertIn("std::variant", text)
            self.assertNotIn("SemanticValue", text)
            self.assertIsNone(find_opaque_leaf_bytes(name, text), name)

    def test_only_the_rich_text_delta_digest_is_exempt(self):
        header = "object_content.hpp"
        text = (PUBLIC_HEADERS / header).read_text(encoding="utf-8")
        digest = "    std::vector<std::uint8_t> expected_state_digest{};"
        self.assertIn(digest, text)
        self.assertIsNone(find_opaque_leaf_bytes(header, text))

        leaf = "struct OpaqueLeaf final {\n" + digest + "\n};"
        other_delta_field = text.replace(
            digest, digest + "\n    std::vector<std::uint8_t> opaque{};", 1
        )
        for invalid in (text + "\n" + leaf, other_delta_field):
            with self.subTest(invalid=invalid[-120:]):
                self.assertIsNotNone(find_opaque_leaf_bytes(header, invalid))
        self.assertIsNotNone(find_opaque_leaf_bytes("property_value.hpp", text))


if __name__ == "__main__":
    unittest.main()
