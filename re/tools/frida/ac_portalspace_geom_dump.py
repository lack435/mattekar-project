import json, os, struct, sys, time, frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)
import _load  # sibling: resolves the `// #include _endscene.js` marker
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__)); OUT=os.path.join(HERE,"tunnel"); os.makedirs(OUT,exist_ok=True)
dest=sys.argv[1] if len(sys.argv)>1 else "lifestone"
sess=ac_frida_target.attach()
sc=sess.create_script(_load.read_script("portalspace_geom_dump", HERE))
state={"vb":None,"ib":None,"subsets":[],"stride":None,"ibfmt":None}
def onmsg(msg,data):
    p=msg.get("payload",msg)
    t=p.get("type") if isinstance(p,dict) else None
    if t=="vb": state["vb"]=bytes(data); state["stride"]=p["stride"]; print("  VB",p["size"],"stride",p["stride"])
    elif t=="ib": state["ib"]=bytes(data); state["ibfmt"]=p["fmt"]; print("  IB",p["size"],"fmt",p["fmt"])
    elif t=="subset": state["subsets"].append(p); print("  subset",json.dumps(p))
    elif t=="tex":
        w,h,pitch=p["w"],p["h"],p["pitch"]
        img=Image.frombuffer("RGBA",(w,h),bytes(data),"raw","BGRA",pitch,1).convert("RGBA")
        fn=os.path.join(OUT,f"tex_{p['tag']}_{w}x{h}.png"); img.save(fn); print("  TEX",p["tag"],f"{w}x{h} -> {fn}")
    else: print("  evt:",json.dumps(p))
sc.on("message",onmsg); sc.load()
sc.exports_sync.start()
fire=sc.exports_sync.fire_lifestone if dest=="lifestone" else sc.exports_sync.fire_marketplace
print(">>> fire",dest,"->",fire())
t=time.time()+28
while time.time()<t:
    time.sleep(1)
    if sc.exports_sync.done() and len(state["subsets"])>=2: time.sleep(1); break
try: sc.unload(); sess.detach()
except Exception: pass
# build OBJ
if state["vb"] and state["ib"]:
    stride=state["stride"]; vb=state["vb"]; nv=len(vb)//stride
    verts=[]; uvs=[]
    for i in range(nv):
        o=i*stride
        x,y,z=struct.unpack_from("<3f",vb,o)
        u,v=struct.unpack_from("<2f",vb,o+28)  # uv0 at +28
        verts.append((x,y,z)); uvs.append((u,v))
    idx=struct.unpack_from("<%dH"%(len(state["ib"])//2),state["ib"],0)
    objp=os.path.join(OUT,"tunnel.obj")
    with open(objp,"w") as f:
        for (x,y,z) in verts: f.write(f"v {x:.5f} {y:.5f} {z:.5f}\n")
        for (u,v) in uvs: f.write(f"vt {u:.5f} {v:.5f}\n")
        for s in sorted(state["subsets"],key=lambda s:s["startIdx"]):
            f.write(f"g subset_pc{s['primCount']}\n")
            st=s["startIdx"]; n=s["primCount"]
            for k in range(n):
                a,b,c=idx[st+k*3]+1,idx[st+k*3+1]+1,idx[st+k*3+2]+1
                f.write(f"f {a}/{a} {b}/{b} {c}/{c}\n")
    # bbox
    xs=[v[0] for v in verts]; ys=[v[1] for v in verts]; zs=[v[2] for v in verts]
    print(f"\nOBJ -> {objp}  verts={nv} tris={sum(s['primCount'] for s in state['subsets'])}")
    print(f"bbox x[{min(xs):.2f},{max(xs):.2f}] y[{min(ys):.2f},{max(ys):.2f}] z[{min(zs):.2f},{max(zs):.2f}]")
    with open(os.path.join(OUT,"raw_vb.bin"),"wb") as f: f.write(vb)
    with open(os.path.join(OUT,"raw_ib.bin"),"wb") as f: f.write(state["ib"])
    json.dump(state["subsets"],open(os.path.join(OUT,"subsets.json"),"w"),indent=1)
else:
    print("no VB/IB captured")
