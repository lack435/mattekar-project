"""Provision the RE toolchain into the repo-local, opt-in cache (ADR 0009 port of
fetch-tools.ps1).

Downloaded apps are large and stay OUT of git (only our scripts + generated offset
tables are committed). Default cache: <repo>/re-tools (gitignored). Provisions:
cvdump.exe (PDB dumper), Ghidra (static analysis), x64dbg (debugger), and a PORTABLE JDK for
Ghidra -- no machine-wide install, no machine-wide JAVA_HOME (ghidra_analyze.py points
JAVA_HOME at <repo>/re-tools/jdk per-process).

This is the `--with-re` group; frida/frida-tools are pip-installed by bootstrap.py.
"""

import argparse
import os
import shutil
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import _provision as p  # noqa: E402

# Eclipse Temurin 21 (LTS) portable zip via the Adoptium API (redirects to the archive).
JDK_URL = ("https://api.adoptium.net/v3/binary/latest/21/ga/windows/x64/jdk/hotspot/"
           "normal/eclipse?project=jdk")


def _find_java_home(root):
    """Return the dir under `root` that contains bin/java.exe (the JDK home), or None.
    Adoptium zips nest everything under a single jdk-<ver>/ dir, but we do not assume
    the exact shape -- we search."""
    for cur, dirs, _files in os.walk(root):
        if os.path.exists(os.path.join(cur, "bin", "java.exe")):
            return cur
    return None


def _flatten_java_home(jdk):
    """Ensure jdk/bin/java.exe exists by hoisting the real java home up to `jdk`."""
    if os.path.exists(os.path.join(jdk, "bin", "java.exe")):
        return
    home = _find_java_home(jdk)
    if home and os.path.abspath(home) != os.path.abspath(jdk):
        for name in os.listdir(home):
            shutil.move(os.path.join(home, name), os.path.join(jdk, name))


def fetch_cvdump(dest):
    url = p.github_content_url("microsoft/microsoft-pdb", "cvdump/cvdump.exe")
    p.download(url, os.path.join(dest, "cvdump.exe"))
    p.log("cvdump.exe ready")


def fetch_ghidra(dest):
    out = os.path.join(dest, "ghidra")
    if os.path.isdir(out):
        p.log("Ghidra already present, skipping")
        return
    name, url = p.github_release_asset("NationalSecurityAgency/ghidra", ".zip")
    zip_path = os.path.join(dest, "ghidra.zip")
    p.download(url, zip_path)
    p.unzip(zip_path, out)
    os.remove(zip_path)
    p.log(f"Ghidra ready ({name})")


def fetch_x64dbg(dest):
    out = os.path.join(dest, "x64dbg")
    if os.path.isdir(out):
        p.log("x64dbg already present, skipping")
        return
    name, url = p.github_release_asset("x64dbg/x64dbg", ".zip")
    zip_path = os.path.join(dest, "x64dbg.zip")
    p.download(url, zip_path)
    p.unzip(zip_path, out)
    os.remove(zip_path)
    p.log(f"x64dbg ready ({name})")


def fetch_jdk(dest):
    jdk = os.path.join(dest, "jdk")
    if os.path.exists(os.path.join(jdk, "bin", "java.exe")):
        p.log("portable JDK already present, skipping")
        return
    zip_path = os.path.join(dest, "jdk.zip")
    p.download(JDK_URL, zip_path)
    p.unzip(zip_path, jdk)
    os.remove(zip_path)
    _flatten_java_home(jdk)
    if not os.path.exists(os.path.join(jdk, "bin", "java.exe")):
        raise RuntimeError(f"JDK extracted but no bin/java.exe found under {jdk}")
    p.log(f"portable JDK ready ({jdk}); ghidra_analyze.py sets JAVA_HOME to it per-process")


def fetch_all(dest=None):
    dest = dest or p.RE_TOOLS
    os.makedirs(dest, exist_ok=True)
    fetch_cvdump(dest)
    fetch_ghidra(dest)
    fetch_x64dbg(dest)
    fetch_jdk(dest)
    p.log(f"RE toolchain ready under {dest}")


def main():
    ap = argparse.ArgumentParser(description="Provision the opt-in RE toolchain (--with-re).")
    ap.add_argument("--dest", default=None, help=f"cache dir (default {p.RE_TOOLS})")
    args = ap.parse_args()
    fetch_all(args.dest)


if __name__ == "__main__":
    main()
