import json,os,sys,time,frida
import ac_frida_target  # attaches to this checkout's client by pid (#4718)
import _load  # sibling: resolves the `// #include _endscene.js` marker
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__)); OUT=os.path.join(HERE,"tunnel"); os.makedirs(OUT,exist_ok=True)
dest=sys.argv[1] if len(sys.argv)>1 else "lifestone"
sess=ac_frida_target.attach(); sc=sess.create_script(_load.read_script("portalspace_tex_grab", HERE))
got=[]
def onmsg(msg,data):
    p=msg.get("payload",msg); t=p.get("type") if isinstance(p,dict) else None
    if t=="tex":
        w,h,pitch=p["w"],p["h"],p["pitch"]
        img=Image.frombuffer("RGBA",(w,h),bytes(data),"raw","BGRA",pitch,1).convert("RGBA")
        # upscale x8 nearest for visibility
        big=img.resize((w*8,h*8),Image.NEAREST)
        fn=os.path.join(OUT,f"swirl_{p['tag']}_{w}x{h}.png"); img.save(fn); big.save(fn.replace(".png","_x8.png"))
        got.append(p['tag']); print("  TEX",p["tag"],f"{w}x{h} -> {fn}")
    else: print("  evt:",json.dumps(p))
sc.on("message",onmsg); sc.load(); sc.exports_sync.start()
fire=sc.exports_sync.fire_lifestone if dest=="lifestone" else sc.exports_sync.fire_marketplace
print(">>> fire",dest,"->",fire())
t=time.time()+28
while time.time()<t:
    time.sleep(1)
    if len(got)>=2: break
try: sc.unload(); sess.detach()
except Exception: pass
