"""Verify saved donor geometry, rooted motion channels and public dependencies."""
from pathlib import Path
import itertools
import math
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_moss_garden import ROOT, SOURCE, read_payload
from manifest_io import write_json_atomic


def verify():
    levels = read_payload()
    report = dict(meshes={}, materials={}, dependencies=[])
    for index, part in enumerate(levels[0]):
        name = part['name']
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        if not isinstance(mesh, unreal.StaticMesh) or mesh.get_num_lods()!=4 or not mesh.get_editor_property('allow_cpu_access'):
            raise RuntimeError('Missing CPU-readable four-LOD donor '+name)
        counts = [mesh.get_num_triangles(lod) for lod in range(4)]
        expected = [len(level[index]['triangles'])//3 for level in levels]
        if counts!=expected or not all(0<b<a for a, b in zip(counts, counts[1:])):
            raise RuntimeError('Ineffective or changed donor LODs '+name+': '+str(counts))
        if any(mesh.get_num_sections(lod)!=1 for lod in range(4)) or not mesh.get_material(0):
            raise RuntimeError('Missing donor finish '+name)
        for lod in range(4):
            source = levels[lod][index]
            description = mesh.get_static_mesh_description(lod)
            if not description: raise RuntimeError('Missing saved source channels '+name)
            # Quantized coordinates allow the importer's float conversion, not a UV flip.
            wanted = {}
            for position, uv in zip(source['vertices'], source['uvs']):
                wanted.setdefault(tuple(math.floor(v*100) for v in position), []).append((position, uv))
            for instance in range(description.get_vertex_instance_count()):
                instance = unreal.VertexInstanceID(instance)
                position = description.get_vertex_position(description.get_vertex_instance_vertex(instance))
                point = (position.x, position.y, position.z)
                key = tuple(math.floor(v*100) for v in point)
                actual = description.get_vertex_instance_uv(instance, 0)
                candidates = [item for delta in itertools.product((-1,0,1), repeat=3)
                              for item in wanted.get(tuple(a+b for a,b in zip(key, delta)), [])]
                if not any(max(abs(a-b) for a,b in zip(point, p))<.001 and
                           max(abs(a-b) for a,b in zip((actual.x, actual.y), uv))<.003 for p,uv in candidates):
                    raise RuntimeError('Saved geometry/motion coordinates changed '+name+' LOD '+str(lod)+' at '+str(point))
        report['meshes'][name] = counts
    for name in ('Ground', 'Rock', 'Moss', 'Foliage'):
        material = unreal.load_asset(ROOT+'M_'+name)
        if not isinstance(material, unreal.Material): raise RuntimeError('Missing finish '+name)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors: raise RuntimeError(str(errors))
        bodies = [n.get_editor_property('code') for n in unreal.MaterialEditingLibrary.get_material_expressions(material)
                  if isinstance(n, unreal.MaterialExpressionCustom)]
        if not any(code.startswith((SOURCE/'surface.hlsl').read_text(encoding='ascii')) for code in bodies):
            raise RuntimeError('Saved finish does not carry the promoted surface recipe '+name)
        if name=='Foliage' and (SOURCE/'wind.hlsl').read_text(encoding='ascii') not in bodies:
            raise RuntimeError('Saved foliage does not carry the promoted rooted wind recipe')
        report['materials'][name] = str(unreal.MaterialEditingLibrary.get_statistics(material))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    queue = [str(data.package_name) for data in registry.get_assets_by_path(ROOT.rstrip('/'), recursive=True)]
    visited = set()
    while queue:
        path = queue.pop()
        if path in visited: continue
        visited.add(path)
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Unsaved/non-product dependency '+path)
        queue.extend(str(p) for p in registry.get_dependencies(path, options) or []
                     if not str(p).startswith(('/Script/', '/Engine/')))
    report['dependencies'] = sorted(visited)
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'MossGardenVerification.json', report,
                      indent=2, encoding='ascii', trailing_newline=True)
    print('MOSS_GARDEN_VERIFIED', len(report['meshes']), len(report['materials']), len(visited))
    return report


if __name__=='__main__':
    verify()
