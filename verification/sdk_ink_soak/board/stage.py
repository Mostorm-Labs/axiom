"""Prepare a private, self-contained copy of the installed RN demo. Never edit a user's Demo."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BUNDLE = "dev.mostorm.axiom.boardsoak"


def replace(file, before, after):
    data = file.read_text()
    if before not in data:
        raise ValueError(f"Unexpected Demo template in {file}")
    file.write_text(data.replace(before, after))


def stage(platform, destination, team=""):
    host = ROOT / "demos/react-native/hosts" / platform
    if not (host / "node_modules/@mostorm/axiom-react-native").is_dir():
        raise ValueError("Prepare a matching Demo with demos/react-native/prepare.py first")
    if destination.exists() or not destination.resolve().is_relative_to(ROOT / "out"):
        raise ValueError("Choose a new staging directory under out/")
    if platform == "ios" and not re.fullmatch("[A-Z0-9]{10}",team or ""):
        raise ValueError("iOS requires a local development team")
    def ignore(path, names):
        if "node_modules" in Path(path).parts:
            return []
        return set(names) & {".gradle", ".cxx", "Pods", "build", "xcuserdata", "local.properties"}
    shutil.copytree(host, destination, symlinks=True, ignore=ignore)
    if platform == "android":
        app = destination / "android/app"
        src = app / "src/main"
        java = src / "java/com/axiomsdkconsumer"
        replace(app / "build.gradle", 'applicationId "com.axiomsdkconsumer"', f'applicationId "{BUNDLE}"')
        replace(app / "build.gradle", 'release { signingConfig', 'release { debuggable true; signingConfig')
        replace(java / "MainApplication.kt", "context = applicationContext,",
                "context = applicationContext, useDevSupport = false,")
        replace(java / "MainApplication.kt", "// add(MyReactNativePackage())", "add(SoakPackage())")
        replace(src / "res/values/strings.xml", "Axiom Demo", "Axiom Soak")
        shutil.copy2(HERE / "SoakPackage.kt", java)
    else:
        project = destination / "ios/AxiomSdkConsumer.xcodeproj/project.pbxproj"
        replace(project, "dev.mostorm.axiom.demo.ios", BUNDLE)
        replace(project, "CODE_SIGN_STYLE = Automatic;",
                f'CODE_SIGN_STYLE = Automatic; DEVELOPMENT_TEAM = {team};')
        replace(destination / "ios/AxiomSdkConsumer/Info.plist", "Axiom Demo", "Axiom Soak")
        with (destination / "AxiomDemoFiles.mm").open("a") as out:
            out.write("\n" + (HERE / "SoakEvidence.mm").read_text())
        subprocess.run(["pod","install","--no-repo-update","--project-directory=ios"], cwd=destination, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=["ios","android"])
    parser.add_argument("destination", type=Path)
    parser.add_argument("--team")
    parser.add_argument("--fixtures", type=Path, required=True)
    parser.add_argument("--refresh-js", action="store_true")
    args = parser.parse_args()
    dest = args.destination.resolve()
    if not args.refresh_js:
        stage(args.platform, dest, args.team)
        (dest / ".axiom-soak").write_text(args.platform)
    if not dest.is_relative_to(ROOT / "out") or (dest / ".axiom-soak").read_text() != args.platform:
        parser.error("Not an Axiom soak stage")
    shutil.copy2(args.fixtures, dest/"fixtures.json")
    for name in ["index.js", "runner.js", "scenario.js"]:
        shutil.copy2(HERE / name, dest / name)
