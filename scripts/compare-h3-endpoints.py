"""Measure actual H3 frame boundaries; reports measurements, never approves a clip."""
import argparse
import hashlib
import json
from pathlib import Path

import av
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def clip_ends(path):
    path = path.resolve()
    if not path.is_relative_to(ROOT / 'output') or not path.is_file():
        raise ValueError('Use an actual project output video')
    first = last = None
    count = 0
    with av.open(str(path)) as source:
        if len(source.streams.video) != 1: raise ValueError('Expected one video stream')
        for frame in source.decode(video=0):
            if count >= 24 * 15: raise ValueError('Video exceeds the bounded action scope')
            last = frame.to_image().convert('RGB')
            if first is None: first = last
            count += 1
    if first is None: raise ValueError('Video has no decoded frames')
    return first, last, count


def metrics(before, after):
    if before.size != after.size: raise ValueError('Do not silently resize boundary frames')
    a, b = np.asarray(before, dtype=np.float32), np.asarray(after, dtype=np.float32)
    difference = np.abs(b-a)
    width, height = before.size
    boxes = {'whole_frame': (0,0,width,height),
             'static_left_wall': (round(width*.04),round(height*.07),round(width*.4),round(height*.46)),
             'static_left_sofa': (round(width*.08),round(height*.59),round(width*.46),round(height*.95)),
             'right_person_region': (round(width*.51),0,round(width*.90),height),
             'upper_person_region': (round(width*.51),0,round(width*.90),round(height*.50)),
             'lower_person_region': (round(width*.54),round(height*.73),round(width*.87),height)}
    result = {}
    for name,(x0,y0,x1,y1) in boxes.items():
        delta = difference[y0:y1,x0:x1]
        signed = b[y0:y1,x0:x1]-a[y0:y1,x0:x1]
        result[name] = {'box': [x0,y0,x1,y1], 'mean_abs_rgb_255': float(delta.mean()),
                        'p95_abs_rgb_255': float(np.percentile(delta,95)), 'max_abs_rgb_255': float(delta.max()),
                        'mean_signed_rgb_255': signed.mean(axis=(0,1)).tolist(),
                        'max_row_mean_abs_rgb_255': float(delta.mean(axis=(1,2)).max()),
                        'max_column_mean_abs_rgb_255': float(delta.mean(axis=(0,2)).max())}
    return result


def sheet(output, name, before, after, before_label, after_label):
    width = 512
    height = round(width*before.height/before.width)
    result = Image.new('RGB', (3*width+40,height+60), '#eee8df')
    draw = ImageDraw.Draw(result)
    font = ImageFont.truetype('C:/Windows/Fonts/segoeui.ttf', 15)
    delta = np.abs(np.asarray(after,dtype=np.int16)-np.asarray(before,dtype=np.int16))
    amplified = Image.fromarray(np.clip(delta*4,0,255).astype(np.uint8))
    for index,(image,label) in enumerate(((before,before_label),(after,after_label),(amplified,'Absolute RGB difference x4'))):
        x = 10+index*(width+10)
        draw.text((x,9),label,fill='#463c32',font=font)
        result.paste(image.resize((width,height),Image.Resampling.LANCZOS),(x,36))
    target = output / (name+'.png')
    result.save(target)
    return target.name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video',type=Path)
    parser.add_argument('--previous-video',type=Path)
    args = parser.parse_args()
    video = args.video.resolve()
    first,last,frames = clip_ends(video)
    directory = video.parent
    output = directory / 'qa'
    output.mkdir(exist_ok=True)
    comparisons = {}
    images = []
    reference_hashes = {}
    for filename, actual, label in (('first-frame.png',first,'decoded-first'),('last-frame.png',last,'decoded-last')):
        path = directory / filename
        if path.exists():
            with Image.open(path) as image: reference = image.convert('RGB')
            key = filename.removesuffix('.png')+'-reference_vs_'+label
            comparisons[key] = metrics(reference,actual)
            reference_hashes[filename] = sha(path)
            images.append(sheet(output,key,reference,actual,'Input '+filename,label))
    comparisons['decoded-last_vs_decoded-first'] = metrics(last,first)
    images.append(sheet(output,'decoded-last_vs_decoded-first',last,first,'Current last frame','Current first frame'))
    previous = args.previous_video
    plan_path = directory / 'action-plan.json'
    receipt = None
    if plan_path.exists():
        receipt = json.loads(plan_path.read_text(encoding='utf-8')).get('source_video_endpoint')
        if receipt:
            planned = Path(receipt['source_video']).resolve()
            if previous is not None and previous.resolve() != planned:
                raise ValueError('Previous video differs from the preparation receipt')
            previous = planned
    previous_record = None
    if previous is not None:
        previous = previous.resolve()
        digest = sha(previous)
        if receipt and digest != receipt['source_video_sha256']:
            raise ValueError('Previous video changed after preparation')
        _,previous_last,previous_frames = clip_ends(previous)
        comparisons['previous-last_vs_current-first'] = metrics(previous_last,first)
        images.append(sheet(output,'previous-last_vs_current-first',previous_last,first,'Previous actual last frame','Current actual first frame'))
        previous_record = {'video':str(previous),'sha256':digest,'last_frame_index':previous_frames-1}
    report = {'video':str(video),'video_sha256':sha(video),'frames':frames,
              'reference_image_sha256':reference_hashes,'previous_clip':previous_record,
              'comparisons':comparisons,'contact_sheets':images,
              'status':'measurements_only_visual_review_required',
              'limits':'RGB difference measures texture/pose mismatch and compression changes together. It does not prove perceptual continuity or seamlessness; every boundary still needs visual review. Region names are fixed canvas regions, not detected anatomy.'}
    (output/'boundary-comparison.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'video_sha256':report['video_sha256'],'frames':frames,
                      'whole_frame_mae':{key:value['whole_frame']['mean_abs_rgb_255'] for key,value in comparisons.items()},
                      'report':str(output/'boundary-comparison.json')}))


if __name__ == '__main__':
    main()
