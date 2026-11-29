"""Link the standalone probe using the existing Release Metal fixture's build flags."""
import argparse
import json
from pathlib import Path
import shlex
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="configured macOS Release Ninja build directory")
    parser.add_argument("output", type=Path, help="directory for probe.o and the executable")
    args = parser.parse_args()
    build = args.build.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cmake", "--build", str(build), "--target", "canvas_runtime_render"], check=True)

    database = json.loads((build / "compile_commands.json").read_text())
    fixture = next(row for row in database if row["file"].endswith("/canonical_prepared_body_test.cpp"))
    fixture_root = Path(fixture["file"]).parents[3]
    compile_args = shlex.split(fixture["command"])
    original_object = compile_args[compile_args.index("-o") + 1]
    obj = str(output / "probe.o")
    compile_args[compile_args.index("-o") + 1] = obj
    compile_args[compile_args.index("-c") + 1] = str(Path(__file__).resolve().with_name("metal_probe.cpp"))
    compile_args.insert(1, "-I" + str(fixture_root / ".deps/nlohmann-json/single_include"))
    subprocess.run(compile_args, cwd=fixture["directory"], check=True)

    # CMake's Ninja rule wraps the linker command in ': && ... && :'.
    result = subprocess.check_output(
        ["ninja", "-t", "commands", "axiom_canonical_prepared_body_tests"], cwd=build, text=True
    )
    last_rule = shlex.split(result.splitlines()[-1])
    if last_rule[:2] != [":", "&&"] or last_rule[-2:] != ["&&", ":"]:
        raise ValueError("Unexpected CMake link rule for the reference fixture")
    link_args = last_rule[2:-2]
    link_args[link_args.index(original_object)] = obj
    link_args[link_args.index("-o") + 1] = str(output / "probe")
    subprocess.run(link_args, cwd=build, check=True)


if __name__ == "__main__":
    main()
