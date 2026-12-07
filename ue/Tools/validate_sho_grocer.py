"""Validate saved grocer LODs, opaque shader budgets and public dependencies."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sho_grocer import payload,SOURCE,ROOT
from validate_sho_inn import validate_building


def validate():
    report=validate_building(payload,SOURCE,ROOT,'Grocer','ShoGrocer')
    for owner in report['meshes']:
        mesh=unreal.load_asset(ROOT+'SM_'+owner)
        wanted=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
        if mesh.get_editor_property('lod_for_collision')!=wanted:
            raise RuntimeError('Grocer collision LOD differs from the shared policy: '+owner)
    print('SHO_GROCER_VALIDATED',report['source_revision'],len(report['meshes']),'meshes',report['packages'],'public packages')
    return report


if __name__=='__main__':validate()
