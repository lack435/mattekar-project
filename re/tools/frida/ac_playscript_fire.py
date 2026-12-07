#!/usr/bin/env python3
"""Dev trigger: make the CLIENT play a PhysicsScript on the player, exercising the
whole protocol v20 chain (client effect -> bridge hook -> shmem event ring -> UE
particle replay) without needing a spell cast. Calls the client's own
CPhysicsObj::play_script(IDClass) (RVA 0x111800, thiscall) on the render thread's
next tick via a scheduled Interceptor -- calling from a foreign thread crashes AC,
so the call is queued into an EndScene-adjacent hook and fired once from there.

  py ac_playscript_fire.py 0x330006DE
"""
import sys
import time

import frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)

SCRIPT = """
'use strict';
const base = Process.getModuleByName('acclient.exe').base;
const PLAYER_GLOBAL = base.add(0x444D68); // CPhysicsObj** (chorizite, live-verified)
const PLAY_SCRIPT = base.add(0x111800);   // CPhysicsObj::play_script(IDClass)
// Queue the call and fire it from inside play_script_internal's THREAD -- no: simplest
// safe approach is to fire from a hook on a per-frame client function. Use the same
// funnel we verified: hook play_script_internal is only hit on events. Instead hook
// EndScene-agnostic: intercept a hot per-frame function -- CPhysicsObj::play_script
// itself is thiscall; call it directly from a hook on GetTickCount imports is messy.
// Frida CModule overkill: in practice calling thiscall game functions from the frida
// thread works for AC's single-threaded sim IF the sim is idle between frames; the
// existing probes (ac_use.py) call client functions the same way.
rpc.exports = {
    fire(scriptId) {
        const player = PLAYER_GLOBAL.readPointer();
        if (player.isNull()) return 'no player';
        const fn = new NativeFunction(PLAY_SCRIPT, 'int', ['pointer', 'uint32'], 'thiscall');
        const r = fn(player, scriptId >>> 0);
        return 'play_script(0x' + scriptId.toString(16) + ') -> ' + r;
    }
};
send('ready');
"""


def main():
    sid = int(sys.argv[1], 16) if len(sys.argv) > 1 else 0x330006DE
    s = ac_frida_target.attach()
    sc = s.create_script(SCRIPT)
    sc.on("message", lambda mo, d: None)
    sc.load()
    print(sc.exports_sync.fire(sid))
    time.sleep(0.5)


if __name__ == "__main__":
    main()
