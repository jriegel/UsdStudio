# (c)2026 Juergen Riegel, mail@juergen-riegel.net
"""Deploys the python runtime of the OpenUSD build into an output folder.

Run by Base/cmake/UsdStudioPython.cmake after every application or test target
build. The result is a self contained runtime that the C++ side starts up:

    <out>/python313.dll            next to the executable (import table)
    <out>/python/Lib/              stdlib (plus a clean site-packages for pip)
    <out>/python/DLLs/             extension modules (_ssl.pyd, ...)
    <out>/python/python.exe        so pip and python tooling work as usual
    <out>/python/Lib/site-packages/pxr/   the OpenUSD python bindings

On Linux/macOS the stdlib goes to the same Lib/ folder (PythonEngine points
CPython at it through pyConfig.stdlib_dir), libpython is copied from the
system lib dir into the python home, and pip is taken from the distro's
dist-packages folder.

Only changed files are copied, so re-running it on every build is cheap. The
site-packages of the *host* python are deliberately not copied - they belong to
the developer machine, not to the application; pip-installed libraries must land
in the deployed folder instead.
"""

import argparse
import os
import shutil
import sys
import sysconfig

# Development leftovers of the host interpreter.
SKIP_DIRS = {
    "__pycache__",
    "site-packages",
    "test",
    "tests",
    "idlelib",
    "turtledemo",
    "tkinter",
    "venv",
    "ensurepip",
    "lib2to3",
    "include",
    "libs",
    "Doc",
    "doc",
    "share",
    "Scripts",
}
SKIP_FILES = ("_d.pyd", "_d.dll", "_d.exe", ".pdb", ".lib", ".a")


def _skip_file(name):
    return name.endswith(SKIP_FILES)


def sync_tree(source, target, skip_dirs=True):
    """Mirrors 'source' into 'target'; returns (copied, skipped) file counts."""
    if not os.path.isdir(source):
        return (0, 0)

    copied = 0
    skipped = 0
    for root, dirs, files in os.walk(source):
        relative = os.path.relpath(root, source)
        if skip_dirs and relative == ".":
            dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        dirs.sort()

        destination = target if relative == "." else os.path.join(target, relative)
        os.makedirs(destination, exist_ok=True)

        for name in sorted(files):
            if _skip_file(name):
                skipped += 1
                continue
            src = os.path.join(root, name)
            dst = os.path.join(destination, name)
            if os.path.exists(dst):
                try:
                    if os.path.getsize(dst) == os.path.getsize(src):
                        skipped += 1
                        continue
                except OSError:
                    pass
            shutil.copy2(src, dst)
            copied += 1
    return (copied, skipped)


def sync_file(source, target):
    if not source or not os.path.isfile(source):
        return False
    if os.path.exists(target) and os.path.getsize(target) == os.path.getsize(source):
        return False
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(source, target)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, help="folder of the executable")
    parser.add_argument("--pxr-site-packages", default="",
                        help="OpenUSD 'site-packages' folder holding pxr/")
    args = parser.parse_args()

    out = os.path.abspath(args.out)
    home = os.path.join(out, "python")
    paths = sysconfig.get_paths()
    install_dir = os.path.dirname(os.path.abspath(sys.executable))

    total_copied = 0

    # The standard library. site-packages is excluded and recreated empty so the
    # app starts from a clean slate and 'pip install' has somewhere to write.
    copied, skipped = sync_tree(paths["stdlib"], os.path.join(home, "Lib"))
    total_copied += copied

    # Extension modules (_socket.pyd, _ssl.pyd, ...) live next to the host
    # interpreter on Windows.
    copied, _ = sync_tree(os.path.join(install_dir, "DLLs"), os.path.join(home, "DLLs"),
                          skip_dirs=False)
    total_copied += copied

    site_packages = os.path.join(home, "Lib", "site-packages")
    os.makedirs(site_packages, exist_ok=True)

    # pip: taken from the host install when it has one, otherwise bootstrapped
    # below with ensurepip.
    host_site_packages = [paths["purelib"]]
    if os.name != "nt":
        # Debian/Ubuntu carry pip in dist-packages, not in the purelib folder.
        host_site_packages.append(os.path.join(paths["stdlib"], "dist-packages"))
        host_site_packages.append("/usr/lib/python3/dist-packages")
    pip_present = False
    for purelib in host_site_packages:
        if not os.path.isdir(purelib):
            continue
        for name in sorted(os.listdir(purelib)):
            if name == "pip" or name.startswith("pip-") or name in ("setuptools", "wheel"):
                src = os.path.join(purelib, name)
                if os.path.isdir(src):
                    copied, _ = sync_tree(src, os.path.join(site_packages, name), skip_dirs=False)
                    total_copied += copied
                    if name == "pip":
                        pip_present = True

    # The OpenUSD python bindings; this is what makes 'import pxr.Usd' work.
    if args.pxr_site_packages:
        pxr = os.path.join(args.pxr_site_packages, "pxr")
        copied, _ = sync_tree(pxr, os.path.join(site_packages, "pxr"), skip_dirs=False)
        total_copied += copied

    # The runtime itself: one copy next to the executable (it is referenced by
    # the import table) and one inside the python home (used by python.exe and
    # by extension modules that expect it there).
    runtime = sysconfig.get_config_var("LDLIBRARY") or ""
    candidates = [os.path.join(install_dir, runtime)]
    if os.name == "nt":
        candidates.append(os.path.join(install_dir, "python3.dll"))
        candidates.append(os.path.join(install_dir, "python.exe"))
        candidates.append(os.path.join(install_dir, "pythonw.exe"))
    else:
        # Linux/macOS: libpython lives in the multiarch lib dir rather than
        # next to the interpreter. Copy the real file under its SONAME so the
        # RPATH that points at <out>/python resolves it.
        libdir = sysconfig.get_config_var("LIBDIR") or ""
        if runtime and libdir:
            real = os.path.realpath(os.path.join(libdir, runtime))
            candidates.append(real)
    for source in candidates:
        if sync_file(source, os.path.join(home, os.path.basename(source))):
            total_copied += 1
    if os.name == "nt" and runtime:
        # Windows: the import table of the executable resolves pythonXY.dll
        # from its own folder, so it must sit next to the .exe as well.
        if sync_file(os.path.join(install_dir, runtime), os.path.join(out, runtime)):
            total_copied += 1
    # On Linux/macOS the deployed libpython is found through the RPATH that
    # UsdStudioPython.cmake points at $ORIGIN/python.

    if not pip_present:
        deployed_python = os.path.join(home, "python.exe" if os.name == "nt" else "python")
        if os.path.isfile(deployed_python):
            import subprocess

            subprocess.run([deployed_python, "-m", "ensurepip", "--default-pip"],
                           check=False)

    print(f"python {sys.version.split()[0]} deployed to {home} ({total_copied} files copied)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
