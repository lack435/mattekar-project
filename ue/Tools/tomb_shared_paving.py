"""Bind the continuous Oculus field to the Tomb's dry, damp and seep floor graphs."""
import unreal as u

from material_graph_edit import batch, quiet, require_no_play_session, surface_node, surface_tail
from tomb_room_materials import ROOT, SOURCE, world_vector

FOLDER = SOURCE / 'Fitted'
SURFACES = ('M_Paving', 'Passage/Finishes/M_DampStoryFlags', 'Passage/Finishes/M_SeepPool')


def field_textures():
    result = {}
    for name, pin in [('Field', 'FieldMap'), ('Mapping', 'FieldMapping'), ('Normal', 'FieldNormal')]:
        task = u.AssetImportTask()
        task.filename = str(FOLDER / ('SharedPaving' + name + '.png'))
        task.destination_path = ROOT + 'Fitted/Finishes'
        task.destination_name = 'T_SharedPaving' + name
        task.automated = True
        task.replace_existing = True
        task.factory = u.TextureFactory()
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture = u.load_asset(task.destination_path + '/' + task.destination_name)
        texture.set_editor_property('srgb', False)
        texture.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_BC7)
        if not u.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Could not save ' + task.destination_name)
        result[pin] = texture
    return result


def pixel_code(surface):
    # The saved seep and damp graphs extend the story-floor source at its wet mask.
    wet = 'float2 off=roomXY-Landing.xy;'
    source = (SOURCE / 'story-flagstone.hlsl').read_text(encoding='ascii').split(wet)[0]
    _, marker, suffix = surface.get_editor_property('code').partition(wet)
    if not marker:
        raise ValueError('Missing Tomb paving wet mask in ' + surface.get_path_name())
    insert = (FOLDER / 'paving-field.hlsl').read_text(encoding='ascii')
    restore = '''if (sharedField) {
    float2 n = float2(dot(Normal.xy, normalize(float2(FieldU.y, FieldV.y))),
                      dot(Normal.xy, normalize(float2(FieldU.z, FieldV.z))));
    Normal.xy = float2(Axes.x*n.x-Axes.y*n.y, Axes.y*n.x+Axes.x*n.y);
    roomXY = authoredXY;
}
'''
    replacements = [
        ('float wear = saturate(WearMask);', 'float wear = saturate(WearMask);\n' + insert),
        ('float3 P=float3(roomXY,Local.z);', 'float3 P=float3(roomXY,surfaceHeight);'),
        ('float2 ux=ddx(UV),uy=ddy(UV);', ''),
        ('float3 grain = ', 'float2 ux=ddx(UV),uy=ddy(UV);\n'
         'if (sharedField) { ux-=round(ux); uy-=round(uy); }\nfloat3 grain = '),
        ('Texture2DSample(Flag,FlagSampler,UV)', 'Texture2DSampleGrad(Flag,FlagSampler,UV,ux,uy)'),
        ('Texture2DSample(FlagNormal,FlagNormalSampler,UV)', 'Texture2DSampleGrad(FlagNormal,FlagNormalSampler,UV,ux,uy)'),
    ]
    for old, new in replacements:
        if source.count(old) != 1:
            raise ValueError('Unrecognized Tomb paving shader input: ' + old)
        source = source.replace(old, new)
    return source + restore + marker + suffix


def connect_inputs(node, bindings):
    edit = u.MaterialEditingLibrary
    args = list(node.get_editor_property('inputs'))
    names = {str(arg.get_editor_property('input_name')) for arg in args}
    for pin in bindings:
        if pin in names:
            continue
        item = u.CustomInput()
        item.set_editor_property('input_name', pin)
        args.append(item)
    node.set_editor_property('inputs', args)
    for pin, source in bindings.items():
        if not edit.connect_material_expressions(source, '', node, pin):
            raise RuntimeError('Could not connect ' + pin)


def extend_material(mat, maps):
    edit = u.MaterialEditingLibrary
    nodes = edit.get_material_expressions(mat)
    customs = [n for n in nodes if isinstance(n, u.MaterialExpressionCustom)]
    surface, = [n for n in customs if 'float faceTone = ' in n.get_editor_property('code')]
    vertex = next((n for n in customs if 'return Offset;' in n.get_editor_property('code')), None)
    offset_code = (FOLDER / 'paving-displacement.hlsl').read_text(encoding='ascii')
    params = {str(n.get_editor_property('parameter_name')): n for n in nodes
              if isinstance(n, (u.MaterialExpressionVectorParameter, u.MaterialExpressionScalarParameter))}
    with batch(mat) as built:
        quiet(surface, 'code', pixel_code(surface))
        for pin in ('PavingCell', 'FieldU', 'FieldV', 'FloorLevel'):
            if pin not in params:
                cls = u.MaterialExpressionScalarParameter if pin == 'FloorLevel' else u.MaterialExpressionVectorParameter
                params[pin] = edit.create_material_expression(mat, cls)
                quiet(params[pin], 'parameter_name', pin)
        if vertex:
            connect_inputs(vertex, {'PavingCell': params['PavingCell']})
            quiet(vertex, 'code', offset_code + '\n' + surface_tail([('Offset', 3)]))
        else:
            bindings = {pin: params[pin] for pin in ('FieldU', 'FieldV')}
            for pin, texture in maps.items():
                node = edit.create_material_expression(mat, u.MaterialExpressionTextureObject)
                quiet(node, 'texture', texture)
                quiet(node, 'sampler_type', u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
                bindings[pin] = node
            connect_inputs(surface, bindings)
            inputs = {pin: params[pin] for pin in ('FieldU', 'FieldV', 'PavingCell', 'FloorLevel')}
            inputs.update(FieldMap=bindings['FieldMap'], Local=next(n for n in nodes if isinstance(n, u.MaterialExpressionPreSkinnedPosition)))
            offset = surface_node(mat, offset_code, inputs, [('Offset', 3)])['Offset']
            if not edit.connect_material_property(world_vector(mat, offset), '', u.MaterialProperty.MP_WORLD_POSITION_OFFSET):
                raise RuntimeError('Could not connect floor displacement')
        quiet(mat, 'max_world_position_offset_displacement', 12.)
    if built.errors or not u.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError(str(built.errors) or 'Could not save ' + mat.get_path_name())


def build():
    require_no_play_session('Build continuous Tomb paving')
    maps = field_textures()
    for name in SURFACES:
        extend_material(u.load_asset(ROOT + name), maps)
