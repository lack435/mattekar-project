"""Rebuild the two tiered red giants and the thin surviving top from SourceArt."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tree_spray_material import build


build('/Game/Mattekar/Rendition/WorldArt/RedGiants',
      ('red-spire', 'red-spire-v1', 'red-spire-v2', 'red-fir', 'red-snag'),
      'M_RedGiants', 'RedGiant', 'Fir tips and furrowed red bark', r"""
BarkHeight=0;
[branch] if (UV.x < 1.5)
{
 float3 Fir = Spray*Color.rgb*float3(1.43,1.22,1.66);
 return Fir*lerp(float3(1,1,1), float3(.20,.91,.12), saturate(Winter)*saturate(Cover));
}
// Match deep red-brown furrows and paler weathered fibrous ridge crests.
// Pull neon orange saturation down so low sun stays rich redwood red-brown.
float cord=saturate(BarkMap.b);
float ridge=smoothstep(.06,.88,cord);
float3 tone=lerp(float3(.18,.12,.10),float3(1.62,1.80,1.84),ridge);
float3 wood=Color.rgb*tone;
float lum=dot(wood,float3(.299,.587,.114));
wood=lerp(float3(lum,lum,lum),wood,lerp(.94,.78,ridge));
float moss=smoothstep(.42,.86,cord)*(1-smoothstep(83,687,Local.z))
          *saturate((Color.g/max(Color.r,.001)-.30)*4.5)*smoothstep(.05,.12,Color.r);
return lerp(wood,float3(.086,.132,.024)*(.42+cord),moss);
""")
