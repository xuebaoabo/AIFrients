"""Measure original generated PNGs without changing image bytes."""
import argparse, hashlib, importlib.util, json
from pathlib import Path
from PIL import Image
ROOT = Path(__file__).resolve().parents[3]
PACKS = ['moon_pajamas_pixel_detailed_v1','moon_pajamas_pixel_simple_v1','forest_garden_pixel_detailed_v1','forest_garden_pixel_simple_v1']
spec = importlib.util.spec_from_file_location('common', ROOT/'scripts/package-cafe-pixel-assets.py')
common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(common)
parser=argparse.ArgumentParser()
parser.add_argument('pack', choices=PACKS)
parser.add_argument('--ready', action='store_true')
args=parser.parse_args()
base=ROOT/'output/character-resources'/args.pack
style='detailed' if 'detailed' in args.pack else 'simple'
approval=json.loads((ROOT/'output/character-resources/pixel_user_approved_20260923/approval.json').read_text(encoding='utf-8-sig'))['files'][style]
selection=dict(appearance_id=args.pack,anchor=[512,1480],head_region=[340,160,680,455] if style=='detailed' else [295,240,735,620],approved_master=dict(source=approval['saved'],sha256=approval['sha256']),expressions={},walks={},ready_for_packaging=False)
records=[]
problems=[]
def cuts(image):
    a=image.getchannel('A').point(lambda v:255 if v>=32 else 0)
    w,h=image.size
    choices=[y for y in range(h//2-h//8,h//2+h//8) if a.crop((0,y,w,y+1)).getbbox() is None]
    if not choices: raise ValueError('No transparent row separation')
    mid=min(choices,key=lambda y:abs(y-h/2))
    regions=[]
    for top,bottom in [(0,mid),(mid,h)]:
        xs=[0]
        for k in [1,2,3]:
            target=round(w*k/4)
            choices=[x for x in range(target-w//16,target+w//16) if a.crop((x,top,x+1,bottom)).getbbox() is None]
            if not choices: raise ValueError('No transparent column separation')
            xs.append(min(choices,key=lambda x:abs(x-target)))
        xs.append(w)
        regions.extend([[xs[k],top,xs[k+1]-xs[k],bottom-top] for k in range(4)])
    return regions
for kind,names in [('expressions',common.EXPRESSIONS),('walks',common.DIRECTIONS)]:
    for name in names:
        directory='walk_'+name if kind=='walks' else name
        filename='walk-'+name+'-v2.png' if kind=='walks' else name+'-v2.png'
        image_path=base/'source'/directory/filename
        prompt_path=image_path.parent/'prompt-v2.txt'
        replacement=image_path.with_name(image_path.name.replace('-v2.png','-v3.png'))
        if replacement.exists():
            image_path=replacement
            prompt_path=image_path.parent/'prompt-v3.txt'
        if not image_path.exists(): continue
        entry=dict(source=image_path.relative_to(base).as_posix(),prompt=prompt_path.relative_to(base).as_posix())
        try:
            if not prompt_path.exists(): raise ValueError('Missing prompt')
            try: info=common.image_info(image_path,atlas=kind=='walks')
            except ValueError:
                if kind!='walks': raise
                spec2=importlib.util.spec_from_file_location('gutter_inspector', ROOT/'scripts/inspect-pixel-atlas.py')
                inspector=importlib.util.module_from_spec(spec2)
                spec2.loader.exec_module(inspector)
                entry['frame_regions']=inspector.inspect(image_path)['frame_regions']
                info=common.image_info(image_path,atlas=True,regions=entry['frame_regions'])
            records.append(dict(kind=kind,id=name,**info))
        except Exception as e: problems.append(dict(kind=kind,id=name,error=str(e)))
        selection[kind][name]=entry
complete=len(selection['expressions'])==11 and len(selection['walks'])==8 and not problems
if args.ready and not complete: raise ValueError('Cannot mark incomplete/unvalidated pack ready: '+str(problems))
selection['ready_for_packaging']=bool(args.ready and complete)
(base/'selection.json').write_text(json.dumps(selection,indent=2)+'\n',encoding='utf-8')
report=dict(pack=args.pack,complete=complete,original_png_bytes_modified=False,expressions=len(selection['expressions']),walks=len(selection['walks']),problems=problems,assets=records)
(base/'asset-audit.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print(json.dumps({k:v for k,v in report.items() if k!='assets'}))



