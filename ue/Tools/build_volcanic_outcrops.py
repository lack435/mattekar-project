"""Bake approved terrain-fitted derivatives; run with PythonScript and --source <ACBS>."""
import argparse
import math
import sys
from pathlib import Path
import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.biome import volcanic_outcrops as outcrops
from tools.biome.production_v1 import read_source
from tools.biome.volcanic_wall_v1 import rotate

ASSET_ROOT = '/Game/Mattekar/Rendition/Biome/P2'


def build(source_path):
    source = read_source(Path(source_path), expected_stream=None, required_centers=())
    for row in outcrops.LEDGES:
        original = unreal.load_asset(ASSET_ROOT+'/SM_VolcanicWall'+row['source'].title())
        if original is None:
            raise RuntimeError('Missing promoted wall mesh: '+row['source'])
        tilt = unreal.Rotator(pitch=row['pitch'], yaw=0, roll=row['roll']).quaternion()
        yaw = unreal.Rotator(pitch=0, yaw=row['yaw'], roll=0).quaternion()
        transform = unreal.Transform(unreal.Vector(*row['position']),
            (tilt*yaw).rotator(), unreal.Vector(row['scale'],row['scale'],row['scale']))
        dynamic = unreal.DynamicMesh()
        unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(original,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD())
        dynamic.apply_uniform_tessellation(2)
        _, positions, _ = dynamic.get_all_vertex_positions(False)
        points = unreal.GeometryScript_List.convert_vector_list_to_array(positions)
        bounds = (min(p.x for p in points),max(p.x for p in points),
                  min(p.y for p in points),max(p.y for p in points),
                  min(p.z for p in points),max(p.z for p in points))
        maximum = -float('inf')
        for index,p in enumerate(points):
            shaped,gap = outcrops.shape_vertex((p.x,p.y,p.z),bounds,row['ledge'])
            target = unreal.MathLibrary.transform_location(transform,unreal.Vector(*shaped))
            height,normal_z = outcrops.terrain_sample(source.blocks,target.x,target.y)
            target.z = height+gap/normal_z
            maximum = max(maximum,gap)
            dynamic.set_vertex_position(index,
                unreal.MathLibrary.inverse_transform_location(transform,target),True)
        dynamic.recompute_normals(unreal.GeometryScriptCalculateNormalsOptions())
        name = outcrops.mesh_name(row)
        path = ASSET_ROOT+'/'+name
        mesh = unreal.load_asset(path)
        if mesh:
            unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(dynamic,mesh,
                unreal.GeometryScriptCopyMeshToAssetOptions(),unreal.GeometryScriptMeshWriteLOD())
        else:
            mesh,outcome = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
                dynamic,path,unreal.GeometryScriptCreateNewStaticMeshAssetOptions())
        if mesh is None or not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Could not save '+path)
        unreal.log('OUTCROP_BAKE %s vertices=%d maximum_cm=%.2f'%(name,len(points),maximum))
    verify(source_path)


def verify(source_path):
    """Check saved geometry using the runtime rotation math, independent of UE Python Rotator."""
    source = read_source(Path(source_path), expected_stream=None, required_centers=())
    for row in outcrops.LEDGES:
        mesh = unreal.load_asset(ASSET_ROOT+'/'+outcrops.mesh_name(row))
        dynamic = unreal.DynamicMesh()
        unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(mesh,dynamic,
            unreal.GeometryScriptCopyMeshFromAssetOptions(),unreal.GeometryScriptMeshReadLOD())
        _, positions, _ = dynamic.get_all_vertex_positions(False)
        points = unreal.GeometryScript_List.convert_vector_list_to_array(positions)
        gaps = []
        for p in points:
            dx,dy,dz = rotate((p.x*row['scale'],p.y*row['scale'],p.z*row['scale']),
                math.radians(row['pitch']),math.radians(row['roll']),math.radians(row['yaw']))
            x,y,z = row['position']
            height,normal_z = outcrops.terrain_sample(source.blocks,x+dx,y+dy)
            gaps.append((z+dz-height)*normal_z)
        peak = 28. if row['ledge'] == 0 else 22.
        if not gaps or min(gaps)<-8.1 or max(gaps)>peak+.1 or max(gaps)<peak*.9:
            raise RuntimeError('Saved outcrop terrain fit failed: '+outcrops.mesh_name(row))
    unreal.log('OUTCROP_VERIFY PASS: all 24 saved meshes fit under runtime rotation math')


if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--source',required=True)
    build(parser.parse_args().source)
