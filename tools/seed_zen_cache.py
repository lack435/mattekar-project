r"""Give Mattekar's own Zen cache a copy of the machine's shared one (#9388).

Mattekar's editor keeps its derived data in `Zen/Data_Mattekar` (DefaultEngine.ini, [DerivedDataCacheStores]), so
another Unreal engine on the machine cannot stop its cache server. A new folder starts empty and fills as it is used.
Most machines need nothing more: a filled `engine/Engine/DerivedDataCache` supplies what it lacks. Where that is empty
too, but other Unreal work has filled the shared `Zen/Data`, this optional copy saves the rebuild, for 20-30 GB more disk
space. Run it before our editor's first start, which creates the folder:

    py tools/seed_zen_cache.py

Close every Unreal editor on the machine first, of every project. A copy is only good while no Zen server runs: the
tool refuses to start while one does, and discards its copy if one starts meanwhile. It only reads the shared folder,
and never touches a `Data_Mattekar` that already exists. Without the copy nothing breaks: the editor just starts cold.
"""
import os
import shutil
import subprocess
import sys
import time

GIGABYTE = 1024 ** 3


def shared_folder():
    return os.path.join(os.environ["LOCALAPPDATA"], "UnrealEngine", "Common", "Zen", "Data")


def is_server_running():
    listing = subprocess.run(["tasklist", "/FI", "IMAGENAME eq zenserver.exe", "/NH"],
                             capture_output=True, text=True, check=True).stdout
    return "zenserver.exe" in listing.lower()


def measure(folder):
    """(files, bytes, newest modification time) under folder."""
    files, size, newest = 0, 0, 0
    for root, _, names in os.walk(folder):
        for name in names:
            status = os.stat(os.path.join(root, name))
            files, size, newest = files + 1, size + status.st_size, max(newest, status.st_mtime_ns)
    return files, size, newest


def copy_tree(source, target):
    """Start the copy. Robocopy exit codes below 8 are success."""
    return subprocess.Popen(["robocopy", source, target, "/E", "/MT:16", "/R:1", "/W:1", "/NFL", "/NDL", "/NP", "/NJH"],
                            stdout=subprocess.DEVNULL)


def seed(source, target, server_running=is_server_running, start_copy=copy_tree, poll_seconds=1.0,
         spare_bytes=20 * GIGABYTE):
    """Copy source to target. Returns an error message, or None when target is ready."""
    if os.path.exists(target):
        return f"{target} already exists, so it was left alone"
    if not os.path.isdir(source):
        return f"{source} does not exist: nothing to copy"
    if server_running():
        return "a Zen server is running: close every Unreal editor and commandlet on this machine, then try again"
    before = measure(source)
    if shutil.disk_usage(os.path.dirname(target)).free < before[1] + spare_bytes:
        return f"not enough free disk space for {before[1] / GIGABYTE:.0f} GB with room to spare"

    partial = target + ".partial"
    shutil.rmtree(partial, ignore_errors=True)
    copy = start_copy(source, partial)
    interrupted = False
    while copy.poll() is None:
        if server_running():
            interrupted = True
            copy.kill()
            copy.wait()
            break
        time.sleep(poll_seconds)

    error = None
    if interrupted or server_running() or measure(source) != before:
        error = "a Zen server started during the copy, so the copy was discarded: try again"
    elif copy.returncode >= 8 or measure(partial)[:2] != before[:2]:
        error = f"the copy is incomplete (robocopy {copy.returncode}) and was discarded"
    if error:
        shutil.rmtree(partial, ignore_errors=True)
        return error
    os.rename(partial, target)
    return None


def main():
    source = shared_folder()
    started = time.time()
    error = seed(source, source + "_Mattekar")
    if error:
        print(f"seed_zen_cache: {error}")
        return 1
    print(f"seed_zen_cache: {source}_Mattekar is ready ({time.time() - started:.0f} s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
