"""Prepare facing-specific walking contact references with local Qwen Edit.

These are single pose candidates, not finished walking cycles. Generated output
goes to the isolated ComfyUI workspace; accepted expression assets are untouched.
"""
import argparse
import copy
import hashlib
import json
import shutil
from pathlib import Path
from urllib.request import Request, urlopen
from PIL import Image

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--directions',nargs='+',required=True)
p.add_argument('--name',default='contacts_v1')
p.add_argument('--server',default='http://127.0.0.1:8190')
a=p.parse_args()
root=Path(__file__).resolve().parents[2]
spec=json.loads((Path(__file__).parent/'directions.json').read_text(encoding='utf-8-sig'))
directions={x['direction']:x for x in spec['directions']}
if any(x not in directions for x in a.directions):
    raise SystemExit('Unknown direction')
if not a.name.isascii() or not a.name.replace('_','').replace('-','').isalnum():
    raise SystemExit('Invalid batch name')
runtime=root/'build/comfyui-validation'
jobs=root/'build/walk-pilot'/a.name
jobs.mkdir(parents=True,exist_ok=True)
if any(jobs.glob('*.job.json')):
    raise SystemExit('This batch already has job records; use a new --name to preserve its exact inputs')
inputs=runtime/'input/walk_direction_inputs'/a.name
inputs.mkdir(parents=True,exist_ok=True)
original=Image.open(root/spec['primary_identity_reference']).convert('RGBA')
white=Image.new('RGBA',original.size,'white'); white.alpha_composite(original)
white.convert('RGB').save(inputs/'walk_identity_white.png')
shutil.copy2(root/spec['optional_contact_pose_reference'],inputs/'walk_contact_reference.png')
template=json.loads((root/'docs/comfyui-cream-knit/qwen_expression_edit.api.json').read_text(encoding='utf-8-sig'))
template['1']['inputs']['image']=f'walk_direction_inputs/{a.name}/walk_identity_white.png'
template['17']={'class_type':'LoadImage','inputs':{'image':f'walk_direction_inputs/{a.name}/walk_contact_reference.png'}}
template['18']={'class_type':'FluxKontextImageScale','inputs':{'image':['17',0]}}
for node in ('9','10'):
    template[node]['inputs']['image2']=['18',0]
source_records=[{'role':role,'path':str((root/spec[key]).resolve()),
                 'sha256':hashlib.sha256((root/spec[key]).read_bytes()).hexdigest()}
                for role,key in [('identity','primary_identity_reference'),('pose','optional_contact_pose_reference')]]
for name in a.directions:
    graph=copy.deepcopy(template)
    description=directions[name]
    prompt=(
        'Create one clean full-body anime walking contact pose of the same adult woman. '
        'Image 1 defines her exact identity, long brown hair, face, cream long-sleeved knitted dress, white ankle socks, cream bow shoes and illustration style. '
        'Image 2 is only a reference for separated arms and legs during walking. Its right-facing direction must be changed to the requested direction. '
        +description['direction_prompt']+' '+spec['normal_walk_contacts']+' '
        'Keep the entire figure visible and centered at the same scale as Image 1, with clear margins around hair and both shoes. '
        'Her upright body stays balanced between the supporting feet; relaxed neutral face. '
        'A single isolated character, exactly one pose. Solid pure white background, no floor, no cast shadows, no scenery, no grid, no text, no watermark. '
        'Match the fine original linework, colors and knitted fabric details.'
    )
    graph['9']['inputs']['prompt']=prompt
    graph['14']['inputs']['seed']=2026091210+list(directions).index(name)
    graph['16']['inputs']['filename_prefix']=f'walk_references/{a.name}/{name}'
    (jobs/f'{name}.api.json').write_text(json.dumps(graph,indent=2),encoding='utf-8')
    response=json.load(urlopen(Request(a.server+'/prompt',data=json.dumps({'prompt':graph,'client_id':'aifriends-walk-production'}).encode(),headers={'Content-Type':'application/json'}),timeout=30))
    response['sources']=source_records
    (jobs/f'{name}.job.json').write_text(json.dumps(response,indent=2),encoding='utf-8')
    print(json.dumps({'direction':name,**response}),flush=True)
