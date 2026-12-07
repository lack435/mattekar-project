#!/usr/bin/env python3
"""Correlate the D3D9 camera with the player object, read at the same instant.

Goal: pin the camera's coordinate space. Prints, per sample:
  player: AC cell-local origin + heading (from the pure-Z quaternion)
  camera: render-space position + yaw/pitch (from the VIEW matrix), FOV
  rel:    camera radius from render origin, and (cam_yaw - player_heading)

Move and turn the client while this runs. Client must be in-world.
Usage:  py re/tools/frida/ac_correlate.py [--seconds N]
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
    sys.exit("frida not installed")

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import _load  # noqa: E402

# cam_correlate.js `#include`s _endscene.js, so it MUST be loaded via _load.read_script():
# a plain open().read() would leave the marker an unsubstituted comment.
SCRIPT = "cam_correlate"
PROC = "acclient.exe"


def cam_pos(v):
    # camera world pos = -t * R^T (dot t with the ROWS of the rotation, not columns)
    return (-(v[12]*v[0] + v[13]*v[1] + v[14]*v[2]),
            -(v[12]*v[4] + v[13]*v[5] + v[14]*v[6]),
            -(v[12]*v[8] + v[13]*v[9] + v[14]*v[10]))


def cam_yaw_pitch(v):
    fwd = (v[2], v[6], v[10])
    yaw = math.degrees(math.atan2(fwd[1], fwd[0]))
    pitch = math.degrees(math.asin(max(-1.0, min(1.0, fwd[2]))))
    return yaw, pitch


def player_heading(q):
    # AC heading is rotation about Z: q = (cos(t/2), 0, 0, sin(t/2)) -> t = 2*atan2(z,w)
    return math.degrees(2.0 * math.atan2(q["z"], q["w"]))


def fov_deg(p):
    return math.degrees(2.0 * math.atan(1.0 / p[5])) if (p and abs(p[5]) > 1e-6) else float("nan")


def norm180(a):
    while a > 180:
        a -= 360
    while a < -180:
        a += 360
    return a


def solve(A, b):
    """Gaussian elimination for a small dense system A x = b (no numpy)."""
    n = len(b)
    M = [row[:] + [b[i]] for i, row in enumerate(A)]
    for col in range(n):
        piv = max(range(col, n), key=lambda r: abs(M[r][col]))
        if abs(M[piv][col]) < 1e-12:
            return None
        M[col], M[piv] = M[piv], M[col]
        for r in range(n):
            if r != col:
                f = M[r][col] / M[col][col]
                for c in range(col, n + 1):
                    M[r][c] -= f * M[col][c]
    return [M[i][n] / M[i][i] for i in range(n)]


def sphere_fit(pts):
    """Least-squares sphere: returns (center(x,y,z), radius, rms_residual)."""
    if len(pts) < 6:
        return None
    A = [[0.0] * 4 for _ in range(4)]
    rhs = [0.0] * 4
    for (x, y, z) in pts:
        row = [2 * x, 2 * y, 2 * z, 1.0]
        d = x * x + y * y + z * z
        for i in range(4):
            rhs[i] += row[i] * d
            for j in range(4):
                A[i][j] += row[i] * row[j]
    sol = solve(A, rhs)
    if sol is None:
        return None
    a, b, c, dterm = sol
    r2 = dterm + a * a + b * b + c * c
    if r2 <= 0:
        return None
    R = math.sqrt(r2)
    res = math.sqrt(sum((math.sqrt((x - a) ** 2 + (y - b) ** 2 + (z - c) ** 2) - R) ** 2 for (x, y, z) in pts) / len(pts))
    return ((a, b, c), R, res)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=20.0)
    args = ap.parse_args()

    session = ac_frida_target.attach(PROC)
    script = session.create_script(_load.read_script(SCRIPT))

    st = {"n": 0, "last": None, "pts": [], "porig": []}

    def on_message(msg, _data):
        if msg.get("type") != "send":
            print("ERR", msg, file=sys.stderr)
            return
        p = msg["payload"]
        t = p.get("type")
        if t == "info":
            print(f"EndScene={p['endScene']} (d3d9.dll+{p.get('rva')})  "
                  f"CObjectMaint global={p.get('objMaintGlobal')}\n")
            print(f"{'#':>3} | {'player origin (cell-local)':^26} {'hdg':>6} | "
                  f"{'camera render pos':^24} {'yaw':>7} {'pitch':>6} | {'radius':>6} {'yaw-hdg':>7}")
        elif t == "pump":
            # Only sent on failure: EndScene did not resolve, so no hook was installed
            # and no samples will arrive. There is deliberately no fallback RVA.
            print(f"EndScene did NOT resolve: {p.get('error')}\n"
                  f"  no hook installed -- refusing to attach to a guessed address.",
                  file=sys.stderr)
        elif t in ("error", "fatal"):
            print(f"[{t}] {p['msg']}", file=sys.stderr)
        elif t == "frame":
            st["n"] += 1
            v, pl = p.get("view"), p.get("player")
            if not v:
                return
            cy, cp = cam_yaw_pitch(v)
            cx, cyp, cz = cam_pos(v)
            st["pts"].append((cx, cyp, cz))   # collected for the end-of-run sphere fit
            if pl:
                st["porig"].append((pl["origin"]["x"], pl["origin"]["y"], pl["origin"]["z"]))
            # Skip frames that barely changed (so only real motion prints).
            sig = (round(cx, 1), round(cyp, 1), round(cz, 1), round(cy, 0),
                   round(pl["origin"]["x"], 1) if pl else 0, round(pl["origin"]["y"], 1) if pl else 0)
            if st["last"] is not None and sig == st["last"]:
                return
            st["last"] = sig
            radius = math.sqrt(cx*cx + cyp*cyp + cz*cz)
            if pl:
                o, hdg = pl["origin"], player_heading(pl["quat"])
                po = f"({o['x']:+7.2f},{o['y']:+7.2f},{o['z']:+7.2f})"
                rel = norm180(cy - hdg)
                print(f"{st['n']:>3} | {po:^26} {hdg:+6.1f} | "
                      f"({cx:+7.2f},{cyp:+7.2f},{cz:+7.2f}) {cy:+7.1f} {cp:+6.1f} | {radius:6.1f} {rel:+7.1f}")
            else:
                print(f"{st['n']:>3} | {'<no player>':^26} {'':>6} | "
                      f"({cx:+7.2f},{cyp:+7.2f},{cz:+7.2f}) {cy:+7.1f} {cp:+6.1f} | {radius:6.1f}")

    script.on("message", on_message)
    script.load()
    print(f"correlating for {args.seconds:.0f}s -- walk AND turn the client...\n")
    time.sleep(args.seconds)
    try:
        script.unload()
    except Exception:
        pass
    session.detach()
    print(f"\ndone ({st['n']} samples).")

    # Sphere fit over the camera positions => the orbit pivot (camera target).
    fit = sphere_fit(st["pts"])
    if fit:
        (a, b, c), R, res = fit
        print(f"\nORBIT FIT: pivot=({a:+.2f}, {b:+.2f}, {c:+.2f})  radius={R:.2f}  rms={res:.2f}  (n={len(st['pts'])})")
    if st["porig"]:
        xs = [p[0] for p in st["porig"]]; ys = [p[1] for p in st["porig"]]; zs = [p[2] for p in st["porig"]]
        rng = (max(xs) - min(xs), max(ys) - min(ys), max(zs) - min(zs))
        print(f"player origin range during run: dx={rng[0]:.2f} dy={rng[1]:.2f} dz={rng[2]:.2f} "
              f"(small => clean pure-rotation; last={st['porig'][-1]})")


if __name__ == "__main__":
    sys.exit(main())
