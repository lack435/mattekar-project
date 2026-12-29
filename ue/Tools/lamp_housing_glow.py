"""The light a lamp throws on its own housing (#10201), as emission on the housing's finish, and its light profile's import.

The metal round a flame is lit far past what the lamp's light, an emitter about as wide as the lamp, gives it. The glow
follows primitive data 0, which is 0 while the lamp is dark, so a mesh that shares the finish and never sets it stays as it
was. The Holtburg street lamp has its own copy of this rule in preview_holtburg_lanterns.py.

In the editor, without a play session:  py lamp_housing_glow.py
relights the saved finishes and imports the light profiles; the importers that write the finishes call light() too.

    py lamp_housing_glow.py export
writes the housings' meshes to Saved/LampHousings, where lamp_light_profile.py reads the shapes it traces.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from manifest_io import write_json_atomic
from material_graph_edit import mesh_position, require_no_play_session

MARK = 'LampHousingGlow'
WARM = (1, .50, .17)
# Flame: its middle in the mesh's own cm. Tint: the flame's colour on the metal. Above: the heights the glow fades in over,
# which keep it off a post. Strength: what brings each lamp's own drive of data 0 to the street lamp's glow (303 at night).
LAMPS = {
    # FixtureGlow. Half as strong: through blue glass a full glow turned the copper to pale stone.
    'gharundim-lamp': {'flame': (0, 0, 119), 'tint': (.36, .62, 1), 'above': (92, 104), 'strength': .5},
    # LampGlow, which follows the lantern's light: 1.49 indoors, and a quarter of that on the Gharu'ndim lantern.
    'wall-lantern': {'flame': (0, 0, -36), 'tint': WARM, 'above': None, 'strength': 203},
    'gharundim-hanging-lantern': {'flame': (0, 0, 20), 'tint': WARM, 'above': None, 'strength': 815},
}
PROPS = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
GHARUNDIM = '/Game/Mattekar/Rendition/WorldArt/Gharundim/'
FINISHES = {
    PROPS + 'M_lantern_iron': 'wall-lantern',
    PROPS + 'M_lantern_edge': 'wall-lantern',
    GHARUNDIM + 'BazaarInterior/M_lamp_body': 'gharundim-lamp',
    GHARUNDIM + 'BazaarInterior/M_lamp_bronze': 'gharundim-lamp',
    GHARUNDIM + 'HangingLantern/M_iron': 'gharundim-hanging-lantern',
    GHARUNDIM + 'HangingLantern/M_bronze': 'gharundim-hanging-lantern',
}

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition'
PROFILES = {
    'Holtburg/wall-lantern.ies': '/Game/Mattekar/Rendition/Holtburg/Fixtures/LP_WallLantern',
    'WorldArt/Gharundim/BazaarInterior/gharundim-lamp.ies': GHARUNDIM + 'BazaarInterior/LP_LampPost',
    'WorldArt/Gharundim/HangingLantern/gharundim-hanging-lantern.ies': GHARUNDIM + 'HangingLantern/LP_HangingLantern',
}
# The opaque parts of each housing: a mesh and the slots to keep (None: all).
HOUSINGS = {
    'wall-lantern': [(PROPS + 'SM_wall_lantern_iron', None), (PROPS + 'SM_wall_lantern_edge', None)],
    'gharundim-lamp': [(GHARUNDIM + 'BazaarInterior/SM_LampPost', ('body', 'bronze'))],
    'gharundim-hanging-lantern': [(GHARUNDIM + 'HangingLantern/SM_HangingLantern', ('edge', 'iron', 'fuel'))],
}


def light_profile(source, path):
    """Import a lamp's light profile (lamp_light_profile.py writes them)."""
    folder, name = path.rsplit('/', 1)
    task = unreal.AssetImportTask()
    for key, value in {'filename': str(SOURCE / source), 'destination_path': folder, 'destination_name': name,
                       'automated': True, 'replace_existing': True, 'save': False}.items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.load_asset(path)
    if not isinstance(asset, unreal.TextureLightProfile) or not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Light profile import failed: ' + name)


def export():
    directory = Path(unreal.Paths.project_saved_dir()) / 'LampHousings'
    directory.mkdir(parents=True, exist_ok=True)
    for name, meshes in HOUSINGS.items():
        vertices, triangles = [], []
        for path, slots in meshes:
            mesh = unreal.load_asset(path)
            lod = next((i for i in range(mesh.get_num_lods()) if mesh.get_num_triangles(i) <= 5000), mesh.get_num_lods() - 1)
            for section in range(mesh.get_num_sections(lod)):
                if slots and not any(slot in str(mesh.static_materials[section].material_slot_name) for slot in slots):
                    continue
                points, indices = unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh, lod, section)[:2]
                triangles += [index + len(vertices) for index in indices]
                vertices += [[round(value, 3) for value in point.to_tuple()] for point in points]
        write_json_atomic(directory / (name + '.json'), {'vertices': vertices, 'triangles': triangles})
        print('LAMP_HOUSING_EXPORT', name, len(triangles) // 3)


def glow_code(flame, tint, above, strength):
    head = 'smoothstep(%g, %g, Position.z)' % above if above else '1'
    return """
float3 ToFlame = float3(%g, %g, %g) - Position;
float Distance2 = dot(ToFlame, ToFlame);
float Facing = saturate(dot(normalize(Normal), ToFlame * rsqrt(max(Distance2, 1))));
float3 Lit = (min(Base, .12) + float3(.022, .016, .010)) * float3(%g, %g, %g);
return Lit * (Facing + .1) * 576 / (Distance2 + 60) * %s * LampGlow * %g;""" % (*flame, *tint, head, strength)


def light(material, lamp):
    """Add the lamp's glow to a finished graph, or bring the glow it already has up to date."""
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    code = glow_code(**LAMPS[lamp])
    emission = editing.get_material_property_input_node(material, prop.MP_EMISSIVE_COLOR)
    if emission:
        if not isinstance(emission, unreal.MaterialExpressionCustom) or emission.get_editor_property('description') != MARK:
            raise RuntimeError('This finish already emits: ' + material.get_name())
        emission.set_editor_property('code', code)
    else:
        def node(kind, **values):
            made = editing.create_material_expression(material, kind)
            for name, value in values.items():
                made.set_editor_property(name, value)
            return made
        world = node(unreal.MaterialExpressionWorldPosition)
        normal = node(unreal.MaterialExpressionTransform,
                      transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                      transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        editing.connect_material_expressions(node(unreal.MaterialExpressionPixelNormalWS), '', normal, '')
        glow = node(unreal.MaterialExpressionScalarParameter, parameter_name='LampGlow', default_value=0,
                    use_custom_primitive_data=True, primitive_data_index=0)
        base = editing.get_material_property_input_node(material, prop.MP_BASE_COLOR)
        base_output = editing.get_material_property_input_node_output_name(material, prop.MP_BASE_COLOR)
        sources = {'Position': (mesh_position(material, world), ''), 'Normal': (normal, ''),
                   'Base': (base, base_output), 'LampGlow': (glow, '')}
        pins = []
        for name in sources:
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', name)
            pins.append(pin)
        emission = node(unreal.MaterialExpressionCustom, description=MARK, code=code, inputs=pins,
                        output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        for name, (source, output) in sources.items():
            if not editing.connect_material_expressions(source, output, emission, name):
                raise RuntimeError('Cannot connect ' + name + ' in ' + material.get_name())
        if not editing.connect_material_property(emission, '', prop.MP_EMISSIVE_COLOR):
            raise RuntimeError('Cannot connect the glow in ' + material.get_name())
    errors = editing.recompile_material(material)
    if errors:
        raise RuntimeError(material.get_name() + ': ' + str(list(errors)))
    return material


def main():
    require_no_play_session('Relighting the lamp housings')
    for path, lamp in FINISHES.items():
        if not unreal.EditorAssetLibrary.save_loaded_asset(light(unreal.load_asset(path), lamp)):
            raise RuntimeError('Save failed: ' + path)
        print('LAMP_HOUSING_GLOW', lamp, path)
    for source, path in PROFILES.items():
        light_profile(source, path)


if __name__ == '__main__':
    export() if sys.argv[1:] == ['export'] else main()
