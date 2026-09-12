"""Use the local ComfyUI BiRefNet model to make genuine alpha cutouts.

The input artwork is copied, never overwritten. A job record maps each output
index back to its original PNG. This does not declare the motion production-ready.
"""
import argparse
import hashlib
import json
import re
import shutil
from pathlib import Path
from urllib.request import Request, urlopen
from PIL import Image

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--input', type=Path, required=True)
p.add_argument('--indices', help='Comma-separated zero-based indices; omitted selects all PNGs')
p.add_argument('--name', required=True)
p.add_argument('--server', default='http://127.0.0.1:8190')
a = p.parse_args()
if not a.name.isascii() or not a.name.replace('_', '').replace('-', '').isalnum():
    raise SystemExit('Name must contain only ASCII letters, digits, underscores or hyphens')
root = Path(__file__).resolve().parents[2]
runtime = root / 'build/comfyui-validation'
def natural_key(path):
    return [int(s) if s.isdigit() else s.casefold() for s in re.split(r'(\d+)', path.name)]
files = sorted(a.input.glob('*.png'), key=natural_key) if a.input.is_dir() else [a.input]
indices = [int(x) for x in a.indices.split(',')] if a.indices else list(range(len(files)))
if not indices or len(indices) != len(set(indices)) or any(i < 0 or i >= len(files) for i in indices):
    raise SystemExit('Invalid selection')
jobs = root / 'build/walk-pilot'
if (jobs/f'{a.name}_cutout.job.json').exists():
    raise SystemExit('This candidate name already has a job record; use a new --name')
dimensions = set()
for i in indices:
    with Image.open(files[i]) as source:
        if source.format != 'PNG' or getattr(source, 'n_frames', 1) != 1:
            raise SystemExit('Inputs must be individual PNG frames')
        source.load()
        dimensions.add(source.size)
if len(dimensions) != 1:
    raise SystemExit('Selected frames have different dimensions; refusing implicit ImageBatch resizing')
inputs = runtime / 'input/walk_cutouts' / a.name
inputs.mkdir(parents=True, exist_ok=True)
graph = {'1': {'class_type':'LoadBackgroundRemovalModel', 'inputs':{'bg_removal_name':'birefnet.safetensors'}}}
next_id = 2
joined = None
sources = []
for i in indices:
    source = files[i]
    name = f'{i:04d}_{source.name}'
    shutil.copy2(source, inputs / name)
    image_id = str(next_id)
    next_id += 1
    graph[image_id] = {'class_type':'LoadImage', 'inputs':{'image':f'walk_cutouts/{a.name}/{name}'}}
    if joined is None:
        joined = [image_id, 0]
    else:
        batch_id = str(next_id)
        next_id += 1
        graph[batch_id] = {'class_type':'ImageBatch','inputs':{'image1':joined,'image2':[image_id,0]}}
        joined = [batch_id, 0]
    sources.append({'source_index':i, 'source':str(source.resolve()), 'sha256':hashlib.sha256(source.read_bytes()).hexdigest()})
remove, invert, alpha, save = (str(next_id+i) for i in range(4))
graph[remove] = {'class_type':'RemoveBackground','inputs':{'bg_removal_model':['1',0],'image':joined}}
graph[invert] = {'class_type':'InvertMask','inputs':{'mask':[remove,0]}}
graph[alpha] = {'class_type':'JoinImageWithAlpha','inputs':{'image':joined,'alpha':[invert,0]}}
graph[save] = {'class_type':'SaveImage','inputs':{'images':[alpha,0],'filename_prefix':f'walk_cutouts/{a.name}/frame'}}
jobs.mkdir(parents=True, exist_ok=True)
(jobs/f'{a.name}_cutout.api.json').write_text(json.dumps(graph,indent=2),encoding='utf-8')
response = json.load(urlopen(Request(a.server+'/prompt',data=json.dumps({'prompt':graph,'client_id':'aifriends-walk-production'}).encode(),headers={'Content-Type':'application/json'}),timeout=30))
response['sources'] = sources
(jobs/f'{a.name}_cutout.job.json').write_text(json.dumps(response,indent=2),encoding='utf-8')
print(json.dumps({'prompt_id':response['prompt_id'], 'count':len(sources), 'job':str(jobs/f'{a.name}_cutout.job.json')}))
