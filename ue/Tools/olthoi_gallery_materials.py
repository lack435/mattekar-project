"""Reproduce the accepted gallery finish from the public hashed payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from material_graph_edit import batch, quiet, require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery/'
DONOR = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/'


def duplicate(name, donor):
    assets = unreal.AssetToolsHelpers.get_asset_tools()
    package, unique = assets.create_unique_asset_name('/Game/Developers/OlthoiGalleryImport/'+name, '')
    material = assets.duplicate_asset(unique, package.rsplit('/', 1)[0], unreal.load_asset(DONOR+donor))
    if not material:
        raise RuntimeError('Cannot duplicate gallery finish '+donor)
    return exempt(material, 'interior')


def tissue():
    require_no_play_session('Build permanent gallery tissue')
    editing = unreal.MaterialEditingLibrary
    material = duplicate('M_tissue', 'M_floor')
    nodes = [node for node in editing.get_material_expressions(material)
             if isinstance(node, unreal.MaterialExpressionCustom) and 'float3 Flank=' in node.get_editor_property('code')]
    if len(nodes) != 1:
        raise RuntimeError('The donor tissue shader changed')
    node = nodes[0]
    code = node.get_editor_property('code')
    start = code.index('float Footprint=')
    end = code.index('// Each root leaves the rib', start)
    code = code[:start]+(SOURCE/'root_colour.hlsl').read_text(encoding='ascii')+code[end:]
    output = code.index('MkOutNormal=')
    code = code[:output]+(SOURCE/'root_sheen.hlsl').read_text(encoding='ascii')+'\nMkOutOpacity=TissueOpacity;\n'+code[output:]
    with batch(material) as compiled:
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        quiet(material, 'has_pixel_animation', True)
        inputs = list(node.get_editor_property('inputs'))
        for name in ('TissueTime', 'ContactFade'):
            value = unreal.CustomInput()
            value.set_editor_property('input_name', name)
            inputs.append(value)
        node.set_editor_property('inputs', inputs)
        clock = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        quiet(clock, 'parameter_name', 'TissueTime')
        quiet(clock, 'default_value', 0.)
        contact = editing.create_material_expression(material, unreal.MaterialExpressionDepthFade)
        quiet(contact, 'fade_distance_default', 8.)
        quiet(contact, 'opacity_default', 1.)
        outputs = list(node.get_editor_property('additional_outputs'))
        opacity = unreal.CustomOutput()
        opacity.set_editor_property('output_name', 'MkOutOpacity')
        opacity.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(opacity)
        node.set_editor_property('additional_outputs', outputs)
        quiet(node, 'code', code)
        if not (editing.connect_material_expressions(clock, '', node, 'TissueTime')
                and editing.connect_material_expressions(contact, '', node, 'ContactFade')
                and editing.connect_material_property(node, 'MkOutOpacity', unreal.MaterialProperty.MP_OPACITY)):
            raise RuntimeError('Cannot bind tissue clock, contact fade or opacity')
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return save_material(material, ROOT+'M_tissue')


def ceiling():
    require_no_play_session('Build permanent gallery ceiling projection')
    editing = unreal.MaterialEditingLibrary
    material = duplicate('M_ceiling', 'M_bed')
    nodes = [node for node in editing.get_material_expressions(material)
             if isinstance(node, unreal.MaterialExpressionCustom) and 'float2 q=P.xy/132.;' in node.get_editor_property('code')]
    if len(nodes) != 1:
        raise RuntimeError('The donor ceiling shader changed')
    node = nodes[0]
    code = node.get_editor_property('code')
    start = code.index('float2 q=P.xy/132.;')
    end = code.index('float gray=', start)
    code = code[:start]+(SOURCE/'bed_projection.hlsl').read_text(encoding='ascii')+code[end:]
    old = 'float3 delta=float3(detail*direction,0.);delta-=N*dot(delta,N);'
    if old not in code:
        raise RuntimeError('The donor ceiling normal shader changed')
    code = code.replace(old, 'float3 delta=projectionDelta;delta-=N*dot(delta,N);')
    with batch(material) as compiled:
        quiet(node, 'code', code)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return save_material(material, ROOT+'M_ceiling')
