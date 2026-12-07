"""Copy only optimized runtime derivatives into the public SourceArt boundary."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

from tools.world_art import cloud_scenery_catalog as contract
from ue.Tools.manifest_io import write_json_atomic


def stage(pilot,output=contract.SOURCE):
    pilot,output = Path(pilot),Path(output)
    assets = {}
    for setup in contract.ROUTES:
        if setup=='020003E3':
            path = pilot/'rock/permanent-export'
            data = json.loads((path/'mound.mesh.json').read_bytes())
            report = json.loads((path/'export_report.json').read_bytes())
            record = dict(setup_id=setup,source_sha256=data['source_sha256'],
                source_bounds_m=report['source_bounds_m'],source_geometry_sha256=data['source_geometry_sha256'],
                triangles=[len(v['triangles'])//3 for v in data['lods']],
                screen_sizes=data['screen_sizes'],maximum_local_displacement_cm=0,
                coordinate_system='native RH Z-up metres; Blender glTF Y-up export')
            names = ['lod'+str(i)+'.glb' for i in range(4)]
            names += ['mound_'+c+'.png' for c in ('base','rough','normal')]
            # Keep exactly the maps that were visually approved, even if a
            # deterministic re-export's PNG metadata or bake scheduling differs.
            map_source = pilot/'rock/runtime'
        else:
            path = pilot/'vegetation'/setup
            record = json.loads((path/'payload.json').read_bytes())
            names = list(record['files'])
            map_source = path
        if record['source_sha256']!=contract.SOURCE_HASHES[setup]:
            raise ValueError('Unapproved cloud source '+setup)
        destination = output/setup
        destination.mkdir(parents=True,exist_ok=True)
        hashes = {}
        for name in names:
            origin = (map_source if name.endswith('.png') else path)/name
            target = destination/name
            shutil.copyfile(origin,target)
            hashes[name] = hashlib.sha256(target.read_bytes()).hexdigest()
        record.update(files=hashes,collision=contract.COLLISION[setup])
        assets[setup] = record
    payload = dict(schema='mattekar.cloud-scenery.v1',provenance='ProjectAuthored',spdx_license='MIT',
                   routes=contract.ROUTES,assets=assets)
    write_json_atomic(output/'payload.json',payload,indent=2,encoding='ascii',newline='\n',trailing_newline=True)
    contract.validate_source(output)
    print('CLOUD_SOURCE_PASS', {k:v['triangles'] for k,v in assets.items()})


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pilot',type=Path)
    parser.add_argument('--output',type=Path,default=contract.SOURCE)
    args = parser.parse_args()
    stage(args.pilot,args.output)
