"""Import the approved global prop batch from exact public promotion payloads.

Run in the editor with PIE stopped. No private art-lab checkout is required.
"""
import hashlib
import importlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import preview_oak_furniture
import preview_bottle_grapes
import preview_stone_fireplace
import preview_tavern_tableware
import preview_firewood
import preview_cooperage
import preview_iron_chandelier
import preview_cooking_forge
import preview_general_store_props
import preview_inn_bed
import preview_inn_tableware
import preview_cellar_storage
import preview_cooperage_finish
import preview_wall_lantern
import authored_prop_materials
import import_forged_chest
import collision_lod
import measured_lod_switches
import section_preserving_lods

# Auditions can keep an earlier module revision cached for the whole editor session.
# Always save the current recipe, even when importing directly after art iteration.
oak_material = importlib.reload(preview_oak_furniture).material
small_material = importlib.reload(preview_bottle_grapes).material
hearth_material = importlib.reload(preview_stone_fireplace).material
for module in (preview_tavern_tableware, preview_firewood, preview_cooperage, preview_iron_chandelier,
               preview_cooking_forge, preview_general_store_props, preview_inn_bed,
               preview_inn_tableware, preview_cellar_storage, preview_cooperage_finish, preview_wall_lantern):
    importlib.reload(module)
importlib.reload(authored_prop_materials)
importlib.reload(import_forged_chest)


def lod_levels(entry):
    if entry['family'] == 'slate':
        return ((1., 1.), (.43, .12), (.14, .05), (.038, .018))
    if entry['role'] == 'camp-pot':
        return ((1., 1.), (.4, .13), (.14, .05), (.05, .018))
    if entry['role'] in ('fire-ring', 'cooking-stove', 'haystack'):
        # Small outdoor props swapped within 1-3 m at 0.35 (#9871); push switches out to small-prop distances.
        return ((1., 1.), (.4, .14), (.12, .05), (.035, .02))
    if entry['family'] in ('cooperage', 'bed'):
        # The wood and close-fitting hoops are separate meshes. Aggressive,
        # independent reduction pushes stave faces through the iron bands.
        return ((1., 1.), (.85, .35), (.75, .12), (.65, .04))
    if entry['family'] in ('forge', 'store', 'inn_tableware', 'cellar', 'lantern'):
        # Separate masonry solids break open under the generic 3.5% target.
        return ((1., 1.), (.5, .35), (.25, .12), (.12, .04))
    return ((1., 1.), (.4, .35), (.12, .12), (.035, .04)) if entry.get('lods') == 4 else ((1., 1.), (.5, .2), (.2, .07))


def material_key(family, part):
    return 'slate' if family == 'slate' else family+'_'+part.split('__')[0]


def prop_material(family, part, directory, textures):
    path = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_'+family+'_'+part.split('__')[0]
    if family in ('oak', 'small', 'hearth'):
        # These recipes rebuild the saved material in its own package.
        mat = (oak_material(path) if family == 'oak' else small_material(part, path) if family == 'small'
               else hearth_material(part, path))
        authored_prop_materials.weather_intent(mat, family, part)
    else:
        mat = authored_prop_materials.material(family, part, directory, textures)
    if not mat or not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Could not save material: '+family+'_'+part)
    return mat


def build_materials(families):
    """Rebuild the named families' materials from the saved maps, leaving meshes untouched (#2770).
    The editor's save hook authors each master's tier set when it is saved (issue #4591)."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding saved prop materials')
    directory = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/Props'
    manifest = json.loads((directory/'provenance.json').read_text(encoding='ascii'))
    built = {}
    for entry in manifest['assets']:
        family = entry['family']
        if family not in families:
            continue
        if family == 'strongbox':
            if 'ForgedIron' not in built:
                built.update(import_forged_chest.finishes())
            continue
        data = json.loads((directory/entry['file']).read_text(encoding='ascii'))
        for part in data.get('parts', {'oak': data}):
            key = material_key(family, part)
            if key not in built:
                built[key] = prop_material(family, part, directory, authored_prop_materials.saved_textures(family))
    print('AUTHORED_PROP_MATERIALS_REBUILT', sorted(built))
    return built


def build(roles=None):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved prop assets')
    directory = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/Props'
    manifest = json.loads((directory/'provenance.json').read_text(encoding='ascii'))
    root = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    materials = {}
    strongbox = {}
    textures = {}
    for name, expected in manifest.get('files', {}).items():
        if hashlib.sha256((directory/name).read_bytes()).hexdigest() != expected:
            raise RuntimeError('Promotion hash mismatch: ' + name)
    count = 0
    for entry in manifest['assets']:
        if roles and entry['role'] not in roles:
            continue
        raw = (directory/entry['file']).read_bytes()
        if hashlib.sha256(raw).hexdigest() != entry['sha256']:
            raise RuntimeError('Promotion hash mismatch: '+entry['file'])
        if entry['family'] == 'strongbox':
            if not strongbox:
                strongbox = import_forged_chest.finishes(directory)
                materials.update(strongbox)
            import_forged_chest.import_piece(directory/entry['file'], entry['role'], strongbox)
            count += 1
            continue
        data = json.loads(raw)
        if data['schema'] not in ('mattekar.authored-static-mesh.v1', 'mattekar.authored-prop.v1') or data['spdx_license'] != 'MIT':
            raise RuntimeError('Unsupported authored payload: '+entry['file'])
        parts = data.get('parts', {'oak': data})
        for part, geometry in parts.items():
            family = entry['family']
            key = material_key(family, part)
            if key not in materials:
                materials[key] = prop_material(family, part, directory, textures)
            name = 'SM_'+entry['role'].replace('-', '_')+'_'+part.replace('-', '_')
            vertices = [unreal.Vector(*v) for v in geometry['vertices']]
            colors = [unreal.LinearColor(*v) for v in geometry['colors']]
            uvs = [unreal.Vector2D(*v) for v in geometry['uvs']]
            if 'normals' in geometry:
                # The fit's own smooth normals: computed from the seam-split payload they broke at every UV seam.
                mesh = unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
                    vertices, geometry['triangles'], colors, uvs, [unreal.Vector(*v) for v in geometry['normals']],
                    materials[key], root+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            else:
                mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                    vertices, geometry['triangles'], colors, uvs, materials[key], root+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:
                raise RuntimeError('Could not import '+name)
            levels = lod_levels(entry)
            section_preserving_lods.build(mesh, levels, preserve_surfaces=True)
            # A dense part answers the camera from a lighter LOD (#3510), as the save check expects.
            collision_lod.apply(mesh)
            measured_lod_switches.fit(mesh)
            if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
                raise RuntimeError('Could not save '+name)
            count += 1
    if not roles or 'hex-chandelier' in roles:
        authored_prop_materials.save_flame()
    print('AUTHORED_PROPS_IMPORTED', count, 'meshes;', len(materials), 'shared materials; distance LODs saved')


if __name__ == '__main__':
    build(set(sys.argv[1:]) or None)
