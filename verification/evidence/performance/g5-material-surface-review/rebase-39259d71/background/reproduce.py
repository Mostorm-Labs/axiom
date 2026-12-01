"""Count the background primitives using an existing, matching macOS Ninja build."""

import argparse
from pathlib import Path
import shlex
import subprocess


def run(args, cwd=None):
    return subprocess.check_output(args, cwd=cwd, text=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Configured native build with the Skia surface provider test built")
    parser.add_argument("out", type=Path, help="Scratch directory for objects, executable and counts.csv")
    parser.add_argument("--build-metal", action="store_true", help="Build the Metal timing binary without running it")
    args = parser.parse_args()
    build, out = args.build.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    cache = {}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if line and line[0] not in "#/" and ":" in line and "=" in line:
            key, value = line.split("=", 1)
            cache[key.split(":", 1)[0]] = value
    root = Path(cache["CMAKE_HOME_DIRECTORY"])
    sdk = Path(cache["CANVAS_SKIA_SDK_ROOT"])
    target = "axiom_canonical_prepared_body_tests" if args.build_metal else "axiom_render_skia_surface_provider_tests"
    test_source = "canonical_prepared_body_test.cpp" if args.build_metal else "skia_surface_provider_test.cpp"
    commands = run([cache["CMAKE_MAKE_PROGRAM"], "-t", "commands", target], cwd=build).splitlines()
    probe = Path(__file__).resolve().with_name("metal_background.cpp" if args.build_metal else "count_primitives.cpp")
    backend = root / "runtime/render/src/skia_headless_backend.cpp"
    expected = run(["git", "rev-parse", "39259d71:runtime/render/src/skia_headless_backend.cpp"], cwd=root)
    if run(["git", "hash-object", str(backend)], cwd=root) != expected:
        raise ValueError("Background implementation differs from 39259d71")

    objects = []
    for src, recipe in [(backend, backend.name), (probe, test_source)]:
        line = next(line for line in commands if line.endswith("/" + recipe) and " -c " in line)
        flags = shlex.split(line)
        obj = out / (src.stem + ".o")
        # Discard Ninja's dependency and output paths; compile only into scratch.
        flags = flags[:flags.index("-MD")]
        subprocess.run(flags + ["-fno-rtti", "-I", str(root), "-isystem", str(sdk), "-c", str(src), "-o", str(obj)],
                       cwd=build, check=True)
        objects.append(str(obj))

    line = next(line for line in commands if " -o runtime/render/" + target + " " in line)
    linker = shlex.split(next(part for part in line.split("&&") if " -o " in part))
    test_obj = next(i for i, arg in enumerate(linker) if arg.endswith("/tests/" + test_source + ".o"))
    linker[test_obj:test_obj + 1] = objects
    binary = out / ("background_metal" if args.build_metal else "background_probe")
    linker[linker.index("-o") + 1] = str(binary)
    subprocess.run(linker, cwd=build, check=True)
    if args.build_metal:
        return
    with (out / "counts.csv").open("w") as stream:
        subprocess.run([str(binary)], stdout=stream, check=True)


if __name__ == "__main__":
    main()
