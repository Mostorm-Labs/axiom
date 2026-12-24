# Two-step style templates

These are project-owned Scene JSON v1 templates for a **new empty** board, not
an executor, an automatic layout system, an `.axiom` project or a user skill
configuration. `two-step.mjs` writes an ordered patch for the existing W6 CLI.
It uses fixed IDs 1–5; never apply it to an existing board. The labels and
palette are replaceable. Shapes and labels are separate editable roots, and the
connector binds the shapes. Moving a shape does not move its label.

The 460×190 composition uses 150×80 nodes at (40,60) and (270,60), a
horizontal 80-unit gap, 12-unit left inset, a 2-unit outline and a straight
arrow. `calm` uses pale blue and dark blue; `warm` uses pale orange and brown.
The labels are limited to 12 ASCII letters, digits or spaces for this small
example; font identity is the exact Noto Sans Latin ID in the Scene contract.
This constraint does not prove fit for every allowed string: inspect the PNG,
and choose another layout or shorten the text if it overflows. Do not silently
substitute a font or claim coverage of other scripts. The SDK must supply the
specified font.

With the matching Native SDK-backed W6 CLI installed as `$AXIOM_CLI`, run in
a fresh authorized output directory. The shell paths below are examples; all
output files must be new and the CLI refuses to overwrite them.

```sh
node skills/axiom-scene/templates/two-step.mjs calm Discover Deliver /tmp/calm-patch.json
"$AXIOM_CLI" scene new --output /tmp/calm-empty.axiom.json
"$AXIOM_CLI" scene patch /tmp/calm-empty.axiom.json --changes /tmp/calm-patch.json --output /tmp/calm.axiom.json
"$AXIOM_CLI" scene render /tmp/calm.axiom.json --bounds '0,0,460,190' --output /tmp/calm.png
"$AXIOM_CLI" scene query /tmp/calm.axiom.json
```

Repeat with `warm Sketch Review` and fresh names. Examine both images for
legibility, order, connector endpoints and clipping. `scene query` rereads the
saved interchange file; use the editor to modify shape and label separately.
The PNG is a preview and the file is not an Axis project. For a real AXMB
project, use the separately authorized `axiom project` commands in
`tools/axiom-cli/README.md`: external projects are saved as new files, while
in-place saving requires a W5 exclusive managed project and a fresh complete
stamp. Resource bytes require explicit authorization. `visibleIndex` is not a
complete hierarchy. Never interpret a Runtime receipt as a file-save receipt.

For automated reproduction and the current limits, see
`verification/w9-agent-skills/README.md`, including a W6 source-profile
roundtrip of these actual scenes through AXMB and an image-resource variant.
W7 layout and W8 execution interfaces are not assumed here; final integration
requires their actual accepted SHAs.
