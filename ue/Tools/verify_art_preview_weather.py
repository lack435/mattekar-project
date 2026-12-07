"""Exercise real preview MIDs: authored exterior binding, shelter and no owner."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview
from authored_roof_weather import EXTERIOR_GATE


def verify():
    session=preview.current();pair=session.pairs[0]
    native=preview.native_weather(pair['source'])
    material=pair['clones'][0][0].static_mesh.get_material(0)
    names=[str(n) for n in unreal.MaterialEditingLibrary.get_scalar_parameter_names(material)]
    if not native or EXTERIOR_GATE not in names:raise RuntimeError('Use an authored exterior trial with native coverage')
    original=[native.get_scalar_parameter_value(n) for n in preview.COVERAGE_SCALARS+preview.SHELTER_SCALARS]
    raw=unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(material,EXTERIOR_GATE)
    bound=session.weather_material(material,native)
    if bound.get_scalar_parameter_value(EXTERIOR_GATE)!=1:raise RuntimeError('Exterior weather gate is closed')
    for name in preview.COVERAGE_SCALARS:
        if bound.get_scalar_parameter_value(name)!=native.get_scalar_parameter_value(name):raise RuntimeError('Coverage not inherited')
    sheltered=unreal.MaterialLibrary.create_dynamic_material_instance(session.active_world,native.get_editor_property('parent'))
    sheltered.copy_parameter_overrides(native);sheltered.set_scalar_parameter_value('SurfaceResponseStrength',0)
    dry=session.weather_material(material,sheltered)
    if any(dry.get_scalar_parameter_value(n)!=0 for n in preview.SHELTER_SCALARS):raise RuntimeError('Sheltered trial gets wet')
    if session.weather_material(material,None)!=material:raise RuntimeError('Unbound finish gained an exterior owner')
    if unreal.MaterialEditingLibrary.get_material_default_scalar_parameter_value(material,EXTERIOR_GATE)!=raw:
        raise RuntimeError('Shared authored finish was changed')
    if original!=[native.get_scalar_parameter_value(n) for n in preview.COVERAGE_SCALARS+preview.SHELTER_SCALARS]:
        raise RuntimeError('Native weather wrapper was changed')
    session.weather_wrappers.pop((material,sheltered),None)
    print('ART_PREVIEW_WEATHER_PASS exterior gate=1; native coverage inherited; shelter=0; raw material and source unchanged')


if __name__=='__main__':verify()
