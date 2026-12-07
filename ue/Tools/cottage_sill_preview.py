"""Rebuild only authored cottage surrounds, omitting their superseded stone."""
import unreal
from holtburg_town_geometry import build
from holtburg_town_source import validate


def frames(material):
    result={}
    for owner,data in build(validate()):
        if owner['name'] not in ('repeated_north','repeated_south'):
            continue
        indices=data['triangles']
        keep=[index for start in range(0,len(indices),3)
              if not .25<data['colors'][indices[start]][3]<.75
              for index in indices[start:start+3]]
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*data['vertices'][i]) for i in keep],list(range(len(keep))),
            [unreal.LinearColor(*data['colors'][i]) for i in keep],
            [unreal.Vector2D(*data['uvs'][i]) for i in keep],material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cottage surround rebuild failed')
        result['SM_Surround_'+owner['name']]=mesh
    return result
