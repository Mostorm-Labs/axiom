"""The Android Gradle host has no React dependency. Ship only its reviewed sources."""
import shutil


ANDROID_HOST_FILES = (
    'README.md', 'build.gradle', 'settings.gradle', 'host.gradle', 'CMakeLists.txt', 'consumer-rules.pro',
    'src/main/AndroidManifest.xml', 'src/main/cpp/axiom_jni.cpp',
    'src/main/java/com/xbh/whiteboard/AccelerateDraw.java',
    'src/main/java/dev/mostorm/axiom/AxiomAndroidSession.kt',
    'src/main/java/dev/mostorm/axiom/LegacyImportSession.kt',
    'src/main/java/dev/mostorm/axiom/AxiomCanvasView.kt',
    'src/main/java/dev/mostorm/axiom/AxiomFonts.kt',
    *(f'src/main/java/dev/mostorm/axiom/xbh/{name}' for name in (
        'InkPreviewHandoff.java', 'InkPreviewOptions.kt', 'InkPreviewSession.kt',
        'InkRegionDriver.java', 'XbhPreviewLayer.java', 'XbhRegionPreview.java')),
)


def stage_android_host(repo, destination):
    for name in ANDROID_HOST_FILES:
        source = repo / 'sdk/android' / name
        target = destination / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
