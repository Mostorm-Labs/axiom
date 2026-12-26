#!/usr/bin/env python3
"""Embed small binary brush resources as C++ byte arrays."""

from pathlib import Path
import sys


def coverage_batch(source: str) -> str:
    """Keep each released brush equation intact and lift only its segment inputs."""
    fields = {"a": "batchEnds.xy", "b": "batchEnds.zw", "radii": "nib.xy", "clipCaps": "limits.yz"}
    if "uniform float2 pressures;" in source:
        fields.update(pressures="nib.zw", startDistance="limits.x")
    declarations = []
    for name, value in fields.items():
        kind = "float" if name == "startDistance" else "float2"
        declaration = f"uniform {kind} {name};"
        if source.count(declaration) != 1:
            raise ValueError(f"unexpected segment uniform {name}")
        source = source.replace(declaration, "")
        declarations.append(f"    {kind} {name} = {value};")
    entry = "half4 main(float2 p) {"
    if source.count(entry) != 1:
        raise ValueError("unexpected coverage shader entry point")
    source = source.replace(entry, "half4 segment(float2 p, float4 batchEnds, float4 nib, float4 limits) {\n"
                            + "\n".join(declarations))
    # Constant indices work on the SkSL ES2 subset too. All these shaders
    # produce opaque coverage on black, so Lighten is a per-channel maximum.
    source += """
uniform float4 segments[16];
half4 main(float2 p) {
    half4 result = half4(0);
"""
    for i in range(0, 16, 4):
        source += f"""
    if (segments[{i+2}].w > 0 && p.x >= segments[{i+3}].x && p.y >= segments[{i+3}].y &&
        p.x < segments[{i+3}].z && p.y < segments[{i+3}].w) {{
        result = max(result, segment(p, segments[{i}], segments[{i+1}], segments[{i+2}]));
    }}
"""
    return source + "    return result;\n}\n"


def main() -> int:
    if len(sys.argv) != 4 and sys.argv[4:] != ["--coverage-batch"]:
        raise SystemExit("usage: embed_binary.py OUTPUT SYMBOL INPUT [--coverage-batch]")
    output = Path(sys.argv[1])
    symbol = sys.argv[2]
    data = Path(sys.argv[3]).read_bytes()
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("w", encoding="ascii") as stream:
        stream.write("#pragma once\n#include <cstddef>\n#include <cstdint>\n\n")
        stream.write(f"inline constexpr std::uint8_t {symbol}[] = {{\n")
        for index in range(0, len(data), 16):
            values = ", ".join(f"0x{value:02x}" for value in data[index:index + 16])
            stream.write(f"    {values},\n")
        stream.write("};\n")
        stream.write(f"inline constexpr std::size_t {symbol}Size = sizeof({symbol});\n")
        if len(sys.argv) == 5 and Path(sys.argv[3]).name == "coverage.sksl":
            batch = coverage_batch(data.decode("utf-8"))
            stream.write(f'inline constexpr char {symbol}Batch[] = R"sksl({batch})sksl";\n')
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
