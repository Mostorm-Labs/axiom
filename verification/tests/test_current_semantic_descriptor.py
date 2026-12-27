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

    def test_design_state_outer_numbers_are_fixed(self):
        files = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        expected = {
            ("object.proto", "ObjectContent"): {15: "frame", 16: "component_instance"},
            ("operation.proto", "OperationPayload"): {21: "edit_design_state"},
            ("snapshot.proto", "DocumentSnapshot"): {12: "design_state"},
            ("design_state.proto", "DesignStateV1"): {1: "version", 2: "definitions", 3: "variables",
                4: "modes", 5: "active_mode_id", 6: "bindings", 7: "local_overrides", 8: "ranges",
                9: "document_identities", 10: "scoped_identities"},
        }
        for (filename, message_name), fields in expected.items():
            with self.subTest(message=message_name):
                file = files[f"auditoryworks/axiom/v1/{filename}"]
                message = next(item for item in file.messages if item.name == message_name)
                actual = {field.number: field.name for field in message.fields}
                for number, name in fields.items():
                    self.assertEqual(actual[number], name)

    def test_design_state_internal_wire_signatures_are_fixed(self):
        files = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        # Prefix * means repeated and ! means the shared value oneof. The
        # InstanceOverride tag 4 is unused; this does not claim it is reserved.
        expected = {
            "DesignDimension": "1:sizing:DesignSizing 2:fixed_value:double",
            "FrameChildConstraint": "1:object_id:Id128 2:width:DesignDimension 3:height:DesignDimension",
            "FrameContentV1": "1:version:u32 2:axis:DesignAxis 3:width:DesignDimension 4:height:DesignDimension 5:padding_left:double 6:padding_top:double 7:padding_right:double 8:padding_bottom:double 9:gap:double 10:main_align:DesignAlign 11:cross_align:DesignAlign 12:children:*FrameChildConstraint",
            "SourcePathElement": "1:definition_id:Id128 2:source_object_id:Id128",
            "SourcePath": "1:elements:*SourcePathElement",
            "InstanceMapping": "1:source:SourcePath 2:materialized_id:Id128",
            "InstanceOverride": "1:override_id:Id128 2:target:DesignTarget 3:action:InstanceOverrideAction 5:property_value:!PropertyValue 6:design_value:!DesignValue 7:masked_child:SourcePath",
            "ComponentInstanceContentV1": "1:version:u32 2:definition_id:Id128 3:mappings:*InstanceMapping 4:overrides:*InstanceOverride",
            "DesignValue": "1:color:!ColorValue 2:spacing:!double 3:text_style:!TextStyle",
            "TextEndpoint": "1:endpoint_id:Id128 2:paragraph_id:Id128 3:scalar_offset:u32 4:affinity:EndpointAffinity",
            "TextRange": "1:range_id:Id128 2:start:TextEndpoint 3:end:TextEndpoint",
            "TextContainer": "1:kind:TextContainerKind 2:row_id:Id128 3:column_id:Id128",
            "DesignTarget": "1:object_id:Id128 2:instance_source:SourcePath 3:kind:DesignTargetKind 4:property_field_id:u32 5:text_range_id:Id128 6:text_container:TextContainer",
            "ComponentDefinitionV1": "1:definition_id:Id128 2:revision:u64 3:root_source_id:Id128 4:source_objects:*ObjectRecord",
            "VariableV1": "1:variable_id:Id128 2:type:VariableType 3:default_value:DesignValue",
            "ModeValueV1": "1:variable_id:Id128 2:value:DesignValue",
            "ThemeModeV1": "1:mode_id:Id128 2:values:*ModeValueV1",
            "BindingV1": "1:binding_id:Id128 2:target:DesignTarget 3:variable_id:Id128",
            "LocalOverrideV1": "1:override_id:Id128 2:target:DesignTarget 3:value:DesignValue",
            "DesignIdentityKeyV1": "1:scope:DesignIdentityScope 2:id:Id128 3:owner:Id128 4:text_container:TextContainer",
            "DesignIdentityCopySourceV1": "1:source:DesignIdentityKeyV1 2:outer_instance:Id128 3:source_path:SourcePath 4:source_preimage_digest:bytes",
            "DesignIdentityOriginV1": "1:kind:DesignIdentityOriginKind 2:creation_operation:Id128 3:adoption_basis:bytes 4:initial_role:DesignIdentityRole 5:initial_owner:Id128 6:initial_path:SourcePath 7:copy_source:DesignIdentityCopySourceV1",
            "DesignIdentityRecordV1": "1:key:DesignIdentityKeyV1 2:origin:DesignIdentityOriginV1 3:role:DesignIdentityRole 4:current_owner:Id128 5:current_path:SourcePath 6:retired_by:Id128",
            "DesignStateV1": "1:version:u32 2:definitions:*ComponentDefinitionV1 3:variables:*VariableV1 4:modes:*ThemeModeV1 5:active_mode_id:Id128 6:bindings:*BindingV1 7:local_overrides:*LocalOverrideV1 8:ranges:*TextRange 9:document_identities:*DesignIdentityRecordV1 10:scoped_identities:*DesignIdentityRecordV1",
            "ObjectTransitionV1": "1:object_id:Id128 2:before:ObjectRecord 3:after:ObjectRecord",
            "DesignTextOwnerV1": "1:object_id:Id128 2:definition_id:Id128 3:container:TextContainer",
            "DesignTextRepairV1": "1:step_index:u32 2:range_id:Id128 3:action:DesignTextRepairAction 4:before:TextRange 5:after:TextRange",
            "DesignTextTransitionV1": "1:owner:DesignTextOwnerV1 2:delta:RichTextDelta 3:repairs:*DesignTextRepairV1",
            "EditDesignStateOpV1": "1:before:DesignStateV1 2:after:DesignStateV1 3:objects:*ObjectTransitionV1 4:text_transitions:*DesignTextTransitionV1 5:inverse_of_operation_id:Id128",
        }
        messages = {message.name: message for filename in ("design_value.proto", "design_state.proto")
                    for message in files[f"auditoryworks/axiom/v1/{filename}"].messages}
        self.assertEqual(set(messages), set(expected))
        scalars = {1: "double", 4: "u64", 12: "bytes", 13: "u32"}
        enum_names = {enum.name for filename in ("design_value.proto", "design_state.proto")
                      for enum in files[f"auditoryworks/axiom/v1/{filename}"].enums}
        for name, specification in expected.items():
            with self.subTest(message=name):
                actual = []
                for field in messages[name].fields:
                    kind = scalars.get(field.type, field.type_name.rsplit(".", 1)[-1])
                    if field.type_name:
                        self.assertEqual(field.type, 14 if kind in enum_names else 11)
                    marker = "*" if field.label == 3 else "!" if field.oneof_index == 0 else ""
                    self.assertIn(field.label, (1, 3))
                    self.assertIn(field.oneof_index, (None, 0))
                    actual.append(f"{field.number}:{field.name}:{marker}{kind}")
                self.assertEqual(" ".join(actual), specification)

    def test_design_state_protocol_copies_match_canonical_sources(self):
        def file_descriptors(data):
            entries = [(descriptor._strings(value, 1)[0], value)
                       for number, wire, value in descriptor._fields(data) if number == 1 and wire == 2]
            self.assertEqual(len(entries), len(dict(entries)))
            return dict(entries)
        # The two generators choose different file order; each complete
        # FileDescriptorProto, including options and dependencies, must match.
        self.assertEqual(file_descriptors((ROOT / "sdk/protocol/descriptor.pb").read_bytes()),
                         file_descriptors((DIRECTORY / "descriptor.current.pb").read_bytes()))
        for filename in ("design_value.proto", "design_state.proto", "object.proto", "operation.proto", "snapshot.proto"):
            with self.subTest(filename=filename):
                relative = Path("auditoryworks/axiom/v1") / filename
                self.assertEqual((ROOT / "sdk/protocol/proto" / relative).read_bytes(),
                                 (ROOT / "schema/axiom/v1/proto" / relative).read_bytes())

    def test_design_state_enum_numbers_are_fixed(self):
        files = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        enums = files["auditoryworks/axiom/v1/design_value.proto"].enums
        expected = {
            "DesignAxis": "DESIGN_AXIS_INVALID DESIGN_HORIZONTAL DESIGN_VERTICAL",
            "DesignAlign": "DESIGN_ALIGN_INVALID DESIGN_START DESIGN_CENTER DESIGN_END",
            "DesignSizing": "DESIGN_SIZING_INVALID DESIGN_FIXED DESIGN_HUG DESIGN_FILL",
            "InstanceOverrideAction": "INSTANCE_OVERRIDE_INVALID INSTANCE_SET_VALUE INSTANCE_MASK_CHILD",
            "VariableType": "VARIABLE_INVALID VARIABLE_COLOR VARIABLE_SPACING VARIABLE_TEXT_STYLE",
            "EndpointAffinity": "ENDPOINT_INVALID ENDPOINT_BEFORE ENDPOINT_AFTER",
            "TextContainerKind": "TEXT_CONTAINER_INVALID TEXT_OBJECT SHAPE_LABEL TABLE_CELL",
            "DesignTargetKind": "DESIGN_TARGET_INVALID DESIGN_TARGET_PROPERTY DESIGN_TARGET_FRAME_GAP DESIGN_TARGET_TEXT_STYLE DESIGN_TARGET_FRAME_PADDING_LEFT DESIGN_TARGET_FRAME_PADDING_TOP DESIGN_TARGET_FRAME_PADDING_RIGHT DESIGN_TARGET_FRAME_PADDING_BOTTOM DESIGN_TARGET_FILL_COLOR DESIGN_TARGET_STROKE_COLOR",
        }
        self.assertEqual({enum.name for enum in enums}, set(expected))
        for enum in enums:
            with self.subTest(enum=enum.name):
                self.assertEqual(enum.values, tuple((name, index) for index, name in enumerate(expected[enum.name].split())))
        design_enums = files["auditoryworks/axiom/v1/design_state.proto"].enums
        expected_design = {
            "DesignTextRepairAction": "DESIGN_TEXT_REPAIR_INVALID DESIGN_TEXT_REPAIR_AFFECTED DESIGN_TEXT_CLEAR_AFFECTED",
            "DesignIdentityScope": "DESIGN_IDENTITY_SCOPE_INVALID DESIGN_IDENTITY_DOCUMENT DESIGN_IDENTITY_TABLE_ROW DESIGN_IDENTITY_TABLE_COLUMN DESIGN_IDENTITY_PARAGRAPH",
            "DesignIdentityRole": "DESIGN_IDENTITY_ROLE_INVALID DESIGN_IDENTITY_OBJECT DESIGN_IDENTITY_DEFINITION DESIGN_IDENTITY_SOURCE_OBJECT DESIGN_IDENTITY_INSTANCE DESIGN_IDENTITY_MATERIALIZED DESIGN_IDENTITY_VARIABLE DESIGN_IDENTITY_MODE DESIGN_IDENTITY_BINDING DESIGN_IDENTITY_LOCAL_OVERRIDE DESIGN_IDENTITY_INSTANCE_OVERRIDE DESIGN_IDENTITY_RANGE DESIGN_IDENTITY_ENDPOINT DESIGN_IDENTITY_ROW_ROLE DESIGN_IDENTITY_COLUMN_ROLE DESIGN_IDENTITY_PARAGRAPH_ROLE",
            "DesignIdentityOriginKind": "DESIGN_IDENTITY_ORIGIN_INVALID DESIGN_IDENTITY_CREATED DESIGN_IDENTITY_ADOPTED",
        }
        self.assertEqual({enum.name for enum in design_enums}, set(expected_design))
        for enum in design_enums:
            self.assertEqual(enum.values, tuple((name, index) for index, name in enumerate(expected_design[enum.name].split())))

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
            "design_value.proto": {"DesignDimension", "FrameChildConstraint", "FrameContentV1",
                "SourcePathElement", "SourcePath", "InstanceMapping", "InstanceOverride", "ComponentInstanceContentV1",
                "DesignValue", "TextEndpoint", "TextRange", "TextContainer", "DesignTarget"},
            "design_state.proto": {"ComponentDefinitionV1", "VariableV1", "ModeValueV1", "ThemeModeV1",
                "BindingV1", "LocalOverrideV1", "DesignStateV1", "ObjectTransitionV1", "EditDesignStateOpV1",
                "DesignTextOwnerV1", "DesignTextRepairV1", "DesignTextTransitionV1", "DesignIdentityKeyV1",
                "DesignIdentityCopySourceV1", "DesignIdentityOriginV1", "DesignIdentityRecordV1"},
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
            "operation.proto": {"ResourceExpectation", "ReactivateResource", "UpdateResourceManifestOp"},
            "snapshot.proto": {"FontResourceMetadataV2", "ImageResourceMetadataV1", "FontResourceMetadataV1",
                "BrushResourceMetadataV1", "ResourceManifestEntry", "ResourceManifestTombstone",
                "ResourceManifest", "RecoveryFrontierV1", "CapabilityRequirementsV1"},
        })
        self.assertEqual(extra_fields, {
            ("paint.proto", "FillStyleValue"): {3},
            ("connector.proto", "ConnectorContent"): {4},
            ("property.proto", "PropertyValue"): {8,9},
            ("operation.proto", "OperationPayload"): {16, 17, 18, 19, 20, 21},
            ("object.proto", "ObjectContent"): {12, 13, 14, 15, 16},
            ("object.proto", "ShapeContent"): {4},  # Existing FC02 label; accepted M01 BASE-01 source alignment.
            ("rich_text.proto", "TextStyle"): {7},
            ("rich_text.proto", "ParagraphStyle"): {5},
            ("rich_text.proto", "RichTextContent"): {2},
            ("rich_text.proto", "RichTextStep"): {7, 8},
            ("rich_text.proto", "RichTextDelta"): {3},
            ("snapshot.proto", "DocumentSnapshot"): set(range(4, 13)),
        })

    def test_fc08_baseline_is_preserved_with_only_accepted_background_and_table_additions(self):
        expected = descriptor.parse_descriptor((ROOT / "tests/fc08/fixtures/descriptor.pb").read_bytes())
        actual = descriptor.parse_descriptor((DIRECTORY / "descriptor.current.pb").read_bytes())
        self.assertEqual(set(actual) - set(expected), {
            "auditoryworks/axiom/v1/document_background.proto", "auditoryworks/axiom/v1/table.proto",
            "auditoryworks/axiom/v1/compact_stroke.proto", "auditoryworks/axiom/v1/design_value.proto",
            "auditoryworks/axiom/v1/design_state.proto"})
        # Preserve the independently accepted FC08 artifact; compare every
        # original field and enum, allowing only the explicitly accepted tags.
        allowed = {("paint.proto", "FillStyleValue"): {3}, ("property.proto", "PropertyValue"): {8,9}, ("operation.proto", "OperationPayload"): {19, 20, 21},
                   ("object.proto", "ObjectContent"): {13,14,15,16},
                   ("connector.proto", "ConnectorContent"): {4},
                   ("snapshot.proto", "DocumentSnapshot"): {11,12}}
        for filename, original in expected.items():
            current = actual[filename]
            self.assert_historical_enums(original,current)
            messages = {m.name: m for m in current.messages}
            self.assertEqual(set(messages)-{m.name for m in original.messages}, {"PatternFillV1","SketchStyleV1","CornerStyleV1"} if filename.endswith("/paint.proto") else {"FontResourceMetadataV2"} if filename.endswith("/snapshot.proto") else set())
            for message in original.messages:
                self.assertTrue(set(message.fields) <= set(messages[message.name].fields))
                additions = set(messages[message.name].fields) - set(message.fields)
                self.assertEqual({field.number for field in additions},
                                 allowed.get((Path(filename).name, message.name), set()))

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
