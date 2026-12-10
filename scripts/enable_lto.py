"""Optimize application objects without propagating LTO into the SDK rebuild."""

from pathlib import Path

# Hot rendering/layout translation units compiled for speed (-O2) instead of the
# framework's size-optimised -Os. The list is deliberately short: the C3 image is
# above 95% of its OTA slot, so only code that runs per pixel / per word is here.
# Check scripts/firmware_budget_report.py after changing it.
SPEED_OPTIMIZED_SOURCES = frozenset(
    {
        "GfxRenderer.cpp",
        "Bitmap.cpp",
        "BitmapHelpers.cpp",
        "ParsedText.cpp",
    }
)


def application_lto(build_env, node):
    # ESP-IDF has const and mutable DRAM_ATTR objects that conflict under LTO.
    # Its custom-sdkconfig pass must retain the framework's own compiler flags.
    if build_env.get("ARDUINO_LIB_COMPILE_FLAG") == "Build":
        return node
    if Path(node.name).suffix.lower() not in (".c", ".cc", ".cpp", ".cxx"):
        return node
    flags = list(build_env.get("CCFLAGS", [])) + ["-flto"]
    if Path(node.name).name in SPEED_OPTIMIZED_SOURCES:
        flags.append("-O2")  # last -O wins over the framework's -Os
    return build_env.Object(node, CCFLAGS=flags)


def configure_lto(env):
    env.AddBuildMiddleware(application_lto)


if "Import" in globals():
    Import("env")  # noqa: F821 -- supplied by SCons
    configure_lto(env)  # noqa: F821
