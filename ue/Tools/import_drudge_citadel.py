"""Save the reinforced room kit from the public payload; no private checkout or audition is needed.

Run outside PIE:  py exec(open(r'<repo>/ue/Tools/import_drudge_citadel.py').read())  or
import import_drudge_citadel; import_drudge_citadel.build()

A payload mesh is zlib over little-endian data already in Unreal's frame: 'MDCM', version,
level count, then per level vertex and triangle counts, positions (float32 x 3), normals
(int8 x 3, / 127), packed colours (uint8 x 4), UVs (float32 x 2) and indices (uint32 x 3).
The art-lab exporter (export_saved.py beside the recipes) writes it.
"""
import array
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import zlib

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import save
from material_graph_edit import require_no_play_session
import dungeon_lod
import drudge_citadel_materials as finishes

SOURCE = finishes.SOURCE
ROOT = finishes.ROOT


def payload():
    record = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema'] != 'mattekar.drudge-citadel.payload.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid reinforced room payload identity/license')
    for name, digest in record['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Reinforced room payload mismatch: ' + name)
    return record


def levels(name, folder=SOURCE/'Meshes'):
    """A payload mesh's detail levels, finest first, as flat arrays (from the kit's own folder, or
    an audition's: preview_drudge_citadel_saved.py)."""
    data = zlib.decompress((folder/(name + '.mesh.bin')).read_bytes())
    magic, version, count = struct.unpack_from('<4sII', data)
    if magic != b'MDCM' or version != 1:
        raise ValueError('Not a reinforced room mesh: ' + name)
    cursor = 12
    result = []
    for _ in range(count):
        vertices, triangles = struct.unpack_from('<II', data, cursor)
        cursor += 8
        level = {}
        for key, code, width, total in (('positions', 'f', 4, vertices * 3), ('normals', 'b', 1, vertices * 3),
                                        ('colors', 'B', 1, vertices * 4), ('uvs', 'f', 4, vertices * 2),
                                        ('indices', 'I', 4, triangles * 3)):
            values = array.array(code)
            if values.itemsize != width:
                raise RuntimeError('Unexpected array width for ' + key)
            values.frombytes(data[cursor:cursor + width * total])
            if sys.byteorder != 'little':
                values.byteswap()
            cursor += width * total
            level[key] = values
        result.append(level)
    if cursor != len(data):
        raise ValueError('Trailing data in reinforced room mesh: ' + name)
    return result


def create(level, material, path):
    positions, normals, colors, uvs = level['positions'], level['normals'], level['colors'], level['uvs']
    count = len(positions) // 3
    mesh = unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
        [unreal.Vector(positions[i], positions[i + 1], positions[i + 2]) for i in range(0, 3 * count, 3)],
        list(level['indices']),
        [unreal.LinearColor(colors[i] / 255, colors[i + 1] / 255, colors[i + 2] / 255, colors[i + 3] / 255)
         for i in range(0, 4 * count, 4)],
        [unreal.Vector2D(uvs[i], uvs[i + 1]) for i in range(0, 2 * count, 2)],
        [unreal.Vector(normals[i] / 127, normals[i + 1] / 127, normals[i + 2] / 127) for i in range(0, 3 * count, 3)],
        material, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.AUTHORED)
    if not mesh:
        raise RuntimeError('Failed to create ' + path)
    return mesh


def lining(name, material, *, root=ROOT, authored=None):
    """Save the kit or one of its derivatives with its authored levels."""
    path = root + 'SM_' + name
    # Fully load an existing package before replacing its object: a later load during save
    # must not restore the old mesh over this build.
    if unreal.EditorAssetLibrary.does_asset_exist(path) and not unreal.load_asset(path):
        raise RuntimeError('Cannot load ' + path)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if authored is None:
        authored = levels(name)
    mesh = create(authored[0], material, path)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
    if editor.set_lods(mesh, options) != 1:
        raise RuntimeError('Cannot initialize ' + name)
    for lod in range(1, len(authored)):
        scratch = create(authored[lod], material, root + 'SM_ImportLOD')
        if editor.set_lod_from_static_mesh(mesh, lod, scratch, 0, True) != lod:
            raise RuntimeError('Cannot import detail level %d of %s' % (lod, name))
        unreal.EditorAssetLibrary.delete_asset(root + 'SM_ImportLOD')
    for lod in range(len(authored)):
        settings = editor.get_lod_build_settings(mesh, lod)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.recompute_normals = False
        settings.recompute_tangents = False
        editor.set_lod_build_settings(mesh, lod, settings)
    # Shallow dressing over the native shell, which stays Lumen's surface (SourceProxy).
    mesh.set_editor_property('generate_mesh_distance_field', False)
    # A donor (the large halls' wall panel) is read at run time, tiled and clipped to each wall.
    mesh.set_editor_property('allow_cpu_access', name.startswith('hall_'))
    dungeon_lod.apply(mesh)
    save(mesh)
    return mesh


def shaft(material):
    """The sphere (radius 50) the oculus shaft's glowing air is drawn on."""
    rings, segments = 12, 24
    positions, normals, uvs, indices = array.array('f'), array.array('b'), array.array('f'), array.array('I')
    for ring in range(rings + 1):
        polar = math.pi * ring / rings
        for segment in range(segments + 1):
            turn = 2 * math.pi * segment / segments
            normal = (math.sin(polar) * math.cos(turn), math.sin(polar) * math.sin(turn), math.cos(polar))
            positions.extend(50 * c for c in normal)
            normals.extend(int(round(127 * c)) for c in normal)
            uvs.extend((segment / segments, ring / rings))
    for ring in range(rings):
        for segment in range(segments):
            a = ring * (segments + 1) + segment
            b = a + segments + 1
            # Faces look outward: the shaft's material draws on the far, inside faces only.
            if ring:
                indices.extend((a, a + 1, b))
            if ring < rings - 1:
                indices.extend((a + 1, b + 1, b))
    level = dict(positions=positions, normals=normals, uvs=uvs, indices=indices,
                 colors=array.array('B', [255]) * (4 * (len(positions) // 3)))
    path = ROOT + 'SM_shaft'
    if unreal.EditorAssetLibrary.does_asset_exist(path) and not unreal.load_asset(path):
        raise RuntimeError('Cannot load ' + path)
    mesh = create(level, material, path)
    mesh.set_editor_property('generate_mesh_distance_field', False)
    dungeon_lod.apply(mesh)
    save(mesh)
    return mesh


WORN_TIMBER_MESHES = ('door_frame', 'angled_tee_branch_timber', 'passage_main_timber', 'passage_branch_timber', 'passage_end_timber', 'passage_end_posts',
                      'passage_straight_timber', 'passage_tight_bend_timber', 'passage_bend_entry_timber',
                      'passage_bend_middle_timber', 'passage_bend_exit_timber', 'passage_bend_link_timber',
                      'passage_bend_return_timber', 'passage_bend_mouth_timber', 'room_roof_timber',
                     'window_passage_0_timber', 'window_passage_1_timber', 'window_passage_2_timber',
                     'window_gallery_soffit', 'window_passage_soffit', 'half_passage_timber',
                     'chamber_link_side_timber', 'chamber_link_north_timber', 'door_bay_timber')


def lining_material(name, finish, pit, slab, timber):
    if name == 'braced_timber_stairs':
        stairs = unreal.load_asset(ROOT + 'M_braced_timber_stairs')
        if not stairs:
            raise RuntimeError('Missing saved stair finish')
        return stairs
    if name in WORN_TIMBER_MESHES:
        return timber
    if name.startswith('armory_slab_'):
        return slab
    return pit if name.startswith('gallery_pit_shaft_') else finish


def build():
    require_no_play_session('Save the permanent reinforced room kit')
    record = payload()
    finish, air = finishes.build()
    pit = unreal.load_asset(ROOT + 'M_pit_shaft')
    slab = unreal.load_asset(ROOT + 'M_ceiling_slabs')
    timber = unreal.load_asset(ROOT + 'M_worn_timber')
    if not all((pit, slab, timber)):
        raise RuntimeError('Could not load the saved shaft, ceiling and timber finishes')
    for name, entry in record['meshes'].items():
        mesh = lining(name, lining_material(name, finish, pit, slab, timber))
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        if counts != entry['triangles']:
            raise RuntimeError('Reinforced room topology changed: %s %s' % (name, counts))
        print('DRUDGE_CITADEL_SAVED', name, counts)
    shaft(air)
    print('DRUDGE_CITADEL_IMPORT_COMPLETE', len(record['meshes']), 'saved linings')


if __name__ == '__main__':
    build()
