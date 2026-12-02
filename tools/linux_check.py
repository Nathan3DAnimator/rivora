#!/usr/bin/env python3
"""(lote 3) A Linux compile check on Windows, with no Linux at hand: each C source of the editor and the game compiled
(-fsyntax-only) by the Android NDK's clang for x86_64 with __ANDROID__ undefined, as a Linux build would see them (the
POSIX branches, __linux__). It catches what only compiles on Windows (a WinAPI call with no POSIX branch, a missing
header); the link and glibc's own headers are the CI's (.github/workflows/linux.yml) or WSL's.
    python tools/linux_check.py [build dir with the generated headers and shaders] [files...]
Prints each failing file's first errors; exits 1 when one failed."""
import concurrent.futures, glob, os, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
build = sys.argv[1] if len(sys.argv) > 1 and os.path.isdir(sys.argv[1]) else os.path.join(root, "build_builder-advanced")
files = [a for a in sys.argv[1:] if a.endswith(".c")]
ndk = os.environ.get("ANDROID_NDK") or max(glob.glob(os.path.expanduser(r"~\AppData\Local\Android\Sdk\ndk\*")), default="")
clang = os.path.join(ndk, "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang.exe")
sysroot = os.path.join(ndk, "toolchains", "llvm", "prebuilt", "windows-x86_64", "sysroot")
vk = os.environ.get("VULKAN_SDK", r"C:\VulkanSDK\1.4.363.0")
# the editor's and the game's sources: everything in src (the Windows-only tools and tests are the CMake's to leave out)
skip = {"updater_main.c", "update_install.c", "legacy_launcher.c"}  # (the updater and the old name's launcher: Windows only)
if not files:
    files = sorted(f for f in glob.glob(os.path.join(root, "src", "*.c")) if os.path.basename(f) not in skip)
flags = ["--target=x86_64-linux-android34", "--sysroot=" + sysroot, "-U__ANDROID__", "-D__linux__", "-D_GNU_SOURCE",
         "-std=c11", "-fsyntax-only", "-ferror-limit=8", "-Wno-everything", "-Werror=implicit-function-declaration",
         "-include", os.path.join(root, "src", "re_compat.h"),
         "-I" + os.path.join(root, "src"), "-I" + os.path.join(root, "external", "glfw", "include"),
         "-I" + os.path.join(root, "external", "cimgui"), "-I" + os.path.join(root, "external", "meshoptimizer", "src"),
         "-I" + os.path.join(vk, "Include"), "-I" + os.path.join(build, "generated"), "-I" + os.path.join(build, "shaders"),
         "-DGLFW_INCLUDE_NONE", "-DCIMGUI_USE_GLFW", "-DCIMGUI_USE_VULKAN", "-DCIMGUI_NO_EXPORT", "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS=1",
         '-DRE_VERSION_STRING="0.0"']

def check(f):
    r = subprocess.run([clang] + flags + [f], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return f, r.returncode, r.stderr

bad = 0
with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 8) as ex:
    for f, rc, err in ex.map(check, files):
        if rc != 0:
            bad += 1
            lines = [l for l in err.splitlines() if "error" in l][:4]
            print(os.path.basename(f) + ":\n  " + "\n  ".join(lines))
print(f"{len(files) - bad} of {len(files)} sources compile for Linux" + ("" if not bad else f"; {bad} fail"))
sys.exit(1 if bad else 0)
