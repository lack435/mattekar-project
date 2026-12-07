"""Measure authored Tomb wall cuts for the runtime joint fitter (centimetres)."""
import json
import struct
import zlib
from pathlib import Path

def read_mesh(path):
    import numpy as np
    raw = zlib.decompress(path.read_bytes())
    magic, version, levels, count, faces = struct.unpack_from('<4sIIII', raw)
    if (magic, version, levels) != (b'MDCM', 1, 1):
        raise ValueError('Unsupported wall mesh ' + str(path))
    columns = []
    at = 20
    for dtype, width in [('<f4', 3), ('i1', 3), ('u1', 4), ('<f4', 2)]:
        col = np.frombuffer(raw, dtype, count * width, at).reshape(-1, width)
        columns.append(col)
        at += col.nbytes
    return np.column_stack(columns), np.frombuffer(raw, '<u4', faces * 3, at).reshape(-1, 3)


def cut_sections(vertices, faces):
    import numpy as np
    # A tessellated UV seam can duplicate indices. Identify genuinely open edges
    # in position space, keeping separate stones where they merely touch.
    _, weld = np.unique(np.round(vertices[:, :3], 2), axis=0, return_inverse=True)
    edges = np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]])
    third = np.concatenate([faces[:, 2], faces[:, 0], faces[:, 1]])
    _, first, counts = np.unique(np.sort(weld[edges], axis=1), axis=0,
                                 return_index=True, return_counts=True)
    rim = edges[first[counts == 1]]
    inside = vertices[third[first[counts == 1]]]
    for axis in (0, 1):
        across = 1 - axis
        a, b = vertices[rim[:, 0]], vertices[rim[:, 1]]
        valid = (abs(a[:, axis]-b[:, axis]) < .025) & (abs(a[:, 2]-b[:, 2]) > .02)
        valid &= abs(inside[:, axis]-a[:, axis]) > .015
        # The cut must have a physical front. Horizontal soffits, caps and the
        # hardware on the rail do not define an outward wall silhouette.
        front = (a[:, 3+across]+b[:, 3+across])*.5
        valid &= (abs(front) > 20) & (a[:, 8] < 160)
        kind = np.select([a[:, 8]<26, a[:, 8]<65, a[:, 8]<110], [0, 1, 2], 3)
        keys = np.stack([np.round(a[:, axis]*10), np.sign(inside[:, axis]-a[:, axis]),
                         np.sign(front), kind], axis=1)
        for key in np.unique(keys[valid], axis=0):
            selection = np.flatnonzero(valid & np.all(keys == key, axis=1))
            if len(selection) < 3:
                continue
            order = selection[np.argsort(a[selection, across])]
            for ids in np.split(order, np.where(np.diff(a[order, across]) > 80)[0]+1):
                if len(ids) < 3:
                    continue
                ends = vertices[rim[ids]]
                lo, hi = ends[:, :, 2].min(), ends[:, :, 2].max()
                if hi-lo < 6:
                    continue
                plane = float(np.median(a[ids,axis]))
                crowd = ((abs(a[:,axis]-plane)<.035) & (abs(b[:,axis]-plane)<.035)
                         & (abs(a[:,2]-b[:,2])>.02) & (kind==key[3])
                         & (a[:,across]>=ends[:,:,across].min()-80)
                         & (a[:,across]<=ends[:,:,across].max()+80))
                section = vertices[rim[crowd]]
                samples = []
                for z in np.unique(np.r_[lo+.05, np.arange(np.ceil(lo/3)*3, hi, 3), hi-.05]):
                    if not lo < z < hi:
                        continue
                    hits = np.flatnonzero((ends[:, 0, 2]-z)*(ends[:, 1, 2]-z)<=0)
                    e = ends[hits]
                    if not len(e):
                        continue
                    mix = ((z-e[:, 0, 2])/(e[:, 1, 2]-e[:, 0, 2]))[:, None]
                    pts = e[:, 0]+mix*(e[:, 1]-e[:, 0])
                    face = np.argmax(pts[:, across]*key[2])
                    p = pts[face]
                    third_point = inside[ids[hits[face]]]
                    dz = e[face,1,2]-e[face,0,2]
                    edge_uv = p[10:12]+(third_point[2]-z)*(e[face,1,10:12]-e[face,0,10:12])/dz
                    gradient = (third_point[10:12]-edge_uv)/(third_point[axis]-p[axis])
                    gradient = np.clip(gradient,-.12,.12)
                    rear = section[(section[:,0,2]-z)*(section[:,1,2]-z)<=0]
                    rear = rear[abs(rear[:,0,7]-p[7])<2]
                    back = p[across]
                    if len(rear):
                        t = (z-rear[:,0,2])/(rear[:,1,2]-rear[:,0,2])
                        depths = rear[:,0,across]+t*(rear[:,1,across]-rear[:,0,across])
                        back = depths[np.argmin(key[2]*depths)]
                    samples.append([z, p[across], p[10], p[11], back, *gradient, *p[6:10], *p[3:6]])
                if len(samples) >= 3:
                    yield axis, float(np.median(a[ids, axis])), int(key[1]), int(key[2]), int(key[3]), samples


def wall_sources(source):
    room = json.loads((source/'room.json').read_bytes())
    for name, finish in room['materials'].items():
        if finish in ('Stone', 'RiverStone', 'DampStone', 'RiverDampStone'):
            yield source/'Meshes'/(name+'.mesh.bin')
    passage = json.loads((source/'Passage/passage.json').read_bytes())
    for name, finish in passage['materials'].items():
        if 'Stone' in finish or 'Waterworn' in finish or 'Cornice' in finish:
            yield source/'Passage/Meshes'/(name+'.mesh.bin')
    fits = json.loads((source/'Fitted/fits.json').read_bytes())
    for name, row in fits['meshes'].items():
        if any(k in row['material'] for k in ('RiverStone','RiverDampStone','WaterwornStone','M_Stone','DampStone')):
            yield source/'Fitted/Meshes'/(name+'.mesh.bin')


def pack(path):
    import numpy as np
    # A fixed-size row carries the cut's height, lateral position, original UV
    # chart and linear vertex selectors. The UE reader uses unaligned copies.
    out = bytearray()
    for axis, plane, inward, front, kind, rows in cut_sections(*read_mesh(path)):
        out.extend(struct.pack('<BbbBfI', axis, inward, front, kind, plane, len(rows)))
        for z, depth, u, v, back, du, dv, *attributes in rows:
            out.extend(struct.pack('<7f4B4b', z, depth, u, v, back, du, dv,
                                   *np.rint(attributes[:4]).clip(0,255).astype(int),
                                   *np.rint(attributes[4:]).clip(-127,127).astype(int), 0))
    return bytes(out)


def build(cache_folder=None, kit_names=('DA_TombRoom', 'Passage/DA_RiverstonePassage')):
    import unreal
    from tomb_room_materials import ROOT, SOURCE
    from material_graph_edit import require_no_play_session
    require_no_play_session('Measure Tomb wall cuts')
    if cache_folder is None:
        # UE's embedded Python has no NumPy. Run the authoring bake on the
        # developer host; a shipped client reads only the saved room kits.
        import subprocess
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run(['py', '-3', '-B', __file__, str(SOURCE), directory],check=True)
            build(directory, kit_names)
        return
    kits = [unreal.load_asset(ROOT+name) for name in kit_names]
    paths = {'SM_'+p.name[:-9]:p for p in wall_sources(SOURCE)}
    cache = {}
    for kit in kits:
        names = set()
        for group in ('cells','local_variants','passages'):
            for entry in kit.get_editor_property(group).values():
                for piece in entry.get_editor_property('pieces'):
                    for attr in ('mesh','corner_continuation'):
                        mesh = piece.get_editor_property(attr)
                        if mesh and mesh.get_name() in paths:
                            names.add(mesh.get_name())
        table = {}
        for name in sorted(names):
            if name not in cache:
                cache[name] = (Path(cache_folder)/(name+'.bin')).read_bytes()
            if cache[name]:
                record = unreal.AcTombWallBorders()
                record.set_editor_property('samples', cache[name])
                table[name] = record
        kit.set_editor_property('wall_borders', table)
        if not unreal.EditorAssetLibrary.save_loaded_asset(kit):
            raise RuntimeError('Failed to save ' + kit.get_path_name())
        unreal.log('Tomb wall profiles: %d meshes in %s' % (len(table), kit.get_name()))


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    for mesh in wall_sources(args.source):
        (args.output/('SM_'+mesh.name[:-9]+'.bin')).write_bytes(pack(mesh))
