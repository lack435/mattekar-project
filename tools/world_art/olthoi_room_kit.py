"""Original saved pieces and accepted light preset for generated wide rooms."""
import json
import math
from pathlib import Path

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons'
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/'
WIDE=ROOT+'OlthoiWideRoomSpines/'

# Local seats on the pooled gel, in the authored corner meshes' coordinates.
WALL_GEL_SEATS = {
    'CornerA_LowerBridge': (291.4,-437.4,428.0),
    'CornerB_LowerBridge': (307.9,-431.1,465.6),
    'CornerB_ContactGel': (-373.4,122.9,550.2),
    'CornerC_LowerBridge': (291.8,-437.2,457.1),
    'CornerD_LowerBridge': (268.5,-434.1,445.2),
}


def fit_wall_spans(owners, rows):
    """Place the two authored skins after the complete room profile matches."""
    for row in rows:
        owner = owners.get(row['cell'])
        if not owner or 'wall' not in owner['groups'] or owner.get('reuse_group'):
            continue
        corners = {owners.get(portal['other'], {}).get('reuse_group') for portal in row['portals']}
        if 'jambs' in owner.get('spines', {}) and 'CornerD' in corners:
            name = 'entrance'
            binding = {}
        elif {'CornerB', 'CornerC'} <= corners:
            name = 'back'
            # Keep the mesh in CornerB's material coordinates. The return's
            # origin is one bay along local Y, turned -90 degrees to this owner.
            half = math.sqrt(.5)
            binding = dict(material=WIDE+'M_CornerB_wall', translation=[0, 1000, 0],
                           rotation=[0, 0, -half, half])
        else:
            continue
        path = SOURCE / 'OlthoiWideRoomSpines' / ('wall_' + name + '.json')
        with path.open(encoding='ascii') as source:
            owner['groups']['wall'] = json.load(source)
        owner['wall_binding'] = binding


def manifest():
    return json.loads((SOURCE/'OlthoiHive/modules.json').read_text(encoding='ascii'))['groups']


def saved_pieces(record, groups):
    result={}
    group=record.get('reuse_group')
    if group:
        for piece in groups[group]['pieces']:
            if piece['finish'] in ('ground','crown'):continue
            result[piece['name']]=dict(piece,asset=ROOT+'OlthoiHive/SM_'+piece['name'])
            if record.get('bank_gel_seat') and piece['finish']=='gel' and piece['name'].endswith(('Bridge','ContactGel')):
                result[piece['name']+'_film'] = dict(asset=result[piece['name']]['asset'],
                    material=WIDE+'M_wall_gel_film', parameters=piece['parameters'], gel_film=True, no_shadow=True)
            if piece['finish'] in ('wall','join','lower'):
                result[piece['name']]['material']=WIDE+'M_'+group+'_'+piece['finish']
        if group.startswith('Corner') and not group.endswith('Roof'):
            name='bank_roots' if group=='CornerB' else 'bank_roots_'+group
            result[name]=dict(asset=ROOT+'OlthoiGallery/SM_'+name,motion=True)
            if record.get('bank_gel_seat'):
                result[name]['material'] = WIDE+'M_bank_gel'
        if group in ('CornerARoof','CornerCRoof') and not record.get('spines'):
            name='spine_'+group.removesuffix('Roof')
            result[name]=dict(asset=ROOT+'OlthoiCeiling/SM_'+name)
    mount=record.get('gill_mount',{})
    if record.get('central_roof') or mount:
        for name in ('Gills2_shell','Gills2_membrane'):
            pose={key:mount[key] for key in ('translation','rotation','scale') if key in mount}
            result[name]=dict(pose,asset=ROOT+'OlthoiCeiling/SM_'+name,motion=name.endswith('membrane'))
            if record.get('sanctuary_canopy') and mount and name=='Gills2_shell':
                result[name]['material'] = WIDE+'M_canopy_spine'
    for index,spec in enumerate(record.get('spine_lights',[])):
        x,y,z=spec['normal']
        rotation=(-y,x,0.,1.+z) if z>-.99999 else (1.,0.,0.,0.)
        length=math.sqrt(sum(v*v for v in rotation))
        for name in ('root','membrane'):
            piece=dict(asset=ROOT+'OlthoiLightOrgan/SM_'+name,translation=spec['point'],
                       rotation=[v/length for v in rotation],scale=spec['scale'])
            if name=='membrane':
                piece.update(no_shadow=True,parameters=dict(VeinGlow=.65,VeinTint=[v/max(spec['colour']) for v in spec['colour']]))
            result[f'SpineOrgan{index}_{name}']=piece
    if group:
        for light in groups[group]['lights']:
            piece=result.get(light['piece'])
            if piece:
                piece.setdefault('parameters',{}).update(HiveColour=light['colour'],HiveGlow=263.9*light['glow'])
    return [dict(piece,name=name) for name,piece in result.items()]


def lights(record,groups):
    result=[]
    group=record.get('reuse_group')
    if group:
        for light in groups[group]['lights']:
            if light['strength']>0 and light.get('target') is None:
                result.append(dict(position=light['position'],colour=light['colour'],
                                   power=263.9*light['strength'],radius=light['radius']))
        if record.get('bank_gel_seat'):
            result.append(dict(position=record['bank_gel_seat'],colour=(.30,.40,.74),power=180.,
                               radius=235.,source=16.,specular=.15,indirect=0.))
            for piece in groups[group]['pieces']:
                if piece['name'] in WALL_GEL_SEATS:
                    result.append(dict(position=WALL_GEL_SEATS[piece['name']],colour=(.29,.39,.70),power=65.,
                                       radius=155.,source=13.,specular=.14,indirect=0.))
    mount=record.get('gill_mount',{})
    if record.get('central_roof') or mount:
        emitter=mount.get('emitter',(-51.7630534712,-108.121091334,213.731533983))
        scale=mount.get('scale',1.)
        power=315.9*scale**2
        result.extend([dict(position=emitter,colour=(.62,.53,.67),power=power,radius=1150.,
                            spot=True,rotation=(-90,0,0),falloff=1.6,source=32.*scale,length=160.*scale,inner=45.,outer=75.),
                       dict(position=emitter,colour=(.62,.53,.67),power=power*.8,radius=260.*scale,shadow=False,indirect=0.)])
    for spec in record.get('spine_lights',[]):
        offset=spec.get('emitter_offset',22.)
        result.append(dict(position=[p+n*offset for p,n in zip(spec['point'],spec['normal'])],
                           colour=spec['colour'],power=spec['power'],radius=spec['reach'],falloff=spec['falloff'],source=12.))
    return result
