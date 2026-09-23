"""Measure actual installed sofa transition endpoints; metrics do not replace motion QA."""
from pathlib import Path
import json
import av
import numpy as np
from PIL import Image

ROOT=Path(__file__).resolve().parents[1]
SCENE=ROOT / "assets/scenes/realistic_sofa_v1"

def difference(left,right):
    delta=np.abs(left.astype(np.int16)-right.astype(np.int16))
    actor=delta[:,450:820]
    return {"mean_absolute_rgb_difference":float(delta.mean()),"person_region_mean_absolute_rgb_difference":float(actor.mean()),"p99_absolute_channel_difference":float(np.percentile(delta,99)),"max_absolute_channel_difference":int(delta.max())}

def main():
    manifest=json.loads((SCENE/'manifest.json').read_text(encoding='utf-8'))
    endpoints={}
    for clip in manifest['segments']:
        first=last=None
        with av.open(str(SCENE/'clips'/clip['file'])) as source:
            for frame in source.decode(video=0):
                last=frame.to_ndarray(format='rgb24')
                if first is None:
                    first=last
        endpoints[clip['file']]=(first,last)
    report={"status":"measurements_only_visual_review_required","boundaries":[]}
    for a in manifest['segments']:
        for b in manifest['segments']:
            if a['to']==b['from']:
                report['boundaries'].append({"from_clip":a['file'],"to_clip":b['file'],"shared_state":a['to'],**difference(endpoints[a['file']][1],endpoints[b['file']][0])})
    poster=np.asarray(Image.open(SCENE/'poster.png').convert('RGB'))
    report['initial_poster_to_stand']=difference(poster,endpoints['stand_cream.mp4'][0])
    (SCENE/'endpoint-comparison.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report))

if __name__=='__main__':
    main()
