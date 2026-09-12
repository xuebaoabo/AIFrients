"""Generate a walk-cycle candidate using four real image key poses in local Wan.

Order is A (contact), C (passing), B (opposite contact), D (opposite
passing), A. Neither data-flow validation nor a successful generation means
the candidate has passed visual inspection or is ready for runtime import.
"""
import argparse
import hashlib
import json
import shutil
from pathlib import Path
from urllib.request import Request,urlopen

p=argparse.ArgumentParser(description=__doc__)
for flag in ('contact-a','contact-b','passing-c','passing-d'):
    p.add_argument('--'+flag,type=Path,required=True)
p.add_argument('--direction',default='right')
p.add_argument('--name',required=True)
p.add_argument('--frames',type=int,choices=(49,97),default=49)
p.add_argument('--width',type=int,default=512)
p.add_argument('--height',type=int,default=768)
p.add_argument('--seed',type=int,default=2026091240)
p.add_argument('--server',default='http://127.0.0.1:8190')
a=p.parse_args()
if not a.name.isascii() or not a.name.replace('_','').replace('-','').isalnum():
    raise SystemExit('Invalid candidate name')
if min(a.width,a.height)<32 or a.width%32 or a.height%32:
    raise SystemExit('Width and height must be positive multiples of 32')
folder=Path(__file__).resolve().parent
root=folder.parents[1]
directions=json.loads((folder/'directions.json').read_text(encoding='utf-8-sig'))
direction=next((x for x in directions['directions'] if x['direction']==a.direction),None)
if not direction:
    raise SystemExit('Unknown direction')
graph=json.loads((folder/f'wan22_keyposes_{a.frames}.api.json').read_text(encoding='utf-8-sig'))
jobs=root/'build/walk-pilot'
jobs.mkdir(parents=True,exist_ok=True)
if (jobs/f'{a.name}.job.json').exists():
    raise SystemExit('This candidate name already has a job record; use a new --name')
target=root/'build/comfyui-validation/input/walk_cycle_inputs'/a.name
target.mkdir(parents=True,exist_ok=True)
sources={'cream_walk_right_contact_A.png':a.contact_a,'cream_walk_right_contact_B.png':a.contact_b,
         'cream_walk_right_passing_C.png':a.passing_c,'cream_walk_right_passing_D.png':a.passing_d}
records=[]
for name,source in sources.items():
    shutil.copy2(source,target/name)
    records.append({'pose':name,'source':str(source.resolve()),'sha256':hashlib.sha256(source.read_bytes()).hexdigest()})
for node in graph.values():
    kind=node['class_type']; inputs=node['inputs']
    if kind=='LoadImage':
        inputs['image']=f'walk_cycle_inputs/{a.name}/'+inputs['image']
    elif kind=='Wan22ImageToVideoLatent':
        inputs['width']=a.width;inputs['height']=a.height
    elif kind=='KSampler':
        inputs['seed']=a.seed
    elif kind=='SaveImage':
        inputs['filename_prefix']=f'walk_cycles/{a.name}/raw/frame'
    elif kind=='SaveVideo':
        inputs['filename_prefix']=f'walk_cycles/{a.name}/preview'
graph['6']['inputs']['text']=(
    'A clean anime character walk cycle with continuously alternating steps and opposite arm swing. '
    'Move naturally between the contact and passing key poses: one leg supports the body while the other bends slightly, lifts its shoe and passes forward. '
    'The arms swing like relaxed pendulums and exchange their front and back roles on each step. '
    'Complete the entire left-and-right stride and return to the initial pose. Natural walking, not running. '
    +direction['direction_prompt']+' '
    'Keep the same adult woman, long brown hair, cream long-sleeved knit dress, white socks, bow shoes and illustration style. '
    'The camera is fixed. The body stays centered at the same size, with a small natural vertical bob. '
    'The head and both shoes always remain fully inside the canvas with clear margins. '
    'Solid white background, clean image without shadows, writing or colored marks.'
)
(jobs/f'{a.name}.api.json').write_text(json.dumps(graph,indent=2),encoding='utf-8')
response=json.load(urlopen(Request(a.server+'/prompt',data=json.dumps({'prompt':graph,'client_id':'aifriends-walk-production'}).encode(),headers={'Content-Type':'application/json'}),timeout=30))
response.update({'sources':records,'direction':a.direction,'dimensions':[a.width,a.height],
                 'frame_count':a.frames,'status':'submitted_requires_visual_review'})
(jobs/f'{a.name}.job.json').write_text(json.dumps(response,indent=2),encoding='utf-8')
print(json.dumps({'prompt_id':response['prompt_id'],'job':str(jobs/f'{a.name}.job.json')}))
