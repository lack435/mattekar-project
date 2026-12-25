"""How much of the sky light an outdoor banner keeps. AcWallArtAmbient sets the share per placement."""
import unreal

import surface_weather_graph
from autumn_birch_material import custom

# AcPrimitiveDataSlots::OutdoorSkyShare: the share of the sky light an outdoor crest banner takes, 0 for all of it.
SKY_SHARE_DATA = 14

# Lumen brightens a material's occlusion on bright dyes (AOMultiBounce, on the albedo up to .5) to stand in for
# bounced light. Solve for the occlusion that leaves the share asked for on the dye's strongest channel.
SKY_SHARE = """
if (Share <= 0) return 1;
float Dye = min(max(Colour.r, max(Colour.g, Colour.b)), .5);
float3 Bounce = float3(2.0404*Dye - .3324, .6417 - 4.7951*Dye, 2.7552*Dye + .6903);
float Low = 0, High = Share;
for (int Step = 0; Step < 8; Step++)
{
    float Middle = .5*(Low + High);
    if (max(Middle, ((Middle*Bounce.x + Bounce.y)*Middle + Bounce.z)*Middle) < Share) Low = Middle;
    else High = Middle;
}
return High;
"""


def share_sky(material):
    """Keep an outdoor banner's share of the sky light through occlusion, which leaves direct light alone."""
    editing = unreal.MaterialEditingLibrary
    share = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
    for key, value in dict(parameter_name='OutdoorSkyShare', default_value=0., use_custom_primitive_data=True,
                           primitive_data_index=SKY_SHARE_DATA).items():
        share.set_editor_property(key, value)
    kept = custom(material, 'Share of the sky light', SKY_SHARE, [
        ('Colour', surface_weather_graph.property_source(material, unreal.MaterialProperty.MP_BASE_COLOR), ''),
        ('Share', share, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    if not editing.connect_material_property(kept, '', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION):
        raise RuntimeError('Cannot share the sky light with a banner')
