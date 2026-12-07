"""Stationary cooled-crust shading layered over the authored lava fissures."""

import unreal


def build(mat, projection, heat, color, normal, surface):
    mel = unreal.MaterialEditingLibrary

    def custom(description, code, sources, y):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom, 2820, y)
        node.set_editor_property('description', description)
        node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for name in sources:
            field = unreal.CustomInput()
            field.set_editor_property('input_name', name)
            inputs.append(field)
        node.set_editor_property('inputs', inputs)
        node.set_editor_property('code', code)
        for name, source in sources.items():
            if not mel.connect_material_expressions(source, '', node, name):
                raise RuntimeError('lava crust connection failed: '+name)
        return node

    field = custom('Stationary irregular lava crust plates', """
// Uneven cells vary the cold body without altering the authored emissive mask.
float2 P = ProjectedXY / 170.0;
P += 0.30*sin(P.yx*0.73 + float2(2.1,5.7));
float2 I = floor(P), F = frac(P);
float First = 100.0, Second = 100.0, Plate = 0.0;
[unroll] for (int Y=-1; Y<=1; ++Y)
[unroll] for (int X=-1; X<=1; ++X)
{
    float2 C = float2(X,Y), K = I+C;
    float2 H = frac(sin(float2(dot(K,float2(127.1,311.7)),
                               dot(K,float2(269.5,183.3))))*43758.5453);
    float2 D = C + 0.15 + H*0.70 - F;
    float Distance = dot(D,D);
    if (Distance < First)
    {
        Second = First; First = Distance; Plate = H.x;
    }
    else Second = min(Second,Distance);
}
float Edge = 1.0-smoothstep(0.015,0.10,Second-First);
// The existing authored fissures locate the cooled shoulders around hot seams.
float Margin = smoothstep(0.015,0.18,Heat)*(1.0-smoothstep(0.35,0.75,Heat));
return float3(Plate,Edge,Margin);
""", {'ProjectedXY': projection, 'Heat': heat}, -440)
    color = custom('Cooled lava crust margin darkening', """
// Keep authored craggy basalt intact without imposing a flat Voronoi polygon grid;
// only darken the cooled rim margins right beside active fissures.
return Color * lerp(1.0, 0.74, Field.z);
""", {'Field': field, 'Color': color}, -360)
    normal = custom('Lava authored chipped edge relief', """
float Relief = lerp(1.05, 1.32, Field.z);
return normalize(float3(Normal.xy * Relief, Normal.z));
""", {'Field': field, 'Normal': normal}, -280)
    surface = custom('Dry cooled lava crust roughness', """
float Rough = max(Surface.r, 0.56);
Rough = lerp(Rough, max(Rough, 0.86), Field.z * 0.65);
return float3(Rough, Surface.gb);
""", {'Field': field, 'Surface': surface}, -200)
    return color, normal, surface
