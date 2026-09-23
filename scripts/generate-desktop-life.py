"""Local ComfyUI desktop-life candidates. No installation into runtime assets."""
from __future__ import annotations
import argparse
import hashlib
import json
import shutil
import time
import urllib.request
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'build/comfyui-validation'
OUTPUT = ROOT / 'output/character-resources/desktop_life_pilot_v1'
URL = 'http://127.0.0.1:8190'

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def read(path):
    return json.loads(path.read_text(encoding='utf-8'))

def write(path, value):
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    tmp.replace(path)

def request(route, body=None):
    data = None if body is None else json.dumps(body).encode('utf-8')
    req = urllib.request.Request(URL + route, data, {'Content-Type': 'application/json'})
    with urllib.request.urlopen(req, timeout=40) as response:
        return json.load(response)

def inside(path, parent):
    path, parent = path.resolve(), parent.resolve()
    if not path.is_relative_to(parent):
        raise ValueError(f'Path is outside the expected directory: {path}')
    return path

def prepare(args):
    graph_path = inside(args.workflow, ROOT)
    graph = read(graph_path)
    target = OUTPUT / args.style / args.name
    if target.exists():
        raise ValueError('Choose a new candidate name; existing candidates are never overwritten')
    # Validate and fingerprint every actual source image before creating a job.
    inputs = []
    for node in graph.values():
        if node['class_type'] == 'LoadImage':
            path = inside(RUNTIME / 'input' / node['inputs']['image'], RUNTIME / 'input')
            inputs.append({'path': path.relative_to(ROOT).as_posix(), 'sha256': sha(path)})
    prefix = f'desktop_life_pilot_v1/{args.style}/{args.name}'
    for node in graph.values():
        if node['class_type'] in ('SaveImage', 'SaveVideo'):
            node['inputs']['filename_prefix'] = prefix + '/result'
    target.mkdir(parents=True)
    write(target / 'workflow.api.json', graph)
    write(target / 'job.json', {
        'schema_version': 1, 'style': args.style, 'name': args.name,
        'kind': args.kind, 'status': 'prepared', 'prompt_id': str(uuid.uuid4()),
        'workflow_sha256': sha(target / 'workflow.api.json'), 'inputs': inputs,
        'output_subfolder': prefix, 'output_node': args.output_node,
        'generator': 'local ComfyUI', 'visual_review': 'pending',
    })
    print(target / 'job.json', flush=True)

def load(job_path):
    job_path = inside(job_path, OUTPUT)
    job = read(job_path)
    if sha(job_path.parent / 'workflow.api.json') != job['workflow_sha256']:
        raise ValueError('Workflow changed after preparation')
    for source in job['inputs']:
        path = inside(ROOT / source['path'], RUNTIME / 'input')
        if sha(path) != source['sha256']:
            raise ValueError('Input changed after preparation')
    return job_path, job

def submit(args):
    path, job = load(args.job)
    if job['status'] in ('submitted', 'complete'):
        print('Already ' + job['status']); return
    if job['status'] == 'submission_uncertain':
        history = request('/history/' + job['prompt_id'])
        queue = request('/queue')
        if job['prompt_id'] in history or any(row[1] == job['prompt_id']
                for key in ('queue_running', 'queue_pending') for row in queue.get(key, [])):
            job['status'] = 'submitted'; write(path, job); return
        raise RuntimeError('Submission outcome is unknown; do not blindly submit a duplicate')
    if job['status'] != 'prepared':
        raise ValueError('Use a new candidate for a failed job')
    job['status'] = 'submission_uncertain'
    write(path, job)
    reply = request('/prompt', {'prompt': read(path.parent / 'workflow.api.json'),
        'prompt_id': job['prompt_id'], 'client_id': 'aifriends-desktop-life-pilot'})
    if reply.get('prompt_id') != job['prompt_id']:
        raise RuntimeError('Server did not preserve the requested job id')
    job['status'] = 'submitted'; write(path, job)
    print('Queued ' + job['style'] + '/' + job['name'], flush=True)

def collect(args):
    path, job = load(args.job)
    if job['status'] == 'complete':
        if sha(path.parent / job['file']) != job['sha256']:
            raise ValueError('Previously collected output changed')
        print(path.parent / job['file']); return
    while True:
        entry = request('/history/' + job['prompt_id']).get(job['prompt_id'])
        if entry:
            write(path.parent / 'history.json', entry)
            if entry.get('status', {}).get('status_str') != 'success':
                job['status'] = 'failed'; write(path, job)
                raise RuntimeError('Generation failed; see history.json')
            node = entry['outputs'][job['output_node']]
            suffix = '.png' if job['kind'] == 'image' else '.mp4'
            files = [item for key in ('images', 'gifs', 'videos') for item in node.get(key, [])
                     if item.get('filename', '').lower().endswith(suffix)]
            if len(files) != 1:
                raise ValueError('Expected exactly one saved image or video')
            saved = files[0]
            if saved.get('type') != 'output':
                raise ValueError('ComfyUI returned a non-output file')
            source = inside(RUNTIME / 'output' / saved['subfolder'] / saved['filename'],
                            RUNTIME / 'output' / job['output_subfolder'])
            target = path.parent / ('poster.png' if job['kind'] == 'image' else 'sample.mp4')
            if target.exists() and sha(target) != sha(source):
                raise ValueError('Refusing to replace a different collected output')
            if not target.exists():
                shutil.copyfile(source, target)
            job.update(status='complete', file=target.name, sha256=sha(target),
                       comfy_output=source.relative_to(ROOT).as_posix())
            write(path, job)
            print(target, flush=True); return
        if not args.watch:
            print('Pending ' + job['style'] + '/' + job['name']); return
        time.sleep(5)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    prep = commands.add_parser('prepare')
    prep.add_argument('--workflow', type=Path, required=True)
    prep.add_argument('--style', choices=('virtual', 'realistic'), required=True)
    prep.add_argument('--name', required=True)
    prep.add_argument('--kind', choices=('image', 'video'), required=True)
    prep.add_argument('--output-node', required=True)
    for name in ('submit', 'collect'):
        sub = commands.add_parser(name)
        sub.add_argument('--job', type=Path, required=True)
        if name == 'collect': sub.add_argument('--watch', action='store_true')
    args = parser.parse_args()
    if args.command == 'prepare':
        import re
        if not re.fullmatch(r'[a-z0-9][a-z0-9_-]{0,63}', args.name):
            parser.error('Use a short lowercase candidate name')
        prepare(args)
    elif args.command == 'submit': submit(args)
    else: collect(args)

if __name__ == '__main__': main()
