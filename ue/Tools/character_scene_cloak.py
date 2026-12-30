"""Build who stands in a character scene for a character never seen on this PC (#10342), with PIE stopped: a long hooded
cloak closed in front, one flat dark with a soft light edge. Nobody knows the character's heritage or gender there, so
nothing of a body shows. The shape faces -Y, as the game's bodies do, in centimetres.
"""
from math import cos, pi, sin
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/CharacterScreens'
MATERIAL = 'M_CharacterSceneCloak'
# Under the look, which only a translucent material can find its outline for: solid, so that no fire or light behind the
# figure draws over it.
SOLID = 'M_CharacterSceneCloakSolid'
MESH = 'SM_CharacterSceneCloak'

# Height, half width, half depth, from the hem up to the hood's top. With the hood about 193 cm, between a human's 184 and
# the taller heritages' 208 to 236.
OUTLINE = [
    (0, 32.2, 26.5), (13, 32.0, 25.7), (64, 31.4, 22.8), (112, 30.7, 20.1), (135, 30.1, 18.6), (144, 29.0, 17.6),
    (151, 26.4, 16.5), (155.5, 21.7, 15.0), (159.5, 16.2, 13.6), (163, 12.9, 12.9), (168, 12.3, 13.5),
    (174.5, 12.6, 13.8), (181, 11.8, 12.8), (186, 9.4, 10.4), (190.5, 5.9, 6.8), (192.8, 2.6, 3.0), (193.5, 0.05, 0.05)]
SIDES = 72
RINGS = 70
# How deep the folds are at the hem, as a share of the width; none from the chest up.
FOLDS = 0.07
FOLDS_FROM, FOLDS_TO = 20.0, 135.0

# The light runs along the outline alone, never along a fold: Out is how much of what is within Reach centimetres on the
# screen is not the figure, by custom depth, 0 well inside it and about a half at its edge.
CLOAK = """
float Pixels = Reach * ResolvedView.ViewToClip[1][1] * 0.5 * Size.y / Depth;
float Out = 0;
for (int Index = 0; Index < 48; ++Index)
{
    float Angle = Index * 2.39996;
    float2 Offset = float2(cos(Angle), sin(Angle)) * Pixels * sqrt((Index + 0.5) / 48.0);
    Out += SceneTextureLookup(ViewportUVToSceneTextureUV(UV + Offset / Size, 13), 13, false).r > Depth + 250 ? 1 : 0;
}
float Edge = smoothstep(0.02, 0.55, Out / 48);
float Up = saturate(Local.z / 180);
return (Dark * (0.7 + 0.6 * Up) + Rim * Edge * Edge * (0.3 + 0.7 * Up)) * Exposure;
"""


def smooth(low, high, value):
    share = min(max((value - low) / (high - low), 0.0), 1.0)
    return share * share * (3 - 2 * share)


def slopes(heights, values):
    """Slopes for a curve through the points that never swings past one of them."""
    steps = [(values[i + 1] - values[i]) / (heights[i + 1] - heights[i]) for i in range(len(heights) - 1)]
    inner = [0.0 if a * b <= 0 else 2 * a * b / (a + b) for a, b in zip(steps, steps[1:])]
    return [steps[0]] + inner + [steps[-1]]


def rings():
    heights = [point[0] for point in OUTLINE]
    columns = [[point[column] for point in OUTLINE] for column in (1, 2)]
    tangents = [slopes(heights, column) for column in columns]
    top = heights[-1]
    result = []
    for z in sorted({top * i / RINGS for i in range(RINGS + 1)} | set(heights)):
        i = min(max(j for j in range(len(heights)) if heights[j] <= z), len(heights) - 2)
        span = heights[i + 1] - heights[i]
        t = (z - heights[i]) / span
        width, depth = (
            (2 * t**3 - 3 * t * t + 1) * c[i] + (t**3 - 2 * t * t + t) * span * m[i]
            + (3 * t * t - 2 * t**3) * c[i + 1] + (t**3 - t * t) * span * m[i + 1]
            for c, m in zip(columns, tangents))
        fold = FOLDS * (1 - smooth(FOLDS_FROM, FOLDS_TO, z))
        ring = []
        for side in range(SIDES):
            a = 2 * pi * side / SIDES
            out = 1 + fold * (0.6 * cos(7 * a + 0.7) + 0.4 * cos(11 * a + 2.1))
            ring.append((width * out * cos(a), depth * out * sin(a), z))
        result.append(ring)
    return result


def asset(name, kind, factory):
    path = ROOT + '/' + name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        return unreal.load_asset(path)
    return unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, kind, factory)


def save(target):
    if not unreal.EditorAssetLibrary.save_loaded_asset(target, False):
        raise RuntimeError('Cannot save ' + target.get_path_name())


def check(material, compiled):
    errors = list(compiled.errors) + list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:
        raise RuntimeError(str(errors))


def build_solid():
    material = asset(SOLID, unreal.Material, unreal.MaterialFactoryNew())
    with batch(material) as compiled:
        clear_expressions(material)
        # Black: nothing is connected.
        material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    check(material, compiled)
    save(material)
    return material


def build_look():
    material = asset(MATERIAL, unreal.Material, unreal.MaterialFactoryNew())
    edit = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        clear_expressions(material)
        for name, value in {
                'blend_mode': unreal.BlendMode.BLEND_TRANSLUCENT,
                'shading_model': unreal.MaterialShadingModel.MSM_UNLIT}.items():
            material.set_editor_property(name, value)

        def make(kind, y, **properties):
            node = edit.create_material_expression(material, kind, -700, y)
            for name, value in properties.items():
                node.set_editor_property(name, value)
            return node

        local = edit.create_material_expression(material, unreal.MaterialExpressionSubtract, -500, 600)
        for source, pin in [(make(unreal.MaterialExpressionWorldPosition, 600), 'A'),
                            (make(unreal.MaterialExpressionActorPositionWS, 700), 'B')]:
            if not edit.connect_material_expressions(source, '', local, pin):
                raise RuntimeError('Cannot connect the height')
        inputs = {
            'Dark': make(unreal.MaterialExpressionVectorParameter, 0, parameter_name='Dark',
                         default_value=unreal.LinearColor(0.013, 0.013, 0.016, 1)),
            'Rim': make(unreal.MaterialExpressionVectorParameter, 200, parameter_name='Rim',
                        default_value=unreal.LinearColor(0.25, 0.21, 0.155, 1)),
            'Reach': make(unreal.MaterialExpressionScalarParameter, 400, parameter_name='Reach', default_value=3.4),
            'Exposure': make(unreal.MaterialExpressionEyeAdaptationInverse, 500),
            'Local': local,
            'Depth': make(unreal.MaterialExpressionPixelDepth, 800),
            'Size': make(unreal.MaterialExpressionViewSize, 900),
            'UV': make(unreal.MaterialExpressionScreenPosition, 1000),
            # Has custom depth there to look up.
            'Figure': make(unreal.MaterialExpressionSceneTexture, 1100,
                           scene_texture_id=unreal.SceneTextureId.PPI_CUSTOM_DEPTH),
        }
        node = edit.create_material_expression(material, unreal.MaterialExpressionCustom, -300, 0)
        quiet(node, 'code', CLOAK)
        quiet(node, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        node.set_editor_property('inputs', pins)
        for name, source in inputs.items():
            if not edit.connect_material_expressions(source, '', node, name):
                raise RuntimeError('Cannot connect ' + name)
        whole = make(unreal.MaterialExpressionConstant, 1300, r=1.0)
        for source, output in [(node, unreal.MaterialProperty.MP_EMISSIVE_COLOR),
                               (whole, unreal.MaterialProperty.MP_OPACITY)]:
            if not edit.connect_material_property(source, '', output):
                raise RuntimeError('Cannot connect ' + str(output))
    check(material, compiled)
    save(material)


def build_mesh(solid):
    path = ROOT + '/' + MESH
    # Made anew: rebuilding one just loaded frees what the renderer still sets up, which ends the editor.
    if unreal.EditorAssetLibrary.does_asset_exist(path) and not unreal.EditorAssetLibrary.delete_asset(path):
        raise RuntimeError('Cannot replace ' + path)
    mesh = asset(MESH, unreal.StaticMesh, None)
    description = unreal.StaticMesh.create_static_mesh_description(mesh)
    group = description.create_polygon_group()
    corners = []
    for ring in rings():
        corners.append([description.create_vertex() for _ in ring])
        for vertex, point in zip(corners[-1], ring):
            description.set_vertex_position(vertex, unreal.Vector(*point))

    def triangle(*vertices):
        description.create_triangle(group, [description.create_vertex_instance(vertex) for vertex in vertices])

    for low, high in zip(corners, corners[1:]):
        for side in range(SIDES):
            after = (side + 1) % SIDES
            triangle(low[side], high[side], high[after])
            triangle(low[side], high[after], low[after])
    for side in range(1, SIDES - 1):
        triangle(corners[0][0], corners[0][side], corners[0][side + 1])
        triangle(corners[-1][0], corners[-1][side + 1], corners[-1][side])
    mesh.build_from_static_mesh_descriptions([description], False, False)
    mesh.set_editor_property('static_materials', [unreal.StaticMaterial(solid, 'Cloak')])
    save(mesh)
    return mesh


def build():
    require_no_play_session('Building the cloaked figure')
    build_look()
    mesh = build_mesh(build_solid())
    print('CHARACTER_SCENE_CLOAK_SAVED', mesh.get_path_name(), mesh.get_bounding_box().max, mesh.get_num_triangles(0))


if __name__ == '__main__':
    build()
