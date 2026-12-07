#!/usr/bin/env python3
"""Drive cam_probe.js against the live client and decode the camera.

Reads the D3D9 view+projection at EndScene and prints, per sample:
  - whether a vertex shader is bound (fixed-function vs programmable)
  - whether GetTransform(VIEW) is identity (i.e. the camera is NOT in the
    fixed-function transform -- it's in shader constants instead)
  - decoded camera WORLD position (from inverse view) and vertical FOV

Move/turn the real client while this runs; the camera position/heading should
track. Client must be in-world.

Usage:  py re/tools/frida/ac_camera.py [--seconds N]
"""
import argparse
import math
import os
import sys
import time

try:
    import frida
    import ac_frida_target  # attaches to this checkout's client by pid (#4718)
except ImportError:
    sys.exit("frida not installed: py -m pip install frida frida-tools")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _load  # noqa: E402

# cam_probe.js `#include`s _endscene.js, so it MUST be loaded via _load.read_script():
# a plain open().read() would leave the marker an unsubstituted comment.
SCRIPT = "cam_probe"
PROC = "acclient.exe"


def is_identity(m, eps=1e-4):
    if not m:
        return False
    ident = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    return all(abs(m[i] - ident[i]) < eps for i in range(16))


def cam_world_pos(v):
    """Camera world position from a D3D (row-major) view matrix: c = -t * R^T
    (dot the translation row t with the ROWS of the rotation, not the columns)."""
    m = v
    return (
        -(m[12] * m[0] + m[13] * m[1] + m[14] * m[2]),
        -(m[12] * m[4] + m[13] * m[5] + m[14] * m[6]),
        -(m[12] * m[8] + m[13] * m[9] + m[14] * m[10]),
    )


def fov_deg(proj):
    """Vertical FOV from a perspective projection: m[1][1] = cot(fovY/2)."""
    if not proj or abs(proj[5]) < 1e-6:
        return None
    return math.degrees(2.0 * math.atan(1.0 / proj[5]))


def fmt_vec(v):
    return "(" + ", ".join(f"{x:+8.2f}" for x in v) + ")"


def fmt_mat(m):
    rows = []
    for r in range(4):
        rows.append("  [" + " ".join(f"{m[r*4+c]:+9.3f}" for c in range(4)) + "]")
    return "\n".join(rows)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=15.0)
    args = ap.parse_args()

    try:
        session = ac_frida_target.attach(PROC)
    except Exception as e:
        sys.exit(f"could not attach to {PROC} (is it running + in-world?): {e}")

    script = session.create_script(_load.read_script(SCRIPT))

    state = {"n": 0, "full_shown": 0}

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr)
            return
        p = msg["payload"]
        t = p.get("type")
        if t == "info":
            print(f"EndScene @ {p['endScene']} (d3d9.dll+{p['rva']}, {p['how']})\n")
        elif t == "pump":
            # Only sent on failure: EndScene did not resolve, so no hook was installed
            # and no samples will arrive. There is deliberately no fallback RVA.
            print(f"EndScene did NOT resolve: {p.get('error')}\n"
                  f"  no hook installed -- refusing to attach to a guessed address.",
                  file=sys.stderr)
        elif t in ("error", "fatal"):
            print(f"[{t}] {p['msg']}", file=sys.stderr)
        elif t == "frame":
            state["n"] += 1
            view, proj = p.get("view"), p.get("proj")
            vid = is_identity(view)
            shader = p.get("shader")
            # Show the first couple of samples in full, then compact lines.
            if state["full_shown"] < 2:
                state["full_shown"] += 1
                print(f"--- sample {state['n']} ---")
                print(f"vertexShader: {shader or 'NONE (fixed-function)'}")
                print(f"VIEW {'(identity!)' if vid else ''}:\n{fmt_mat(view) if view else '  <null>'}")
                print(f"PROJ:\n{fmt_mat(proj) if proj else '  <null>'}")
                if p.get("vsc"):
                    vsc = p["vsc"]
                    print("VS const c0..c7:")
                    for i in range(8):
                        print("  c%-2d [%s]" % (i, " ".join(f"{vsc[i*4+c]:+9.3f}" for c in range(4))))
                print()
            else:
                pos = cam_world_pos(view) if (view and not vid) else None
                f = fov_deg(proj)
                if vid:
                    print(f"[{state['n']:3d}] VIEW=identity")
                elif pos:
                    # camera world basis = columns of view rotation; forward=(m2,m6,m10)
                    fwd = (view[2], view[6], view[10])
                    yaw = math.degrees(math.atan2(fwd[1], fwd[0]))
                    pitch = math.degrees(math.asin(max(-1.0, min(1.0, fwd[2]))))
                    vp = p.get("vp")
                    vpstr = f"  vp={vp[2]}x{vp[3]}@({vp[0]},{vp[1]})" if vp else ""
                    print(f"[{state['n']:3d}] cam={fmt_vec(pos)} yaw={yaw:+7.1f} pitch={pitch:+6.1f}"
                          + (f" fovY={f:.1f}" if f else "") + vpstr)
                else:
                    print(f"[{state['n']:3d}] view=<null>")

    script.on("message", on_message)
    script.load()
    print(f"probing for {args.seconds:.0f}s -- move/turn the client now...\n")
    time.sleep(args.seconds)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    print(f"\ndone ({state['n']} samples).")


if __name__ == "__main__":
    sys.exit(main())
