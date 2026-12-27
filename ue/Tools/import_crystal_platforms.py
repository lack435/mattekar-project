"""Rebuild the Gauntlet Arena and Crystal Ring from their public SourceArt payloads."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cottage_props import promote, require, save, set_reduced_lods
from material_graph_edit import batch, quiet, require_no_play_session
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/CrystalPlatforms'
ROOT = '/Game/Mattekar/Rendition/WorldArt/CrystalPlatforms'
EDIT = u.MaterialEditingLibrary
GEMS = {'Ruby': (.62,.014,.029), 'Cobalt': (.028,.092,.78), 'Emerald': (.015,.41,.085)}
LAYERS = ('Shell', 'Core', 'Polish')


def import_texture(file):
    name = 'T_' + file.stem.replace('-', '_')
    task = u.AssetImportTask()
    task.filename = str(file)
    task.destination_path = ROOT
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = require(ROOT + '/' + name)
    # These are color samples, including the relief maps decoded in the shaders.
    texture.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('srgb', True)
    texture.set_editor_property('flip_green_channel', False)
    texture.set_editor_property('power_of_two_mode', u.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('mip_gen_settings', u.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    return save(texture)


class Graph:
    def __init__(self, textures):
        self.material = u.new_object(u.Material)
        self.textures = textures
        quiet(self.material, 'used_with_instanced_static_meshes', True)

    def node(self, kind):
        return EDIT.create_material_expression(self.material, kind)

    def sample(self, name, uv=None):
        node = self.node(u.MaterialExpressionTextureSample)
        node.texture = self.textures[name]
        node.sampler_type = u.MaterialSamplerType.SAMPLERTYPE_COLOR
        if uv:
            self.wire(uv, node, 'UVs')
        return node

    def wire(self, source, target, pin):
        expr, output = source if isinstance(source, tuple) else (source, '')
        if not EDIT.connect_material_expressions(expr, output, target, pin):
            raise RuntimeError('Cannot connect ' + pin)

    def prop(self, source, prop):
        expr, output = source if isinstance(source, tuple) else (source, '')
        if not EDIT.connect_material_property(expr, output, getattr(u.MaterialProperty, 'MP_' + prop)):
            raise RuntimeError('Cannot connect material property ' + prop)

    def custom(self, code, inputs, width=3, extra=()):
        expr = self.node(u.MaterialExpressionCustom)
        pins = []
        for name in inputs:
            pin = u.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        quiet(expr, 'inputs', pins)
        ports = []
        for name, size in extra:
            port = u.CustomOutput()
            quiet(port, 'output_name', name)
            quiet(port, 'output_type', getattr(u.CustomMaterialOutputType, 'CMOT_FLOAT' + str(size)))
            ports.append(port)
        expr.set_editor_property('additional_outputs', ports)
        quiet(expr, 'code', code)
        quiet(expr, 'output_type', getattr(u.CustomMaterialOutputType, 'CMOT_FLOAT' + str(width)))
        for name, source in inputs.items():
            self.wire(source, expr, name)
        return expr

    def relief(self, texture, strength, inputs=None):
        nodes = dict(inputs or {}, T=(texture, 'RGB'))
        code = ('float3 n=2.*(1.055*pow(max(T,.0001),1./2.4)-.055)-1.;'
                'return normalize(float3(n.xy*(' + strength + '), n.z));')
        self.prop(self.custom(code, nodes), 'NORMAL')

    def instance_vector(self, kind):
        transform = self.node(u.MaterialExpressionTransform)
        quiet(transform, 'transform_source_type', u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        quiet(transform, 'transform_type', u.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        self.wire(self.node(kind), transform, '')
        return transform


def stone(g, part):
    color = g.node(u.MaterialExpressionVertexColor)
    if part == 'Flagstone':
        stone_map = g.sample('limestone')
        g.prop(g.custom('return Color*(.065+1.25*Stone);', {'Color':color,'Stone':(stone_map,'RGB')}), 'BASE_COLOR')
        g.relief(g.sample('limestone-normal'), '.78')
        g.prop(g.custom('return .76+.15*(1.-saturate(T));', {'T':(stone_map,'R')}, 1), 'ROUGHNESS')
        spec = g.node(u.MaterialExpressionConstant)
        quiet(spec, 'r', .20)
        g.prop(spec, 'SPECULAR')
        return
    pos = g.node(u.MaterialExpressionLocalPosition)
    quiet(pos, 'local_origin', u.LocalPositionOrigin.INSTANCE)
    arc = g.custom('return float2(atan2(P.y,P.x)/6.2831853,clamp((302.-length(P.xy)+P.z+3.55)/98.,.001,.999));',
                   {'P':pos}, 2)
    plate = part == 'Plate'
    uv = g.node(u.MaterialExpressionTextureCoordinate)
    repeat = g.custom('return (UV-.5)*(600./137.);', {'UV':uv}, 2) if plate else None
    grain = g.sample('basalt', repeat)
    inputs = {'Tint':color,'Side':(color,'A'),'Fault':(g.sample('faults', arc),'RGB'),'P':pos,'Stone':(grain,'RGB')}
    if plate:
        rotated = g.custom('return mul(float2x2(.72,-.69,.69,.72),UV-.5)*3.21+float2(.39,.13);', {'UV':uv}, 2)
        inputs.update(Macro=(g.sample('basalt',rotated),'RGB'), Mark=(g.sample('chisel'),'RGB'))
    g.prop(g.custom((SOURCE/(part+'.hlsl')).read_text(encoding='ascii'),inputs), 'BASE_COLOR')
    g.relief(g.sample('basalt-normal',repeat), 'lerp(.68,.31,Side)', {'Side':(color,'A')})
    g.prop(g.custom('return clamp(.85-.63*Stone.g-.16*Tint.g,.40,.93);', inputs, 1), 'ROUGHNESS')
    g.prop(g.custom('return .24-.17*sqrt(Mark.g);' if plate else 'return .20+.12*Tint.b;', inputs, 1), 'SPECULAR')


def quartz(g, family, mode):
    if mode == 0:
        quiet(g.material, 'blend_mode', u.BlendMode.BLEND_MASKED)
    if mode == 2:
        quiet(g.material, 'blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        quiet(g.material, 'translucency_lighting_mode', u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    coords = g.node(u.MaterialExpressionVertexColor)
    layer = g.node(u.MaterialExpressionConstant)
    quiet(layer, 'r', mode)
    tint = g.node(u.MaterialExpressionVectorParameter)
    quiet(tint, 'parameter_name', 'Gem')
    quiet(tint, 'default_value', u.LinearColor(0,0,0,1))
    inputs = {'Pos':coords,'Angle':(coords,'A'),'Mode':layer,'Gem':tint,
              'Norm':g.instance_vector(u.MaterialExpressionVertexNormalWS),
              'ViewDir':g.instance_vector(u.MaterialExpressionCameraVectorWS),
              'Tex':(g.sample('ivory-quartz'),'RGB'),'Etch':(g.sample('jewel-light'),'R')}
    shader = g.custom((SOURCE/(family+'.hlsl')).read_text(encoding='ascii'), inputs,
                      extra=(('Glow',3),('Rough',1),('Opacity',1)))
    g.prop(shader, 'BASE_COLOR')
    g.prop((shader,'Glow'), 'EMISSIVE_COLOR')
    g.prop((shader,'Rough'), 'ROUGHNESS')
    if mode != 1:
        cut = g.custom((SOURCE/(family+'Cut.hlsl')).read_text(encoding='ascii'), {'Pos':coords,'Gem':tint}, 1)
        if mode == 0:
            g.prop(g.custom('return 1.-Cut;', {'Cut':cut}, 1), 'OPACITY_MASK')
            g.relief(g.sample('quartz-relief'), '.31')
        else:
            g.prop(g.custom('return Cut*Opacity;', {'Cut':cut,'Opacity':(shader,'Opacity')}, 1), 'OPACITY')


def materials(textures):
    result = {}
    for part in ('Plate','Rim','Flagstone'):
        g = Graph(textures)
        with batch(g.material) as build:
            stone(g, part)
            weather.compose_exterior(g.material, {'response':weather.STONE})
        if build.errors:
            raise RuntimeError(str(build.errors))
        path = ROOT + '/M_' + part
        result[part] = promote(g.material, path)
    for family in ('Opal','Gem'):
        for mode, layer in enumerate(LAYERS):
            g = Graph(textures)
            with batch(g.material) as build:
                quartz(g, family, mode)
            if build.errors:
                raise RuntimeError(str(build.errors))
            parent = promote(exempt(g.material,'emissive'), ROOT+'/M_'+family+layer)
            if family == 'Opal':
                result[family+layer] = parent
                continue
            for gem, rgb in GEMS.items():
                name = 'MI_' + gem + layer
                instance = u.EditorAssetLibrary.load_asset(ROOT+'/'+name)
                if not instance:
                    instance = u.AssetToolsHelpers.get_asset_tools().create_asset(
                        name, ROOT, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
                instance.set_editor_property('parent', parent)
                EDIT.set_material_instance_vector_parameter_value(instance,'Gem',u.LinearColor(*rgb,1))
                EDIT.update_material_instance(instance)
                result[gem+layer] = save(instance)
    return result


def build():
    require_no_play_session('Importing crystal platforms')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != digest:
            raise ValueError('Crystal platform payload mismatch: ' + name)
    textures = {file.stem:import_texture(file) for file in sorted(SOURCE.glob('*.png'))}
    for part, material in materials(textures).items():
        path = ROOT+'/SM_'+part
        if u.EditorAssetLibrary.does_asset_exist(path):
            require(path)
        with (SOURCE/(part+'.mesh.json')).open(encoding='ascii') as file:
            vertices, indices = json.load(file)
        mesh = u.AcHoltburgPreviewLibrary.create_prop_mesh(
            [u.Vector(*v[:3]) for v in vertices], indices, [u.LinearColor(*v[8:]) for v in vertices],
            [u.Vector2D(*v[6:8]) for v in vertices], [u.Vector(*v[3:6]) for v in vertices], material, path)
        if not mesh:
            raise RuntimeError('Could not build ' + part)
        set_reduced_lods(mesh, ((1.,1.),(.60,.19),(.28,.085),(.12,.035)), preserve_surfaces=True)
        save(mesh)
    print('Saved both crystal platforms')


if __name__ == '__main__':
    build()
