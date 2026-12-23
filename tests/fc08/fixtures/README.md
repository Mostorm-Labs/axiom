# FC08 runtime fixtures

The manifest is the runtime subset of the frozen independent corpus. Each source
header identifies the original file, revision and SHA256. Keep W02–W06,
T01–T06, H01–H03 and the three H04 operation budget rows in original order.
Each data file is an unchanged input, expected result or wire blob named by
SHA256 and extension. The original repository path is retained in source_path.
The independent field table comes from the same revision under
.aegis/materialized/FC-08/proposed-descriptor/field-table.json.
The history writer reconstructs the large boundary inputs during the build.
Never derive expectations from the production codec. Review pin changes in
tools/fc08/check_runtime_inputs.py against the independent originals.
