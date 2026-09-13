"""Prepare, submit and collect local ComfyUI facial edits using an appearance profile.

Keeps the source body's RGB and alpha outside a feathered facial-feature mask.
Uses the previously validated project Qwen Image Edit workflow, without
modifying original assets or another appearance's generation records.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import time
import urllib.error
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT/'build/comfyui-validation'
TEMPLATE = ROOT/'docs/comfyui-cream-knit/qwen_expression_edit.api.json'
EXPRESSIONS = ROOT/'docs/comfyui-cream-knit/expressions.json'
LABELS = {'idle':'原待机','smile':'微笑','happy':'开心','shy':'害羞','thinking':'思考',
          'surprised':'惊讶','sad':'难过','sleepy':'困倦','wink':'俏皮','starry':'期待','question':'疑惑'}

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def request(url, route, body=None):
    data = None if body is None else json.dumps(body).encode('utf-8')
    req = urllib.request.Request(url.rstrip('/')+route, data, {'Content-Type':'application/json'})
    try:
        return json.load(urllib.request.urlopen(req,timeout=30))
    except urllib.error.HTTPError as e:
        raise RuntimeError(e.read().decode('utf-8')) from e

def feature_mask(profile, size):
    mask = Image.new('L',size,0); d = ImageDraw.Draw(mask)
    for polygon in profile['eye_polygons']:
        d.polygon([tuple(p) for p in polygon],fill=255)
    d.ellipse(profile['mouth_ellipse'],fill=255)
    return mask.filter(ImageFilter.GaussianBlur(profile['feather_px']))

def preview(output, label):
    board = Image.new('RGB',(1280,1080),'#f6f1eb'); d = ImageDraw.Draw(board)
    font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',24)
    d.text((22,18),f'{label} · 表情制作',font=font,fill='#543d32')
    for i,(name,text) in enumerate(LABELS.items()):
        p=output/'sprites'/f'{name}.png'
        x,y=i%4*320,65+i//4*330
        d.rounded_rectangle((x+10,y,x+310,y+318),radius=14,fill='white')
        if p.exists():
            im=Image.open(p).convert('RGBA').crop((320,115,704,435)); im.thumbnail((288,256),Image.Resampling.LANCZOS)
            board.paste(im,(x+(320-im.width)//2,y+10),im)
        d.text((x+24,y+282),text,font=font,fill='#543d32')
    board.save(output/'expression-preview.png')

def collect(manifest_path, watch):
    manifest=json.loads(manifest_path.read_text(encoding='utf-8'))
    output=manifest_path.parent
    profile=manifest['profile']; source=ROOT/profile['source']
    if sha(source)!=manifest['source_sha256']:
        raise ValueError('Reference sprite changed after submission')
    original=Image.open(source).convert('RGBA'); mask=feature_mask(profile,original.size)
    mask_arr=np.asarray(mask)
    while True:
        complete,failed,pending=[],[],[]
        for job in manifest['jobs']:
            name=job['name']; target=output/'sprites'/f'{name}.png'
            if target.exists():
                complete.append(name); continue
            entry=request(manifest['url'],'/history/'+job['prompt_id']).get(job['prompt_id'])
            if not entry:
                pending.append(name); continue
            (output/'jobs'/f'{name}.history.json').write_text(json.dumps(entry,indent=2),encoding='utf-8')
            if entry.get('status',{}).get('status_str')!='success':
                failed.append(name); continue
            saved=entry['outputs']['16']['images'][0]
            edited=(RUNTIME/'output'/saved['subfolder']/saved['filename']).resolve()
            if not edited.is_relative_to((RUNTIME/'output').resolve()):
                raise ValueError('ComfyUI output path escaped the project output')
            edit=Image.open(edited).convert('RGB')
            if edit.width!=edit.height:
                raise ValueError('Expected a square face edit')
            x0,y0,x1,y1=profile['crop']
            layer=original.convert('RGB'); layer.paste(edit.resize((x1-x0,y1-y0),Image.Resampling.LANCZOS),(x0,y0))
            combined=Image.composite(layer,original.convert('RGB'),mask)
            combined.putalpha(original.getchannel('A'))
            before=np.asarray(original); after=np.asarray(combined)
            alpha_equal=np.array_equal(before[...,3],after[...,3])
            outside_equal=np.array_equal(before[mask_arr==0],after[mask_arr==0])
            if not alpha_equal or not outside_equal:
                raise ValueError('Protected pixels changed')
            combined.save(target)
            audit={'file':name+'.png','source':profile['source'],'source_sha256':sha(source),
                   'generated_face':edited.relative_to(ROOT).as_posix(),'prompt_id':job['prompt_id'],
                   'size':list(original.size),'alpha_exact':alpha_equal,
                   'outside_feature_mask_exact':outside_equal,'sha256':sha(target)}
            (output/'audit'/f'{name}.json').write_text(json.dumps(audit,indent=2),encoding='utf-8')
            complete.append(name); print('Collected '+name,flush=True)
        status={'complete':complete,'failed':failed,'pending':pending}
        (output/'status.json').write_text(json.dumps(status,indent=2),encoding='utf-8')
        preview(output,profile['label'])
        if failed:
            raise RuntimeError('Local generation failed: '+', '.join(failed))
        if not watch or not pending:
            print(json.dumps(status),flush=True); break
        time.sleep(8)
    if len(complete)==10:
        assets=[{'file':'idle.png','sha256':sha(output/'sprites/idle.png'),'production':'original_idle_unchanged'}]
        assets.extend(json.loads((output/'audit'/f'{name}.json').read_text(encoding='utf-8')) for name in complete)
        (output/'manifest.json').write_text(json.dumps({'appearance_id':profile['appearance_id'],
            'status':'candidate_visual_review','generator':'local ComfyUI Qwen Image Edit 2511 INT8 + Lightning 4 steps',
            'reference_sha256':manifest['source_sha256'],'assets':assets},ensure_ascii=False,indent=2),encoding='utf-8')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile',type=Path)
    parser.add_argument('--output',type=Path)
    parser.add_argument('--url',default='http://127.0.0.1:8190')
    parser.add_argument('--submit',action='store_true')
    parser.add_argument('--watch',action='store_true')
    parser.add_argument('--collect',type=Path)
    args=parser.parse_args()
    if args.collect:
        collect(args.collect.resolve(),args.watch); return
    if not args.profile or not args.output:
        parser.error('--profile and --output are required for preparation/submission')
    profile=json.loads(args.profile.read_text(encoding='utf-8')); output=args.output.resolve()
    if not output.is_relative_to((ROOT/'output').resolve()) or (output/'jobs.json').exists():
        parser.error('Use a new project output folder; collect an existing submission separately')
    source=ROOT/profile['source']; original=Image.open(source).convert('RGBA')
    if original.size!=(1024,1536): raise ValueError('Expected 1024x1536 original sprite')
    for sub in ('sprites','audit','jobs','references'):
        (output/sub).mkdir(parents=True,exist_ok=True)
    original.save(output/'sprites/idle.png')
    # Keep original file bytes for exact provenance and source verification.
    (output/'sprites/idle.png').write_bytes(source.read_bytes())
    mask=feature_mask(profile,original.size); mask.save(output/'audit/feature-mask.png')
    canvas=Image.new('RGBA',original.size,'white'); canvas.alpha_composite(original)
    face=canvas.crop(profile['crop']).convert('RGB')
    input_name=profile['appearance_id']+'_face_input.png'
    face.save(output/'references'/input_name)
    (RUNTIME/'input').mkdir(parents=True,exist_ok=True)
    face.save(RUNTIME/'input'/input_name)
    expressions=json.loads(EXPRESSIONS.read_text(encoding='utf-8'))
    manifest={'profile':profile,'source_sha256':sha(source),'url':args.url,'jobs':[]}
    for index,(name,expression) in enumerate(expressions.items()):
        graph=json.loads(TEMPLATE.read_text(encoding='utf-8'))
        graph['1']['inputs']['image']=input_name
        prompt=('Edit only the facial expression of this same illustrated adult character. '+expression+' '
                'Keep exact identity, face position, head angle, facial outline, nose, brown hair and bangs, skin tone, '+
                profile['clothing_description']+', pose, framing, lighting and illustration style. '
                'Do not move or resize any part. Preserve every detail outside the eyes, eyebrows and mouth. '
                'Same square input composition with a white background. No captions, symbols, logos or watermark.')
        graph['9']['inputs']['prompt']=prompt
        graph['14']['inputs']['seed']=2026091301+index
        graph['16']['inputs']['filename_prefix']=profile['appearance_id']+'_expressions/'+name
        (output/'jobs'/f'{name}.api.json').write_text(json.dumps(graph,ensure_ascii=False,indent=2),encoding='utf-8')
        (output/'jobs'/f'{name}.txt').write_text(prompt,encoding='utf-8')
        if args.submit:
            result=request(args.url,'/prompt',{'prompt':graph,'client_id':'aifriends-'+profile['appearance_id']})
            manifest['jobs'].append({'name':name,**result})
            (output/'jobs.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2),encoding='utf-8')
            print('Queued '+name,flush=True)
    if args.submit:
        collect(output/'jobs.json',args.watch)
    else:
        print('Prepared '+str(output)+'; add --submit to generate')

if __name__=='__main__': main()
