"""Import the filigree strongbox and Falatacot reliquary in their native hinge frames."""
import hashlib
import json
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
import section_preserving_lods
from authored_prop_materials import import_texture
from import_chest_finishes import SOURCE, finish, instance, load, master, sample
from import_forged_chest import import_piece, iron_texture
from preview_bottle_grapes import custom


FILIGREE_GOLD = {
    'Shade': (.265, .165, .049),
    'Highlight': (.78, .55, .205),
    'Oxide': (.155, .106, .044),
}


def ossuary_material():
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    tile = import_texture(SOURCE / 'chest-ossuary.png', 'T_chest_ossuary')
    bone = sample(material, tile)
    relief = sample(material, iron_texture(SOURCE, 'chest-ossuary-relief.png', 'T_chest_ossuary_relief', True))
    inputs = {'Bone': bone, 'Relief': relief}
    color = custom(editing, material,
                   'float gray=dot(Bone.rgb,float3(.26,.59,.15)); '
                   'float3 aged=lerp(gray.xxx,Bone.rgb,.76)*lerp(.25,.59,smoothstep(.031,.22,gray)); '
                   'float rubbed=Relief.b*smoothstep(.038,.21,gray); '
                   'return aged+float3(.118,.086,.050)*rubbed;', inputs)
    roughness = custom(editing, material,
                       'return .85-.23*Relief.b;', {'Relief': relief})
    normal = custom(editing, material,
                    'float2 n=(Relief.rg*2-1)*float2(.54,-.54); '
                    'return float3(n,sqrt(saturate(1-dot(n,n))));', {'Relief': relief})
    editing.connect_material_property(color, '', prop.MP_BASE_COLOR)
    editing.connect_material_property(roughness, '', prop.MP_ROUGHNESS)
    editing.connect_material_property(normal, '', prop.MP_NORMAL)
    specular = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
    specular.r = .20
    editing.connect_material_property(specular, '', prop.MP_SPECULAR)
    return master(material, 'ossuary', weather.STONE)


def filigree_finishes():
    material = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty

    def tiled_sample(tex, tiling, linear=False):
        uv = editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
        uv.set_editor_property('coordinate_index', 0)
        uv.set_editor_property('u_tiling', tiling)
        uv.set_editor_property('v_tiling', tiling)
        node = editing.create_material_expression(material, unreal.MaterialExpressionTextureSample)
        node.set_editor_property('texture', tex)
        node.set_editor_property(
            'sampler_type',
            unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR if linear else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR,
        )
        editing.connect_material_expressions(uv, '', node, 'UVs')
        return node

    # Painted concept textures directly from plates-colour-v2.png and steel-v1.png (ZERO formula clouds/stripes!):
    # - Body steel (left half of steel-v1.png): 1.15x on 58 cm UV -> ~50 cm per tile, dark in sun & shade
    # - Rail/strap/lock steel (right half of steel-v1.png): 1.95x on 58 cm UV -> ~30 cm per tile, uniform hammered iron
    # - Teal/brass plates (plates-colour-v2.png): exact painted colour + relief normal + painted brass mask!
    body_tex = iron_texture(SOURCE, 'chest-filigree-body-steel.png', 'T_chest_filigree_body_steel', False)
    rail_tex = iron_texture(SOURCE, 'chest-filigree-rail-steel.png', 'T_chest_filigree_rail_steel', False)
    rail_nrm_tex = iron_texture(SOURCE, 'chest-filigree-rail-normal.png', 'T_chest_filigree_rail_normal', True)
    plate_alb_tex = iron_texture(SOURCE, 'chest-filigree-albedo.png', 'T_chest_filigree_albedo', False)
    chased_tex = iron_texture(SOURCE, 'chest-filigree-chased.png', 'T_chest_filigree_chased', True)

    body_col = tiled_sample(body_tex, 1.15, linear=False)
    rail_col = tiled_sample(rail_tex, 1.95, linear=False)
    rail_nrm = tiled_sample(rail_nrm_tex, 1.95, linear=True)
    plate_col = sample(material, plate_alb_tex, 0)
    chased = sample(material, chased_tex, 0)
    chased_a = custom(editing, material, 'return Mask.x;', {'Mask': chased})
    editing.connect_material_expressions(chased, 'A', chased_a, 'Mask')
    edge = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
    edge_a = custom(editing, material, 'return A.x;', {'A': edge})
    editing.connect_material_expressions(edge, 'A', edge_a, 'A')

    def scalar(name, val):
        p = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        p.set_editor_property('parameter_name', name)
        p.set_editor_property('default_value', val)
        return p

    def vec(name, rgb):
        p = editing.create_material_expression(material, unreal.MaterialExpressionVectorParameter)
        p.set_editor_property('parameter_name', name)
        p.set_editor_property('default_value', unreal.LinearColor(*rgb, 1.0))
        return p

    # Mode: 0 = Body dark slate-blue steel, 1 = Rail/strap/lock hammered iron, 2 = Painted teal+brass plates, 3 = Gold filigree
    mode = scalar('SurfaceMode', 0.0)
    tint = vec('Tint', (2.05, 2.30, 2.82))
    base_met = scalar('BaseMetallic', 0.28)
    base_rgh = scalar('BaseRoughness', 0.62)

    inputs = {
        'BodyCol': body_col, 'RailCol': rail_col, 'PlateCol': plate_col,
        'Chased': chased, 'BrassMask': chased_a, 'Edge': edge, 'EdgeA': edge_a,
        'Mode': mode, 'Tint': tint, 'BaseMet': base_met, 'BaseRgh': base_rgh,
    }

    # Base Color:
    # - Mode 0 (Body & lid): dark slate-BLUE forged steel from steel-v1.png left half, ~2.4x boosted &
    #   contrast-lifted so clouding & scratches stay clearly visible in shade and lid matches target slate-blue!
    # - Mode 1 (Rails, straps, lid bands, lock, rivets): crisp ~1.4x brighter cool hammered iron from steel-v1.png
    #   right half, with bright worn highlights on rivet crowns & raised lock scrolls and dark grime at their roots!
    # - Mode 2 (Teal/brass plates): exact painted colour from plates-colour-v2.png shifted slightly bluer & ~15%
    #   brighter on patina only (keeping golden brass warm!), subtle L/R variation via Edge.g, gentle rivet grime.
    # - Mode 3 (Gold filigree reliquary): warm gold tint over sculpted relief
    color = custom(
        editing, material,
        'float isRail = saturate(1.0 - abs(Mode.x - 1.0)); '
        'float isPlate = saturate(1.0 - abs(Mode.x - 2.0)); '
        'float isGold = saturate(1.0 - abs(Mode.x - 3.0)); '
        'float3 bodyBoost = max(0.0, (BodyCol.rgb - 0.015) * 1.55 + 0.015); '
        'float wornCrest = smoothstep(0.32, 0.86, Edge.r); '
        'float rootGrime = lerp(0.38, 1.0, smoothstep(0.24, 0.72, EdgeA.x)); '
        'float3 railLit = RailCol.rgb * (0.96 + 0.56 * wornCrest) * rootGrime; '
        'float3 steelBase = lerp(bodyBoost, railLit, isRail) * Tint.rgb; '
        'float lrShift = 0.93 + 0.14 * Edge.g; '
        'float lrPatch = smoothstep(0.76, 0.96, Edge.g) * (1.0 - BrassMask.x); '
        'float3 plateTone = lerp(float3(1.12, 1.24, 1.46), float3(1.18, 1.14, 1.02), BrassMask.x); '
        'float3 plateRgb = PlateCol.rgb * plateTone * Tint.rgb * lrShift; '
        'plateRgb = lerp(plateRgb, plateRgb * float3(1.06, 0.96, 0.80), lrPatch * 0.28); '
        'float rivetShadow = Chased.b * 0.55; '
        'plateRgb = lerp(plateRgb, plateRgb * 0.30, rivetShadow); '
        'float3 goldRgb = lerp(float3(0.24, 0.15, 0.045), float3(0.78, 0.56, 0.21), saturate(0.45 + 0.45 * Edge.r)); '
        'float3 col = lerp(steelBase, plateRgb, isPlate); '
        'col = lerp(col, goldRgb, isGold); '
        'float contactAO = lerp(0.84, 1.0, EdgeA.x); '
        'return col * lerp(contactAO, 1.0, max(isRail, isPlate * 0.5));',
        inputs,
    )

    # Normal:
    # - Body steel (Mode 0): subtle low-amplitude hammer micro-normal (0.14)
    # - Rails/straps/lock (Mode 1): low-contrast hammered normal directly from steel-v1.png right half (0.42)
    # - Plates (Mode 2 & 3): lighting-free 3D sculpted lobe relief normals from plates-relief-v1.png
    normal = custom(
        editing, material,
        'float isRail = saturate(1.0 - abs(Mode.x - 1.0)); '
        'float isChased = step(1.5, Mode.x); '
        'float2 rn = (RailNrm.rg * 2.0 - 1.0) * lerp(0.14, 0.42, isRail) * float2(1.0, -1.0); '
        'float2 cn = (Chased.rg * 2.0 - 1.0) * float2(1.05, -1.05); '
        'float2 n = lerp(rn, cn, isChased); '
        'return normalize(float3(n, 1.0));',
        {'RailNrm': rail_nrm, 'Chased': chased, 'Mode': mode},
    )

    # Roughness:
    # - Body steel: uniform ~0.62; Rails/lock: uniform ~0.44..0.46 (brighter worn crests slightly smoother, grime rougher!)
    # - Plates: patina = 0.72 matte rough, painted brass = 0.34 glinting worn metal!
    rough = custom(
        editing, material,
        'float isRail = saturate(1.0 - abs(Mode.x - 1.0)); '
        'float isPlate = saturate(1.0 - abs(Mode.x - 2.0)); '
        'float isGold = saturate(1.0 - abs(Mode.x - 3.0)); '
        'float wornCrest = smoothstep(0.32, 0.86, Edge.r); '
        'float railRgh = clamp(BaseRgh.x - 0.12 * wornCrest + 0.22 * (1.0 - smoothstep(0.24, 0.72, EdgeA.x)), 0.28, 0.88); '
        'float plateRgh = lerp(0.74 - 0.06 * Edge.g, 0.34, BrassMask.x); '
        'plateRgh = saturate(plateRgh + Chased.b * 0.12); '
        'float r = lerp(lerp(BaseRgh.x, railRgh, isRail), plateRgh, isPlate); '
        'return lerp(r, 0.36, isGold);',
        {'Mode': mode, 'BaseRgh': base_rgh, 'BrassMask': chased_a, 'Edge': edge, 'EdgeA': edge_a, 'Chased': chased},
    )

    # Metallic:
    # - Body steel: 0.28 so it keeps its own cool slate-blue colour in shade; Rails/lock: ~0.52 (NO cloud mask!)
    # - Plates: patina = 0.0 non-metallic, painted brass = 0.85 metallic!
    metal = custom(
        editing, material,
        'float isPlate = saturate(1.0 - abs(Mode.x - 2.0)); '
        'float isGold = saturate(1.0 - abs(Mode.x - 3.0)); '
        'float plateMet = 0.85 * BrassMask.x * (1.0 - Chased.b * 0.65); '
        'float m = lerp(BaseMet.x, plateMet, isPlate); '
        'return lerp(m, 0.88, isGold);',
        {'Mode': mode, 'BaseMet': base_met, 'BrassMask': chased_a, 'Chased': chased},
    )

    # Specular:
    spec = custom(
        editing, material,
        'float isPlate = saturate(1.0 - abs(Mode.x - 2.0)); '
        'float plateSpec = lerp(0.24, 0.56, BrassMask.x); '
        'return lerp(0.46, plateSpec, isPlate);',
        {'Mode': mode, 'BrassMask': chased_a},
    )

    for node, channel in [(color, prop.MP_BASE_COLOR), (normal, prop.MP_NORMAL),
                          (rough, prop.MP_ROUGHNESS), (metal, prop.MP_METALLIC), (spec, prop.MP_SPECULAR)]:
        editing.connect_material_property(node, '', channel)
    parent = master(material, 'chased_metal', weather.IRON)

    def inst(name, mode_v, tint_rgb, met_v, rgh_v):
        return instance(
            name, parent,
            {'Tint': tint_rgb},
            {'SurfaceMode': mode_v, 'BaseMetallic': met_v, 'BaseRoughness': rgh_v},
        )

    inst('filigree_gold', 3.0, (1.0, 1.0, 1.0), 0.88, 0.36)
    return {
        'ForgedIron': parent,
        'PlanishedSteel': inst('filigree_frame', 1.0, (1.36, 1.42, 1.52), 0.52, 0.44),
        'Filigree': inst('filigree_teal', 2.0, (1.00, 1.00, 1.00), 0.0, 0.72),
        'LockSilver': inst('filigree_silver', 1.0, (0.74, 0.78, 0.86), 0.50, 0.46),
        'Keyhole': inst('keyhole', 0.0, (0.04, 0.04, 0.04), 0.15, 0.88),
    }


def dark_oak_lining():
    """Dark aged wood interior lining for the filigree chest so no bright orange wood peeks under the lid."""
    from preview_oak_furniture import material as oak_material
    oak = oak_material()
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    base_node = mel.get_material_property_input_node(oak, prop.MP_BASE_COLOR)
    dark = custom(mel, oak, 'return Base.rgb * float3(.22, .19, .16);', {'Base': base_node})
    mel.connect_material_property(dark, '', prop.MP_BASE_COLOR)
    mel.get_material_property_input_node(oak, prop.MP_ROUGHNESS).set_editor_property('r', .84)
    mel.get_material_property_input_node(oak, prop.MP_SPECULAR).set_editor_property('r', .22)
    return master(oak, 'filigree_oak', weather.OAK)


def build(family=None):
    if family not in (None,'filigree','reliquary'):
        raise ValueError('Unknown hinged chest family: ' + str(family))
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing hinged chests')
    manifest = json.loads((SOURCE / 'chest-filigree-reliquary.provenance.json').read_text(encoding='ascii'))
    for name, expected in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != expected:
            raise RuntimeError('Chest promotion hash mismatch: ' + name)
    oak = load('M_forged_chest_oak')
    if family in (None,'filigree'):
        slots = filigree_finishes()
        slots['HoneyOak'] = dark_oak_lining()
        # Hold LOD0 well out (0.18 -> ~3.2 m at 90 deg / ~5.5 m at 55 deg) and preserve UV/material
        # boundaries at HIGHEST importance so brass & teal never shift across switches. Scale lid
        # ScreenSize by R_lid / R_body to compensate for the lid's smaller sphere radius so both
        # independent mesh components align closely in switch distance (closed and open) without
        # adding runtime C++ LOD-lockstep machinery for a single prop family.
        body_lods = [(1.0, 1.0), (0.58, 0.18), (0.30, 0.09), (0.14, 0.04)]
        body_used = {k: v for k, v in slots.items()}
        body_mesh = import_piece(
            SOURCE / 'chest-filigree-body.fbx', 'chest-filigree-body', body_used,
            lods=body_lods, preserve_surfaces=True, drop_weak=False,
        )
        r_body = max(1.0, float(body_mesh.get_bounds().sphere_radius))
        lid_used = {k: v for k, v in slots.items() if k not in ('LockSilver', 'Keyhole')}
        # Import lid once to read its exact bounding sphere radius, then lock matched ScreenSize!
        lid_mesh = import_piece(
            SOURCE / 'chest-filigree-lid.fbx', 'chest-filigree-lid', lid_used,
            lods=body_lods, preserve_surfaces=True, drop_weak=False,
        )
        r_lid = max(1.0, float(lid_mesh.get_bounds().sphere_radius))
        scale = r_lid / r_body
        lid_lods = [(frac, 1.0 if i == 0 else round(scr * scale, 4)) for i, (frac, scr) in enumerate(body_lods)]
        if abs(scale - 1.0) > 0.002:
            section_preserving_lods.refit(lid_mesh, lid_lods, weighted=True, preserve_surfaces=True, drop_weak=False)
            section_preserving_lods.save_refit(lid_mesh)
            print('MATCHED_LID_LOD_SCREENS', 'scale=%.4f' % scale, lid_lods,
                  [lid_mesh.get_num_triangles(i) for i in range(lid_mesh.get_num_lods())])
    if family in (None,'reliquary'):
        forged = master(finish((.012,.018,.027),(.14,.16,.18),.87,.43), 'blued_steel', weather.IRON)
        bone = ossuary_material()
        for role in ('body','lid'):
            slots = {'ForgedIron':forged,'SkullRelief':bone}
            if role == 'body':
                slots['HoneyOak'] = oak
            name = 'chest-reliquary-' + role
            import_piece(SOURCE / (name + '.fbx'),name,slots)


if __name__ == '__main__':
    build()
