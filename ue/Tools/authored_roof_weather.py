"""Compose the shared rain/runoff response over an authored roof's or exterior's dry shading."""
import unreal
import surface_weather_graph as weather

RUNTIME = '/Game/Mattekar/RuntimeContent'
BASE_RESPONSE = dict(SurfaceResponseStrength=.95, SurfaceWetDarkeningTarget=.76,
                     SurfaceWetRoughnessTarget=.52, SurfaceWetSpecularTarget=.5)
# Accepted at 18 percent of the live baseline-to-exaggerated comparison.
ACCEPTED_RESPONSE = dict(SurfaceResponseStrength=2.219, SurfaceWetDarkeningTarget=.6952,
                         SurfaceWetRoughnessTarget=.4408, SurfaceWetSpecularTarget=.59)

# Exterior finishes of authored building kits (#2770). Stone starts from the accepted fort
# stone; the others are restrained around it by how much each finish absorbs and shines wet.
STONE = dict(SurfaceResponseStrength=1.5, SurfaceVerticalResponse=.60,
             SurfaceExteriorWallResponse=.70, SurfacePorosity=.65,
             SurfaceWetDarkeningTarget=.64, SurfaceWetRoughnessTarget=.40,
             SurfaceWetSpecularTarget=.55)
PLASTER = dict(STONE, SurfacePorosity=.85, SurfaceWetDarkeningTarget=.58,
               SurfaceWetRoughnessTarget=.55, SurfaceWetSpecularTarget=.35)
OAK = dict(STONE, SurfacePorosity=.60, SurfaceWetDarkeningTarget=.62,
           SurfaceWetRoughnessTarget=.45, SurfaceWetSpecularTarget=.45)
IRON = dict(STONE, SurfacePorosity=.15, SurfaceWetDarkeningTarget=.85,
            SurfaceWetRoughnessTarget=.30, SurfaceWetSpecularTarget=.60)

# The scalar an exterior's owner sets to 1 on the weather wrapper it binds. The kits' interior
# parts share some finishes, and an unbound slot has no landblock coverage (it would read as open
# sky), so the response stays off until the runtime binds the native shell's coverage.
EXTERIOR_GATE = 'AuthoredExterior'


def compose_exterior(mat, weather):
    """Compose an authored exterior finish that stays dry until its owner binds it (EXTERIOR_GATE).
    weather holds compose() keywords, e.g. {'response': OAK}. A hand-built graph that leaves base
    colour, roughness, specular or a tangent-space normal unconnected gets the engine default there
    (MaterialAttributeDefinitionMap), so compose() has its four dry channels and the dry look is
    unchanged."""
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    defaults = [(prop.MP_BASE_COLOR, (0, 0, 0)), (prop.MP_ROUGHNESS, .5), (prop.MP_SPECULAR, .5)]
    if mat.get_editor_property('tangent_space_normal'):
        defaults.append((prop.MP_NORMAL, (0, 0, 1)))
    for channel, value in defaults:
        if mel.get_material_property_input_node(mat, channel):
            continue
        if isinstance(value, tuple):
            node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector)
            node.set_editor_property('constant', unreal.LinearColor(*value, 1))
        else:
            node = mel.create_material_expression(mat, unreal.MaterialExpressionConstant)
            node.set_editor_property('r', value)
        if not mel.connect_material_property(node, '', channel):
            raise RuntimeError('Cannot fill the dry channel '+str(channel))
    compose(mat, **{'walls': True, 'owner_gate': EXTERIOR_GATE, **weather})
    return mat


def snow_direction(mat, authored_world, face):
    """The authored world normal, turned into the visible face's hemisphere."""
    mel = unreal.MaterialEditingLibrary
    node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
    node.set_editor_property('description', 'Authored snow surface direction')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property('code', 'float3 N=normalize(Authored); return dot(N,Face)<0?-N:N;')
    inputs = []
    for name in ('Authored', 'Face'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    node.set_editor_property('inputs', inputs)
    for source, name in ((authored_world, 'Authored'), (face, 'Face')):
        if not mel.connect_material_expressions(source, '', node, name):
            raise RuntimeError('Cannot resolve authored snow surface direction')
    return node


def compose(mat, response=ACCEPTED_RESPONSE, *, walls=False, owner_gate=None, allow_snow=False,
            snow_hides_overlay=False, snow_override_weight=None, coverage_height_bias_m=0.0):
    """walls=False shades only the upward skin (roofs); walls=True keeps the vertical and
    exterior-wall response in `response`. owner_gate names a scalar (default 0) that must be set
    on the bound wrapper before any of the response shows. allow_snow lets settled snow show; its
    slope gate reads the authored (smooth, relief-mapped) normal, not the per-triangle rain one."""
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    channels = (prop.MP_BASE_COLOR, prop.MP_ROUGHNESS, prop.MP_SPECULAR, prop.MP_NORMAL)
    if not all(mel.get_material_property_input_node(mat, channel) for channel in channels):
        raise RuntimeError('Roof weather needs complete authored dry shading')
    if any(isinstance(n, unreal.MaterialExpressionScalarParameter) and
           str(n.get_editor_property('parameter_name')) == 'SurfaceResponseStrength'
           for n in mel.get_material_expressions(mat)):
        raise RuntimeError('Roof weather is already composed')
    # Each dry channel keeps the output pin it reads: one Custom can feed base colour from its
    # first output and roughness and normal from named ones (#3377).
    dry_color, dry_roughness, dry_specular, dry_normal = (
        weather.property_source(mat, channel) for channel in channels)
    world_normal = not mat.get_editor_property('tangent_space_normal')

    def transform(source, to_world):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionTransform)
        node.set_editor_property('transform_source_type',
            unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT if to_world
            else unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        node.set_editor_property('transform_type',
            unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD if to_world
            else unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
        if not mel.connect_material_expressions(source, '', node, ''):
            raise RuntimeError('Cannot transform authored roof normal')
        return node

    # These two-sided authored shells correct face orientation for shading.
    # Their imported vertex normals can point into the roof: using those
    # would wet the underside and suppress rain on the visible upper faces.
    geometry_normal = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
    geometry_normal.set_editor_property('description', 'Authored roof surface direction')
    geometry_normal.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    geometry_normal.set_editor_property('code',
        'float3 N=normalize(cross(ddy(P),ddx(P))); return dot(N,Camera)<0?-N:N;')
    inputs = []
    for name in ('P', 'Camera'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    geometry_normal.set_editor_property('inputs', inputs)
    for cls,name in ((unreal.MaterialExpressionWorldPosition,'P'),
                     (unreal.MaterialExpressionCameraVectorWS,'Camera')):
        node = mel.create_material_expression(mat,cls)
        if not mel.connect_material_expressions(node,'',geometry_normal,name):
            raise RuntimeError('Cannot resolve authored roof surface direction')

    # The face normal above is constant per triangle, so snow gated on it is faceted and its
    # snowline follows the mesh edges. Snow reads the authored world normal instead, turned into
    # the face normal's hemisphere so a shell whose vertex normals point inward still snows on
    # its visible skin.
    snow_normal = None
    if allow_snow:
        snow_normal = snow_direction(mat, dry_normal if world_normal else transform(dry_normal, True),
                                     geometry_normal)

    weather.compose_wet_only(mat, dry_color, '', RUNTIME+'/MF_AcSurfaceWeather',
        RUNTIME+'/MPC_AcWorld', RUNTIME+'/T_AcCoverageDefault', allow_snow=allow_snow,
        dry_roughness_source=dry_roughness, dry_specular_source=dry_specular,
        world_normal_source=geometry_normal, snow_normal_source=snow_normal,
        snow_hides_overlay=snow_hides_overlay, snow_override_weight=snow_override_weight,
        coverage_height_bias_m=coverage_height_bias_m)
    # Roof materials cover complete roof solids, including dry undersides.
    # Rain belongs to their upward-facing skin; walls keep their own response.
    for node in mel.get_material_expressions(mat):
        if isinstance(node, unreal.MaterialExpressionScalarParameter):
            name = str(node.get_editor_property('parameter_name'))
            if not walls and name in ('SurfaceVerticalResponse', 'SurfaceExteriorWallResponse'):
                node.set_editor_property('default_value', 0)
            elif name in response:
                node.set_editor_property('default_value', response[name])
    rain_normal = mel.get_material_property_input_node(mat, prop.MP_NORMAL)
    authored = transform(dry_normal, False) if world_normal else dry_normal
    combined = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
    combined.set_editor_property('description', 'Authored roof normal plus rain film')
    combined.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    gate = None
    if owner_gate:
        gate = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
        gate.set_editor_property('parameter_name', owner_gate)
        gate.set_editor_property('default_value', 0)
    combined.set_editor_property('code',
        'float3 R=lerp(float3(0,0,1),Rain,Gate); return normalize(float3(Dry.xy+R.xy,Dry.z*R.z));'
        if gate else 'return normalize(float3(Dry.xy+Rain.xy,Dry.z*Rain.z));')
    inputs = []
    for name in ('Dry', 'Rain', 'Gate') if gate else ('Dry', 'Rain'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', name)
        inputs.append(entry)
    combined.set_editor_property('inputs', inputs)
    for source,name in ((authored,'Dry'), (rain_normal,'Rain'), (gate,'Gate')):
        if source and not mel.connect_material_expressions(source, '', combined, name):
            raise RuntimeError('Cannot compose roof normal: '+name)
    output = transform(combined, True) if world_normal else combined
    if not mel.connect_material_property(output, '', prop.MP_NORMAL):
        raise RuntimeError('Cannot connect weathered roof normal')
    if gate:
        for channel, dry in ((prop.MP_BASE_COLOR, dry_color), (prop.MP_ROUGHNESS, dry_roughness),
                             (prop.MP_SPECULAR, dry_specular)):
            wet = mel.get_material_property_input_node(mat, channel)
            blend = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate)
            if not (mel.connect_material_expressions(dry, '', blend, 'A') and
                    mel.connect_material_expressions(wet, '', blend, 'B') and
                    mel.connect_material_expressions(gate, '', blend, 'Alpha') and
                    mel.connect_material_property(blend, '', channel)):
                raise RuntimeError('Cannot gate the authored exterior response')
