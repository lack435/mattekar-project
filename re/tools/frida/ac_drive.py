#!/usr/bin/env python3
"""Driver for ac_inspect.js -- attaches to the live client and runs the singleton
hunt + offset verification, printing a report.

Prereqs: the client is running AND a character is logged in / in the world
(the object table is only populated in-world). Launch the client with:
    acclient.exe -a <account> -v <password> -h <host>:<port> -rodat on

Requires frida >= 16 (uses script.exports_sync). Install: py -m pip install frida frida-tools

Usage:
    python ac_drive.py                 # auto: find CObjectMaint, sample, verify
    python ac_drive.py --player 0xDEAD # force the player id (else auto-detected)
"""
import argparse
import os
import sys

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "ac_inspect.js")
PROCESS = "acclient.exe"


def run(api, player_arg):
    print(f"module base: {api.base()}")

    print("\nScanning for CObjectMaint (this walks writable module memory)...")
    hits = api.find_object_maint()
    if not hits:
        print("  no candidate found -- is a character in-world? are the offsets right?")
        return
    for h in hits:
        print(f"  candidate: global rva={h['global_rva']} -> CObjectMaint={h['objmaint']} "
              f"({h['count']} objects)")

    best = max(hits, key=lambda h: h["count"])
    print(f"\nAll objects from best candidate ({best['objmaint']}):")
    s = api.sample(best["objmaint"], 100000)
    objs = s.get("sample", [])
    print(f"  total objects: {s.get('total')}")
    placed = [o for o in objs if o["cell"] != 0]
    for o in placed:
        print(f"  id=0x{o['id']:08X} cell=0x{o['cell']:08X} "
              f"pos=({o['origin']['x']:.2f},{o['origin']['y']:.2f},{o['origin']['z']:.2f}) "
              f"scale={o['scale']:.2f}")
    print(f"  ({len(placed)} placed, {len(objs) - len(placed)} unplaced/contained)")

    # Auto-detect the player: AC player GUIDs are 0x50000000-0x5FFFFFFF.
    pid = int(player_arg, 0) if player_arg else None
    if pid is None:
        players = [o for o in objs if 0x50000000 <= o["id"] < 0x60000000]
        if players:
            pid = players[0]["id"]
            print(f"\nDetected player object id 0x{pid:08X}")
    for o in objs:
        if pid is not None and o["id"] == pid:
            q = o["quat"]
            print(f"  PLAYER 0x{pid:08X}: cell=0x{o['cell']:08X} "
                  f"pos=({o['origin']['x']:.3f},{o['origin']['y']:.3f},{o['origin']['z']:.3f}) "
                  f"quat=({q['w']:.4f},{q['x']:.4f},{q['y']:.4f},{q['z']:.4f})")

    if pid is not None:
        print(f"Scanning for CPlayerSystem with playerID=0x{pid:08X}...")
        ps = api.find_player_system(pid)
        if not ps:
            print("  no CPlayerSystem global found (playerID@488 may differ)")
        for h in ps:
            print(f"  candidate: global rva={h['global_rva']} -> CPlayerSystem={h['playersys']}")

        print(f"\nScanning for CameraManager (pivot/target == 0x{pid:08X})...")
        cm = api.find_camera_manager(pid)
        if not cm:
            print("  no CameraManager global found (camera may not pivot on player)")
        for h in cm:
            print(f"  candidate: global rva={h['global_rva']} -> CameraManager={h['camera']} "
                  f"(pivot=0x{h['pivot']:08X} target=0x{h['target']:08X} "
                  f"stiffness={h['stiffness']:.3f} enabled={h['enabled']})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--player", help="local player object id (hex/dec); auto-detected if omitted")
    ap.add_argument("--process", default=PROCESS)
    args = ap.parse_args()

    session = ac_frida_target.attach(args.process)
    try:
        with open(SCRIPT, "r") as fh:
            script = session.create_script(fh.read())
        script.on("message", lambda m, d: print("[js]", m.get("payload", m)))
        script.load()
        # Frida maps JS camelCase rpc.exports to Python snake_case
        # (findObjectMaint -> find_object_maint). exports_sync needs frida >= 16.
        run(script.exports_sync, args.player)
    finally:
        session.detach()  # never leave the agent injected in the live client


if __name__ == "__main__":
    main()
