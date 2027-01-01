"""Current schema reproducibility must not overwrite historical G1 evidence."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

from verification.tools import descriptor_refreeze_diff as descriptor
from verification.tools import validate_semantic_contract as contract

ROOT = Path(__file__).resolve().parents[2]
DIRECTORY = ROOT / "schema/axiom/v1/descriptor"


class CurrentSemanticDescriptorTest(unittest.TestCase):
    def assert_historical_enums(self, original, current):
        before={e.name:e for e in original.enums};after={e.name:e for e in current.enums}
        self.assertEqual(set(after)-set(before), {"PatternKind"} if original.name.endswith("/paint.proto") else set())
        additions = {
            "PropertyValueKind": (("PROPERTY_VALUE_SKETCH_STYLE_V1",8),("PROPERTY_VALUE_CORNER_STYLE_V1",9)),
            "ConnectorDecorationValue": (("CONNECTOR_DECORATION_OPEN_ARROW",3),
                ("CONNECTOR_DECORATION_CIRCLE",4),("CONNECTOR_DECORATION_DIAMOND",5)),
            "ConnectorRouting": (("CONNECTOR_ROUTING_CURVED",3),),
        }
        for name, enum in before.items():
            expected=enum.values+additions.get(name, ())
            self.assertEqual(after[name].values,expected)
        if "PatternKind" in after:self.assertEqual(after["PatternKind"].values,(("PATTERN_INVALID",0),("PATTERN_DIAGONAL",1),("PATTERN_CROSSHATCH",2)))

    def test_historical_freeze_retains_its_exact_identity(self):
        self.assertEqual(
            contract.validate_descriptor_hash(ROOT, "descriptor.lock"),
            "8c1da1c19b754f9345472f96452e58505ebd18c0874b04480e378eb95a38654d",
        )

    def test_current_lock_hash_matches_its_artifact(self):
        contract.validate_descriptor_hash(ROOT, "descriptor.current")

    def test_compact_width_limits_use_additive_tags(self):
        files = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        file = files["auditoryworks/axiom/v1/compact_stroke.proto"]
        config = next(message for message in file.messages if message.name == "CompactBrushConfig")
        self.assertEqual({field.number: field.name for field in config.fields if field.number >= 31},
                         {31: "min_width_ratio", 32: "max_width_ratio"})

    def test_existing_message_fields_and_enums_are_preserved(self):
        before = descriptor.parse_descriptor((DIRECTORY / "descriptor.lock.pb").read_bytes())
        after = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        self.assertTrue(before.keys() <= after.keys())
        for name, original in before.items():
            with self.subTest(file=name):
                current = after[name]
                self.assert_historical_enums(original,current)
                messages = {message.name: message for message in current.messages}
                for message in original.messages:
                    self.assertIn(message.name, messages)
                    for field in message.fields:
                        self.assertIn(field, messages[message.name].fields)

    def test_additions_are_limited_to_accepted_feature_extensions(self):
        before = descriptor.parse_descriptor((DIRECTORY / "descriptor.lock.pb").read_bytes())
        after = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        new_messages = {}
        extra_fields = {}
        for name, current in after.items():
            original = {message.name: message for message in before[name].messages} if name in before else {}
            added = {message.name for message in current.messages} - original.keys()
            if added:
                new_messages[Path(name).name] = added
            for message in current.messages:
                if message.name in original:
                    fields = set(message.fields) - set(original[message.name].fields)
                    if fields:
                        extra_fields[(Path(name).name, message.name)] = {field.number for field in fields}
        self.assertEqual(new_messages, {
            "paint.proto": {"PatternFillV1", "SketchStyleV1", "CornerStyleV1"},
            "compact_stroke.proto": {"CompactBrushConfig", "CompactStrokeContent"},
            "document_background.proto": {"DocumentBackgroundV1", "SetDocumentBackgroundOp"},
            "table.proto": {"TableAxis", "TableCell", "TableGridStyle", "TableContent", "EditTableOp"},
            "section.proto": {"SectionContent"},
            "container_operations.proto": {
                "ContainerStructuralExpectation", "ContainerChildExpectation", "ContainerChildrenExpectation",
                "ContainerTopologyGuard", "ContainerRelocation", "ContainerOrderOnlyEdit",
                "IntroduceWrappersEffect", "ReleaseWrappersEffect", "RelocateObjectsEffect",
                "EditContainerTopologyOp", "SectionContentEdit", "SetSectionContentOp",
            },
            "rich_text.proto": {"RichTextLayoutV2", "RichTextStateV2", "SetRichTextLayoutStep", "RestoreRichTextStateStep"},
            "operation.proto": {"ResourceExpectation", "ReactivateResource", "UpdateResourceManifestOp", "SetShapeKindOp"},
            "snapshot.proto": {"FontResourceMetadataV2", "ImageResourceMetadataV1", "FontResourceMetadataV1",
                "BrushResourceMetadataV1", "ResourceManifestEntry", "ResourceManifestTombstone",
                "ResourceManifest", "RecoveryFrontierV1", "CapabilityRequirementsV1"},
        })
        self.assertEqual(extra_fields, {
            ("paint.proto", "NoFill"): {1},
            ("paint.proto", "NoStroke"): {1, 2},
            ("paint.proto", "FillStyleValue"): {3},
            ("connector.proto", "ConnectorContent"): {4},
            ("property.proto", "PropertyValue"): {8,9},
            ("operation.proto", "OperationPayload"): {16, 17, 18, 19, 20, 21},
            ("object.proto", "ObjectContent"): {12, 13, 14},
            ("object.proto", "ShapeContent"): {4},  # Existing FC02 label; accepted M01 BASE-01 source alignment.
            ("rich_text.proto", "TextStyle"): {7},
            ("rich_text.proto", "ParagraphStyle"): {5},
            ("rich_text.proto", "RichTextContent"): {2},
            ("rich_text.proto", "RichTextStep"): {7, 8},
            ("rich_text.proto", "RichTextDelta"): {3},
            ("snapshot.proto", "DocumentSnapshot"): set(range(4, 12)),
        })

    def test_fc08_baseline_is_preserved_with_documented_additions(self):
        expected = descriptor.parse_descriptor((ROOT / "tests/fc08/fixtures/descriptor.pb").read_bytes())
        actual = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        self.assertEqual(set(actual) - set(expected), {
            "auditoryworks/axiom/v1/document_background.proto", "auditoryworks/axiom/v1/table.proto",
            "auditoryworks/axiom/v1/compact_stroke.proto"})
        # Preserve the independently accepted FC08 artifact; compare every
        # original field and enum, allowing only the explicitly accepted tags.
        allowed = {("paint.proto", "NoFill"): {1}, ("paint.proto", "NoStroke"): {1, 2},
                   ("paint.proto", "FillStyleValue"): {3}, ("property.proto", "PropertyValue"): {8,9}, ("operation.proto", "OperationPayload"): {19, 20, 21},
                   ("object.proto", "ObjectContent"): {13,14},
                   ("connector.proto", "ConnectorContent"): {4},
                   ("snapshot.proto", "DocumentSnapshot"): {11}}
        for filename, original in expected.items():
            current = actual[filename]
            self.assert_historical_enums(original,current)
            messages = {m.name: m for m in current.messages}
            self.assertEqual(set(messages)-{m.name for m in original.messages}, {"PatternFillV1","SketchStyleV1","CornerStyleV1"} if filename.endswith("/paint.proto") else {"FontResourceMetadataV2"} if filename.endswith("/snapshot.proto") else {"SetShapeKindOp"} if filename.endswith("/operation.proto") else set())
            for message in original.messages:
                self.assertTrue(set(message.fields) <= set(messages[message.name].fields))
                additions = set(messages[message.name].fields) - set(message.fields)
                self.assertEqual({field.number for field in additions},
                                 allowed.get((Path(filename).name, message.name), set()))

    def test_retained_shape_paint_wire_signature(self):
        current = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        paint = current["auditoryworks/axiom/v1/paint.proto"]
        fields = {m.name: [(f.name, f.number, f.label, f.type, f.type_name, f.oneof_index)
                           for f in m.fields] for m in paint.messages}
        color = ("retained_color", 1, 1, 11, ".auditoryworks.axiom.v1.ColorValue", None)
        self.assertEqual(fields["NoFill"], [color])
        self.assertEqual(fields["NoStroke"], [color, ("retained_width", 2, 1, 1, "", None)])

    def test_shape_kind_wire_signature_and_protocol_descriptor_match(self):
        current = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        protocol = descriptor.parse_descriptor((ROOT / "sdk/protocol/descriptor.pb").read_bytes())
        self.assertTrue(protocol.keys() <= current.keys())
        for name, signature in protocol.items():
            self.assertEqual(current[name], signature, name)
        operation = current["auditoryworks/axiom/v1/operation.proto"]
        messages = {message.name: message for message in operation.messages}
        fields = messages["SetShapeKindOp"].fields
        self.assertEqual([(f.name, f.number, f.label, f.type, f.type_name, f.oneof_index) for f in fields], [
            ("object_id", 1, 1, 11, ".auditoryworks.axiom.v1.Id128", None),
            ("expected_kind", 2, 1, 13, "", None),
            ("replacement_kind", 3, 1, 13, "", None),
        ])
        payload = next(f for f in messages["OperationPayload"].fields if f.number == 21)
        self.assertEqual((payload.name, payload.label, payload.type, payload.type_name, payload.oneof_index),
                         ("set_shape_kind", 1, 11, ".auditoryworks.axiom.v1.SetShapeKindOp", 0))

    def test_corrupt_current_or_historical_artifacts_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "schema/axiom/v1/descriptor"
            output.mkdir(parents=True)
            for name in ("descriptor.lock", "descriptor.current"):
                with self.subTest(descriptor=name):
                    (output / f"{name}.sha256").write_bytes((DIRECTORY / f"{name}.sha256").read_bytes())
                    (output / f"{name}.pb").write_bytes((DIRECTORY / f"{name}.pb").read_bytes() + b"corrupt")
                    with self.assertRaisesRegex(SystemExit, "hash mismatch"):
                        contract.validate_descriptor_hash(root, name)

    @unittest.skipUnless(os.environ.get("AXIOM_PROTOC"), "resolver-emitted AXIOM_PROTOC required")
    def test_unlocked_source_schema_is_rejected_by_real_generation(self):
        with tempfile.TemporaryDirectory(prefix="axiom schema with spaces ") as directory:
            root = Path(directory)
            proto = root / "schema/axiom/v1/proto"
            shutil.copytree(ROOT / "schema/axiom/v1/proto", proto)
            shutil.copytree(DIRECTORY, root / "schema/axiom/v1/descriptor")
            seed = Path("verification/corpus/semantic/v1/suites/seed-v0.1.json")
            (root / seed).parent.mkdir(parents=True)
            shutil.copyfile(ROOT / seed, root / seed)
            with (proto / "auditoryworks/axiom/v1/common.proto").open("a", encoding="utf-8") as source:
                source.write("\nmessage UnapprovedDescriptorProbe { uint32 value = 1; }\n")
            result = subprocess.run([
                sys.executable, str(ROOT / "verification/tools/validate_semantic_contract.py"),
                "--root", str(root), "--protoc", os.environ["AXIOM_PROTOC"],
            ], text=True, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("current descriptor is not reproducible", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
