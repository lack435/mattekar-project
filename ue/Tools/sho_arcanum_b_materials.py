"""Save B's accepted circular leading over the existing Sho glass/weather graph."""
from pathlib import Path
import unreal
from import_cottage_props import promote
from sho_arcanum_materials import surface_copy

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/ArcanumB'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/ArcanumB/'


def build():
    source=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Sho/Arcanum/M_glass')
    if not source:raise RuntimeError('Missing accepted Sho glass')
    leading=(SOURCE/'window_leading.hlsl').read_text(encoding='ascii')
    def change(code):
        line='float lead=max(came.x,came.y);'
        seed='float pane=field.hash(float3(floor(diamond),29));'
        tint='glass*=.84+.16*pane;'
        if not all(code.count(text)==1 for text in (line,seed,tint)):
            raise RuntimeError('Saved glass surface changed')
        return code.replace(line,line+'\n'+leading).replace(seed,seed+
            '\nif(RoundelWindow) pane=.35+.3*field.hash(float3(floor(RoundelCell),WindowIndex+71.));').replace(tint,tint+
            '\nif(RoundelWindow) {\n'
            ' float visibility=saturate(1.-max(fwidth(WindowCoordinate),fwidth(Model.z))*1.4);\n'
            ' float grain=field.hash(floor(Model*1.4)+float3(17.,9.,23.));\n'
            ' glass*=float3(.88,.90,.76)*(.80+.22*ripple)*lerp(1.,.72+.56*grain,visibility*.45);\n'
            '}')
    material=surface_copy(source,'M_ArcanumBRoundelWindows','struct GlassField',change)
    saved=promote(material,ROOT+'M_glass')
    return dict(glass=saved)
