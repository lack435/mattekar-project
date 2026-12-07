"""Save the membrane film and clock-driven pigment for the wide room's floor growth."""
from pathlib import Path
import unreal
from import_cottage_props import promote
from material_graph_edit import batch, quiet, require_no_play_session, surface_node
from material_weather_intent import exempt

SOURCE = Path(unreal.Paths.project_dir())/"SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines"
ROOT = "/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines/"

def build():
    require_no_play_session("Saving floor growth materials")
    edit = unreal.MaterialEditingLibrary
    props = dict(Colour="MP_BASE_COLOR", Roughness="MP_ROUGHNESS", Specular="MP_SPECULAR",
                 Opacity="MP_OPACITY", Emissive="MP_EMISSIVE_COLOR")
    for role in ("film", "light"):
        material = unreal.new_object(unreal.Material)
        with batch(material) as compiled:
            bindings = {"UV":edit.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)}
            quiet(material,"two_sided",True)
            if role == "film":
                quiet(material,"blend_mode",unreal.BlendMode.BLEND_TRANSLUCENT)
                quiet(material,"translucency_lighting_mode",unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
                outputs = (("Colour",3),("Roughness",1),("Specular",1),("Opacity",1))
            else:
                quiet(material,"blend_mode",unreal.BlendMode.BLEND_ADDITIVE)
                quiet(material,"shading_model",unreal.MaterialShadingModel.MSM_UNLIT)
                bindings["GameTime"] = edit.create_material_expression(material,unreal.MaterialExpressionTime)
                outputs = (("Emissive",3),)
            channels = surface_node(material,(SOURCE/("floor_"+role+".hlsl")).read_text(encoding="ascii"),bindings,outputs)
            for name, node in channels.items():
                if not edit.connect_material_property(node,"",getattr(unreal.MaterialProperty,props[name])):
                    raise RuntimeError("Cannot bind floor "+name)
        if compiled.errors:
            raise RuntimeError(str(compiled.errors))
        promote(exempt(material,"interior"),ROOT+"M_floor_"+role)

if __name__ == "__main__":
    build()
