"""Add the socket fitter to the saved Tomb masonry graphs, including the wet finishes."""
import unreal as u

from material_graph_edit import batch, quiet, require_no_play_session, surface_node, surface_tail
from tomb_room_materials import ROOT, SOURCE, world_vector
from tomb_shared_paving import connect_inputs


def fit_surface(pixel, original):
    # The two sides may start ten metres apart in the donor chart. Evaluate
    # the two finishes independently; interpolating their UVs stretches grain.
    start = '// Begin saved Tomb wall surface\n'
    end = '// End saved Tomb wall surface\n'
    if start in original:
        body = original.partition(start)[2].partition(end)[0]
    else:
        original = original.split('// End fitted Tomb socket\n')[-1]
        body, sep, _ = original.rpartition('MkOutNormal=')
        if not sep:
            raise ValueError('Missing wall surface outputs')
    return pixel + '''
float3 wallColour=0, wallNormal=0;
float wallRough=0,wallSpec=0,wallMetal=0,wallAO=0;
float3 authoredLocal=Local;
[unroll] for (int passIndex=0; passIndex<2; ++passIndex) {
    if (passIndex==1 && jointWeight<.0001) break;
    Local=authoredLocal;
    if(passIndex==1) { UV=jointUV; Tint.rgb=jointTint.rgb; Olive=jointTint.a; Face=jointNormal; }
''' + start + body + end + '''
    float finishWeight=passIndex==0 ? 1-jointWeight : jointWeight;
    wallColour+=finishWeight*Colour; wallNormal+=finishWeight*Normal;
    wallRough+=finishWeight*Roughness; wallSpec+=finishWeight*Specular; wallAO+=finishWeight*AO; wallMetal+=finishWeight*Metallic;
}
MkOutNormal=normalize(wallNormal);MkOutRoughness=wallRough;MkOutSpecular=wallSpec;
MkOutAO=wallAO;MkOutMetallic=wallMetal;return wallColour;'''


def build():
    require_no_play_session('Fit Tomb wall joins')
    edit = u.MaterialEditingLibrary
    shader = (SOURCE/'Fitted/wall-joint.hlsl').read_text(encoding='ascii')
    pixel = ('#define TOMBWALL_PIXEL 1\nfloat2 jointUV=0; float4 jointTint=0; float3 jointNormal=0;\n'
             + shader + '\n#undef TOMBWALL_PIXEL\n')
    vertex = '#define TOMBWALL_PIXEL 0\n' + shader + '\n#undef TOMBWALL_PIXEL\n'
    names = ['M_Stone', *['Passage/Finishes/'+n for n in
             ('M_DampStoryWall','M_WaterwornWall','M_ChamberSeepWall','M_WaterwornReveal')]]
    for name in names:
        mat = u.load_asset(ROOT+name)
        if not mat:
            raise ValueError('Missing wall master ' + name)
        nodes = edit.get_material_expressions(mat)
        customs = [n for n in nodes if isinstance(n,u.MaterialExpressionCustom)]
        surface, = [n for n in customs if 'struct CornerMinerals' in n.get_editor_property('code')]
        original = surface.get_editor_property('code').split('// End fitted Tomb socket\n')[-1]
        if '// Tomb board end' not in original:
            at = original.rindex('MkOutNormal=')
            original = original[:at] + '''// Tomb board end
if (WallEndGrain>.5 && Tint.b>.46 && Tint.b<.65) {
    float2 board = UV*100;
    float r=length(float2(board.x*.60,board.y)+float2(12,4));
    float ring=.5+.5*sin(r*1.65+1.4*sin(board.y*.17));
    Colour*=.79+.15*ring;
    Roughness=max(Roughness,.76);
}
''' + original[at:]
        offset = next((n for n in customs if 'return WallOffset;' in n.get_editor_property('code')),None)
        with batch(mat) as built:
            if offset:
                quiet(offset,'code',vertex+'\n'+surface_tail([('WallOffset',3)]))
            else:
                if edit.get_material_property_input_node(mat,u.MaterialProperty.MP_WORLD_POSITION_OFFSET):
                    raise ValueError('Existing wall displacement on '+name)
                count = edit.create_material_expression(mat,u.MaterialExpressionScalarParameter)
                quiet(count,'parameter_name','WallJointCount')
                table = edit.create_material_expression(mat,u.MaterialExpressionTextureObjectParameter)
                quiet(table,'parameter_name','WallJointData')
                quiet(table,'texture',u.load_asset(ROOT+'Fitted/Finishes/T_SharedPavingField'))
                quiet(table,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
                inputs = dict(WallJointCount=count,WallJointData=table)
                end_grain = edit.create_material_expression(mat,u.MaterialExpressionScalarParameter)
                quiet(end_grain,'parameter_name','WallEndGrain')
                connect_inputs(surface,dict(inputs,WallEndGrain=end_grain))
                inputs.update(Local=next(n for n in nodes if isinstance(n,u.MaterialExpressionPreSkinnedPosition)),
                              Tint=next(n for n in nodes if isinstance(n,u.MaterialExpressionVertexColor)))
                offset = surface_node(mat,vertex,inputs,[('WallOffset',3)])['WallOffset']
                if not edit.connect_material_property(world_vector(mat,offset),'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET):
                    raise RuntimeError('Could not connect wall displacement')
            quiet(surface,'code',fit_surface(pixel,original))
            quiet(mat,'max_world_position_offset_displacement',90.)
        if built.errors or not u.EditorAssetLibrary.save_loaded_asset(mat):
            raise RuntimeError(str(built.errors) or 'Could not save ' + name)
