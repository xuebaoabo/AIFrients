"""Measure existing atlases and describe stable, long-lived scene composition.

Reads PNGs for geometry only. No image pixels are generated, rewritten or saved.
The renderer keeps frame zero as a fixed plate and replaces only gesture regions.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'assets/scenes/chibi_pixel_daily_v2/manifest.json'
OUT = ROOT / 'output/character-resources/chibi_pixel_companion_v3'
HEADER = ROOT / 'apps/character-host/src/character/ChibiPixelScenePresentation.h'

# Regions are fractions of the fixed 1122-square scene viewport at (0, 244).
# The first region contains the eyes. Remaining regions contain hands/props,
# deliberately excluding the table legs, cushion, mat, shoes and outer hair.
PROFILES = {
    'reading': dict(delays=[32000, 48000, 42000, 56000], blink=[36, 38, 40],
                    regions=[[.30,.30,.39,.14],[.25,.47,.53,.22]]),
    'tea': dict(delays=[38000, 57000, 44000, 62000], blink=[24,18,24],
                regions=[[.37,.30,.30,.14],[.37,.445,.36,.23]]),
    'rest': dict(delays=[62000, 85000, 74000, 96000], blink=[2,3,5],
                 regions=[[.28,.30,.41,.15],[.25,.47,.49,.30]]),
    'dance': dict(delays=[9000, 14000, 11000, 17000], blink=[],
                  regions=[[.31,.28,.37,.15],[.09,.0,.83,.89]]),
    'fan': dict(delays=[4500, 8000, 6000, 11000], blink=[],
                regions=[[.31,.30,.38,.15],[.09,.25,.44,.48]]),
    'noodles': dict(delays=[9000, 14000, 11000, 18000], blink=[24,26,28],
                    regions=[[.30,.30,.41,.15],[.26,.455,.50,.235]]),
}


def measure_eyes(frame, image, scene):
    x,y,w,h=frame['source_rect']
    rgba=np.asarray(image)[y:y+h,x:x+w]
    left,top,width,height=frame['destination_rect']
    xx=left+(np.arange(w)+.5)*width/w
    yy=top+(np.arange(h)+.5)*height/h
    r,g,b=rgba[:,:,:3].astype(np.int16).transpose(2,0,1)
    mask=(rgba[:,:,3]>=192)&(r<122)&(g<82)&(b<76)&((r-g)>6)
    mask &= (xx[None,:] > 1122*.27)&(xx[None,:] < 1122*.77)
    mask &= (yy[:,None] > 244+1122*.31)&(yy[:,None] < 244+1122*.47)
    visited=np.zeros(mask.shape,dtype=bool); components=[]
    for sy,sx in zip(*np.nonzero(mask)):
        if visited[sy,sx]: continue
        stack=[(int(sy),int(sx))];visited[sy,sx]=True;pixels=[]
        while stack:
            cy,cx=stack.pop();pixels.append((cy,cx))
            for dy,dx in ((1,0),(-1,0),(0,1),(0,-1)):
                ny,nx=cy+dy,cx+dx
                if 0<=ny<h and 0<=nx<w and mask[ny,nx] and not visited[ny,nx]:
                    visited[ny,nx]=True;stack.append((ny,nx))
        ys,xs=zip(*pixels);x0,x1=min(xs),max(xs)+1;y0,y1=min(ys),max(ys)+1
        density=len(pixels)/((x1-x0)*(y1-y0))
        if 6 <= x1-x0 <= 32 and 2 <= y1-y0 <= 28 and len(pixels)>=15 and density<.88:
            components.append([left+x0*width/w,top+y0*height/h,
                left+x1*width/w,top+y1*height/h,len(pixels)])
    if len(components)<2: raise ValueError('Could not identify both eyes')
    # Prefer the two substantial eye/eyelash clusters inside the face, rather
    # than a small eyebrow or a narrow lock of hair touching the search boundary.
    pairs=[]
    for a in components:
        for b in components:
            ax=(a[0]+a[2])/2;bx=(b[0]+b[2])/2
            ay=(a[1]+a[3])/2;by=(b[1]+b[3])/2
            if 120 < bx-ax < 310 and abs(by-ay)<65:
                face_region=PROFILES[scene]['regions'][0]
                expected_x=(face_region[0]+face_region[2]/2)*1122
                if abs((ax+bx)/2-expected_x)>90: continue
                score=a[4]+b[4]-abs((bx-ax)-205)*.7-abs(by-ay+25)*.9
                score-=abs((ay+by)/2-(244+1122*.405))*3
                score-=abs((ax+bx)/2-expected_x)*.6
                pairs.append((score,a[:4],b[:4]))
    if not pairs: raise ValueError('Could not pair the eye clusters')
    _,first,second=max(pairs,key=lambda item:item[0])
    return [first,second]


def measure_static_bounds(clip, frame, images):
    image = images[frame['atlas_index']]
    x,y,w,h = frame['source_rect']
    pixels = np.asarray(image)[y:y+h,x:x+w]
    left,top,width,height = frame['destination_rect']
    yy = top + (np.arange(h) + .5) * height / h
    mask = (pixels[:,:,3] >= 192) & (yy[:,None] >= 244 + 1122*.79)
    rows,cols = np.nonzero(mask)
    if not len(rows):
        raise ValueError('Missing fixed furniture/feet region: '+clip['id'])
    return [left+cols.min()*width/w, top+rows.min()*height/h,
            left+(cols.max()+1)*width/w, top+(rows.max()+1)*height/h]


def build():
    source = json.loads(SOURCE.read_text(encoding='utf-8'))
    clips=[]
    for clip in source['clips']:
        images=[Image.open(SOURCE.parent/a['file']).convert('RGBA') for a in clip['atlases']]
        try:
            fixed_bounds=[measure_static_bounds(clip,f,images) for f in clip['frames']] if clip['id']=='dance' else []
            eyes=[]; inferred=[]
            for index,frame in enumerate(clip['frames']):
                try:
                    eyes.append(measure_eyes(frame,images[frame['atlas_index']],clip['id']))
                except ValueError:
                    eyes.append(None);inferred.append(index)
            if eyes[0] is None: raise ValueError('The fixed plate needs two measurable eyes: '+clip['id'])
            for index in inferred:
                candidates=[i for i,box in enumerate(eyes) if box is not None and i//16==index//16 and i not in inferred]
                if not candidates: raise ValueError('No reliable local eye registration: '+clip['id'])
                nearest=min(candidates,key=lambda i:abs(i-index))
                eyes[index]=eyes[nearest]
        finally:
            for image in images: image.close()
        reference_centers=np.array([[(b[0]+b[2])/2,(b[1]+b[3])/2] for b in eyes[0]])
        ref_distance=reference_centers[1,0]-reference_centers[0,0]
        ref_center=reference_centers.mean(axis=0)
        registrations=[]
        for index,boxes in enumerate(eyes):
            if index == 0: registrations.append([1.,0.,0.]);continue
            centers=np.array([[(b[0]+b[2])/2,(b[1]+b[3])/2] for b in boxes])
            scale=float(np.clip(ref_distance/(centers[1,0]-centers[0,0]),.85,1.15))
            center=centers.mean(axis=0)
            offset_x=float(ref_center[0]-scale*center[0])
            offset_y=float(ref_center[1]-scale*center[1])
            registrations.append([round(scale,7),round(offset_x,5),round(offset_y,5)])
        raw_registrations=list(registrations)
        for index in range(1,48):
            page_start=(index//16)*16
            samples=raw_registrations[max(page_start,index-1):min(page_start+16,index+2)]
            registrations[index]=[round(float(v),7) for v in np.median(np.asarray(samples),axis=0)]
        if clip['id']=='dance':
            reference=np.asarray(fixed_bounds[0])
            for page in range(3):
                box=np.median(np.asarray(fixed_bounds[page*16:(page+1)*16]),axis=0)
                s=float(np.clip((reference[2]-reference[0])/(box[2]-box[0]),.88,1.12))
                registration=[s,float((reference[0]+reference[2]-s*(box[0]+box[2]))/2),float(reference[3]-s*box[3])]
                if page==0: registration=[1.,0.,0.]
                for index in range(page*16,(page+1)*16): registrations[index]=registration
        profile=dict(PROFILES[clip['id']])
        eye_regions=[]
        for box in eyes[0]:
            padding=14.0
            eye_regions.append([(box[0]-padding)/1122,(box[1]-padding-244)/1122,
                (box[2]-box[0]+2*padding)/1122,(box[3]-box[1]+2*padding)/1122])
        profile['regions']=eye_regions+profile['regions'][1:]
        clips.append(dict(id=clip['id'],label=clip['label'],profile=profile,
            registrations=registrations,eye_measurements=eyes,registration_inferred_frames=inferred,
            base_frame=0,frames=clip['frames'],
            atlases=clip['atlases'],cycle_ms=clip['cycle_ms']))
    data=dict(version=3,source_manifest='assets/scenes/chibi_pixel_daily_v2/manifest.json',
              source_manifest_sha256=hashlib.sha256(SOURCE.read_bytes()).hexdigest(),
              canvas=[1122,1402],viewport=[0,244,1122,1122],clips=clips,
              pixel_processing='None. Fixed-plate and local-region composition at render time.',
              playback='Persists until stopped; long quiet intervals, short gestures, local blinks.')
    OUT.mkdir(parents=True,exist_ok=True)
    (OUT/'presentation.json').write_text(json.dumps(data,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    lines=['#pragma once','','// Generated by scripts/prepare-chibi-companion-scenes.py. PNG bytes are unchanged.',
           '#include "character/CharacterAnimationClip.h"','#include <array>','#include <cstddef>','',
           'struct ChibiSceneRectangle final { float x, y, width, height; };',
           'struct ChibiSceneRegistration final { float scale, offsetX, offsetY; };',
           'struct ChibiScenePresentation final', '{',
           '    std::array<unsigned int, 4> quietMs;',
           '    std::array<std::size_t, 3> blinkFrames;',
           '    bool blinks;',
           '    std::array<ChibiSceneRectangle, 6> regions;',
           '    std::size_t regionCount;',
           '    std::array<ChibiSceneRegistration, 48> registrations;', '};','',
           '[[nodiscard]] inline const ChibiScenePresentation* GetChibiScenePresentation(',
           '    CharacterAnimationKind kind) noexcept','{']
    for clip in clips:
        profile=clip['profile']; regions=profile['regions']+[[0,0,0,0]]*(6-len(profile['regions']))
        kind='Scene'+clip['id'].title()
        lines += [f'    if (kind == CharacterAnimationKind::{kind})','    {',
                  '        static constexpr ChibiScenePresentation profile{',
                  '            {{'+', '.join(map(str,profile['delays']))+'}},',
                  '            {{'+', '.join(map(str,profile['blink'] or [0,0,0]))+'}},',
                  '            '+str(bool(profile['blink'])).lower()+',',
                  '            {{'+', '.join('{'+', '.join(f'{v:.7f}f' for v in r)+'}' for r in regions)+'}},',
                  f'            {len(profile["regions"])},',
                  '            {{'+', '.join('{'+', '.join(f'{v:.7f}f' for v in r)+'}' for r in clip['registrations'])+'}}',
                  '        };','        return &profile;','    }']
    lines+=['    return nullptr;','}','']
    HEADER.write_text('\n'.join(lines),encoding='utf-8')
    preview_data=json.loads(json.dumps(data))
    for clip in preview_data['clips']:
        for atlas in clip['atlases']:
            atlas['url']='../../../../assets/scenes/chibi_pixel_daily_v2/'+atlas['file']
    template=(ROOT/'scripts/chibi-companion-preview.html').read_text(encoding='utf-8')
    player=(ROOT/'scripts/chibi-companion-player.js').read_text(encoding='utf-8')
    html=template.replace('__PACK_DATA__',json.dumps(preview_data,ensure_ascii=False).replace('<','\\u003c')).replace('__PLAYER_CODE__',player)
    (OUT/'preview').mkdir(exist_ok=True)
    (OUT/'preview/index.html').write_text(html,encoding='utf-8')
    print(json.dumps({'scenes':len(clips),'new_pngs':0,'output':str(OUT),'eyes':{c['id']:c['eye_measurements'][0] for c in clips}},ensure_ascii=False))
    return data


if __name__ == '__main__':
    build()
