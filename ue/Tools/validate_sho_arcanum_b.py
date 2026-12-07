"""Validate saved Arcanum LODs, opaque shader cost, collision LOD and public dependencies."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_arcanum_b import payload,SOURCE,ROOT
from validate_sho_inn import validate_building


def validate():
    # The accepted opaque window panes reuse the existing self-lit glass recipe.
    # Walls, timber, floors and ceilings never take ambient emissive fill.
    report=validate_building(payload,SOURCE,ROOT,'Sho Arcanum','ShoArcanumB',
        emissive_materials=(ROOT+'M_glass',))
    for path in report['materials']:
        if not path.startswith(ROOT):continue
        for node in unreal.MaterialEditingLibrary.get_material_expressions(unreal.load_asset(path)):
            if isinstance(node,unreal.MaterialExpressionCustom) and 'InteriorCellAmbient' in node.get_editor_property('code'):
                raise RuntimeError('Arcanum architecture contains ambient emissive fill: '+path)
    for owner in report['meshes']:
        mesh=unreal.load_asset(ROOT+'SM_'+owner)
        wanted=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
        if mesh.get_editor_property('lod_for_collision')!=wanted:
            raise RuntimeError('Arcanum collision LOD differs from the shared policy: '+owner)
    print('SHO_ARCANUM_B_VALIDATED',report['source_revision'],len(report['meshes']),'meshes',report['packages'],'public packages')
    return report


if __name__=='__main__':validate()
