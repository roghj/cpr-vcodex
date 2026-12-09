"""
PlatformIO pre-build script: apply CrossPoint's JPEGDEC patches via `git apply`.

The upstream JPEGDEC pin still has progressive grayscale bugs: wild-pointer
and DC writes on MCU_SKIP, consuming chroma absent from the current scan,
and using the wrong Huffman tables when skipping the last chroma component.
The patches in `scripts/jpegdec_patches/` carry the fix; this script applies
each one against the libdep working tree.

Each patch's idempotency is decided by git itself:
  * `git apply --check --reverse` succeeds  -> already applied, skip
  * `git apply --check`            succeeds  -> apply
  * neither succeeds                          -> abort the build

Patches live in `scripts/jpegdec_patches/` as one-commit-per-fix files
(see the file headers for context). Applied in lexical order.
"""

Import("env")  # noqa: F821 (SCons-injected global)
import os
import subprocess
import sys
import tempfile


PATCH_DIR = os.path.join(env["PROJECT_DIR"], "scripts", "jpegdec_patches")  # noqa: F821


def patch_jpegdec(env):
    libdeps_dir = os.path.join(env["PROJECT_DIR"], ".pio", "libdeps")
    if not os.path.isdir(libdeps_dir):
        return
    patches = _patch_files()
    for env_dir in os.listdir(libdeps_dir):
        jpeg_dir = os.path.join(libdeps_dir, env_dir, "JPEGDEC")
        if not os.path.isdir(os.path.join(jpeg_dir, ".git")):
            continue
        for patch in patches:
            _apply_one(jpeg_dir, patch)


def _patch_files():
    if not os.path.isdir(PATCH_DIR):
        raise RuntimeError(
            "JPEGDEC patches missing -- aborting build (expected directory %s)"
            % PATCH_DIR
        )
    patches = sorted(
        os.path.join(PATCH_DIR, name)
        for name in os.listdir(PATCH_DIR)
        if name.endswith(".patch")
    )
    if not patches:
        raise RuntimeError(
            "JPEGDEC patches missing -- aborting build (no .patch files in %s)"
            % PATCH_DIR
        )
    return patches


def _patch_matching_line_endings(jpeg_dir, patch_path):
    """Return a patch whose line endings match the libdep's jpeg.inl.

    On Windows, Git's core.autocrlf can check out the .patch files and/or the
    JPEGDEC libdep with CRLF while the other side stays LF; `git apply` then
    rejects the patch ("patch failed: src/jpeg.inl:1824"). Rewrite a temporary
    copy of the patch with the same line endings as the target file.
    """
    try:
        with open(os.path.join(jpeg_dir, "src", "jpeg.inl"), "rb") as fh:
            target_crlf = b"\r\n" in fh.read()
        with open(patch_path, "rb") as fh:
            data = fh.read()
    except OSError:
        return patch_path, None
    normalized = data.replace(b"\r\n", b"\n")
    if target_crlf:
        normalized = normalized.replace(b"\n", b"\r\n")
    if normalized == data:
        return patch_path, None
    fd, tmp_path = tempfile.mkstemp(suffix=".patch")
    with os.fdopen(fd, "wb") as fh:
        fh.write(normalized)
    return tmp_path, tmp_path


def _apply_one(jpeg_dir, patch_path):
    name = os.path.basename(patch_path)
    patch_path, tmp_path = _patch_matching_line_endings(jpeg_dir, patch_path)
    try:
        _apply_one_patch(jpeg_dir, patch_path, name)
    finally:
        if tmp_path:
            os.remove(tmp_path)


def _apply_one_patch(jpeg_dir, patch_path, name):
    if _git_apply_succeeds(jpeg_dir, patch_path, reverse=True):
        return
    # Fork: a libdep checkout may already carry one of the older, hand-applied
    # CrossPoint pMCU / DC-guard patch variants. Detect those instead of
    # failing `git apply --check` on a half-diverged jpeg.inl.
    if name.startswith("0001-") and _legacy_pointer_patch_present(jpeg_dir):
        return
    if name.startswith("0002-"):
        legacy_guard = _apply_legacy_dc_guard(jpeg_dir)
        if legacy_guard:
            if legacy_guard == "applied":
                print("Applied JPEGDEC legacy guard: %s" % name)
            return
    if not _git_apply_succeeds(jpeg_dir, patch_path, reverse=False):
        # Not applied, not appliable -- the libdep source has diverged from
        # what the patch expects. Don't write a half-patched file.
        result = subprocess.run(
            ["git", "apply", "--check", patch_path],
            cwd=jpeg_dir,
            capture_output=True,
            text=True,
        )
        sys.stderr.write(
            "ERROR: JPEGDEC patch %s does not apply cleanly:\n%s%s\n"
            % (name, result.stdout, result.stderr)
        )
        raise SystemExit(1)
    subprocess.run(["git", "apply", patch_path], cwd=jpeg_dir, check=True)
    print("Applied JPEGDEC patch: %s" % name)


def _legacy_pointer_patch_present(jpeg_dir):
    jpeg_inl = os.path.join(jpeg_dir, "src", "jpeg.inl")
    try:
        with open(jpeg_inl, "r", encoding="utf-8") as fh:
            content = fh.read()
    except OSError:
        return False
    return ("CrossPoint patch: safe pMCU for MCU_SKIP" in content or
            "CrossPoint patch: redirect pMCU to sMCUs[0] when MCU_SKIP" in content)


def _apply_legacy_dc_guard(jpeg_dir):
    jpeg_inl = os.path.join(jpeg_dir, "src", "jpeg.inl")
    try:
        with open(jpeg_inl, "r", encoding="utf-8") as fh:
            content = fh.read()
    except OSError:
        return False

    if "CrossPoint patch: guard against MCU_SKIP" in content:
        return "present"

    original = content
    content = content.replace(
        "                pMCU[0] |= iPositive;",
        "                // CrossPoint patch: guard against MCU_SKIP.\n"
        "                if (iMCU >= 0)\n"
        "                    pMCU[0] |= iPositive;",
        1,
    )
    content = content.replace(
        "        pMCU[0] = (short)*iDCPredictor; // store in MCU[0]",
        "        // CrossPoint patch: guard against MCU_SKIP.\n"
        "        if (iMCU >= 0)\n"
        "            pMCU[0] = (short)*iDCPredictor; // store in MCU[0]",
        1,
    )
    if content == original:
        return False

    with open(jpeg_inl, "w", encoding="utf-8", newline="") as fh:
        fh.write(content)
    return "applied"


def _git_apply_succeeds(jpeg_dir, patch_path, *, reverse):
    cmd = ["git", "apply", "--check"]
    if reverse:
        cmd.append("--reverse")
    cmd.append(patch_path)
    return subprocess.run(
        cmd, cwd=jpeg_dir, capture_output=True, text=True
    ).returncode == 0


patch_jpegdec(env)  # noqa: F821
