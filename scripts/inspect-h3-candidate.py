"""Inspect actual H3 close-up media frames, audio and stable left-wall exposure."""
import argparse
import hashlib
import json
from pathlib import Path
import av
import numpy as np
from PIL import Image,ImageDraw,ImageFont

def inspect(video):
    frames=[];times=[]
    with av.open(str(video)) as source:
        stream=source.streams.video[0];fps=float(stream.average_rate);codec=stream.codec_context.name
        width,height=stream.width,stream.height
        audio=[{'codec':s.codec_context.name,'sample_rate':s.codec_context.sample_rate,'channels':len(s.codec_context.layout.channels)} for s in source.streams.audio]
        for frame in source.decode(video=0):frames.append(frame.to_image().convert('RGB'));times.append(float(frame.time or 0))
    output=video.parent/'qa';output.mkdir(exist_ok=True)
    frames[0].save(output/'first-frame.png');frames[-1].save(output/'last-frame.png')
    selected=[round(i*(len(frames)-1)/11) for i in range(12)]
    font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',16)
    for name,box,tile_width in [('overview',(0,0,width,height),512),('face',(int(width*.55),int(height*.03),int(width*.82),int(height*.48)),280),('hands',(int(width*.48),int(height*.54),int(width*.91),height),384)]:
        tile_height=round(tile_width*(box[3]-box[1])/(box[2]-box[0]))
        board=Image.new('RGB',(3*(tile_width+12)+12,44+4*(tile_height+32)),'#eee8df');draw=ImageDraw.Draw(board)
        draw.text((12,12),f'H3 actual frames / {name} / {width}x{height} / {len(frames)} frames',font=font,fill='#463c32')
        for cell,index in enumerate(selected):
            x=12+cell%3*(tile_width+12);y=44+cell//3*(tile_height+32)
            board.paste(frames[index].crop(box).resize((tile_width,tile_height),Image.Resampling.LANCZOS),(x,y))
            draw.text((x,y+tile_height+3),f'frame {index:03d} / {times[index]:.3f}s',font=font,fill='#463c32')
        board.save(output/(name+'.png'))
    # Keep every decoded face crop available for inspection in chronological
    # sheets; a 12-frame overview alone can miss transient facial artifacts.
    face_box=(int(width*.55),int(height*.03),int(width*.82),int(height*.48))
    face_tile=240
    face_height=round(face_tile*(face_box[3]-face_box[1])/(face_box[2]-face_box[0]))
    all_face_sheets=[];all_scene_sheets=[];all_hand_sheets=[]
    for first_index in range(0,len(frames),24):
        indices=range(first_index,min(first_index+24,len(frames)))
        rows=(len(indices)+3)//4
        board=Image.new('RGB',(4*(face_tile+10)+10,38+rows*(face_height+27)),'#eee8df')
        draw=ImageDraw.Draw(board)
        draw.text((10,10),f'Every actual face frame {first_index}..{indices.stop-1}',font=font,fill='#463c32')
        for cell,index in enumerate(indices):
            x=10+cell%4*(face_tile+10);y=38+cell//4*(face_height+27)
            board.paste(frames[index].crop(face_box).resize((face_tile,face_height),Image.Resampling.LANCZOS),(x,y))
            draw.text((x,y+face_height+2),f'{index:03d} / {times[index]:.3f}s',font=font,fill='#463c32')
        name=f'all-face-{first_index:03d}-{indices.stop-1:03d}.png'
        board.save(output/name);all_face_sheets.append(name)
        scene_width=320;scene_height=round(scene_width*height/width)
        scene_board=Image.new('RGB',(4*(scene_width+10)+10,38+rows*(scene_height+27)),'#eee8df')
        scene_draw=ImageDraw.Draw(scene_board)
        scene_draw.text((10,10),f'Every actual scene frame {first_index}..{indices.stop-1}',font=font,fill='#463c32')
        for cell,index in enumerate(indices):
            x=10+cell%4*(scene_width+10);y=38+cell//4*(scene_height+27)
            scene_board.paste(frames[index].resize((scene_width,scene_height),Image.Resampling.LANCZOS),(x,y))
            scene_draw.text((x,y+scene_height+2),f'{index:03d} / {times[index]:.3f}s',font=font,fill='#463c32')
        name=f'all-scene-{first_index:03d}-{indices.stop-1:03d}.png'
        scene_board.save(output/name);all_scene_sheets.append(name)
        hand_box=(int(width*.48),int(height*.43),int(width*.94),height)
        hand_width=320;hand_height=round(hand_width*(hand_box[3]-hand_box[1])/(hand_box[2]-hand_box[0]))
        hand_board=Image.new('RGB',(4*(hand_width+10)+10,38+rows*(hand_height+27)),'#eee8df')
        hand_draw=ImageDraw.Draw(hand_board)
        hand_draw.text((10,10),f'Every lower-body/hand region {first_index}..{indices.stop-1}',font=font,fill='#463c32')
        for cell,index in enumerate(indices):
            x=10+cell%4*(hand_width+10);y=38+cell//4*(hand_height+27)
            hand_board.paste(frames[index].crop(hand_box).resize((hand_width,hand_height),Image.Resampling.LANCZOS),(x,y))
            hand_draw.text((x,y+hand_height+2),f'{index:03d} / {times[index]:.3f}s',font=font,fill='#463c32')
        name=f'all-hands-{first_index:03d}-{indices.stop-1:03d}.png'
        hand_board.save(output/name);all_hand_sheets.append(name)
    box=(int(width*.05),int(height*.08),int(width*.4),int(height*.45))
    wall=np.array([np.asarray(frame.crop(box),dtype=np.float32).mean(axis=(0,1)) for frame in frames])
    diffs=np.diff(wall,axis=0)
    frame_steps=[]
    previous=np.asarray(frames[0],dtype=np.int16)
    for frame in frames[1:]:
        current=np.asarray(frame,dtype=np.int16)
        frame_steps.append(float(np.abs(current-previous).mean()));previous=current
    audio_measurements=None
    if audio:
        chunks=[];native_chunks=[]
        with av.open(str(video)) as source:
            resampler=av.AudioResampler(format='fltp',layout='mono',rate=32000)
            native_resampler=av.AudioResampler(format='fltp',layout=source.streams.audio[0].codec_context.layout,rate=32000)
            for frame in source.decode(audio=0):
                native_chunks.extend(out.to_ndarray() for out in native_resampler.resample(frame))
                chunks.extend(out.to_ndarray().reshape(-1) for out in resampler.resample(frame))
            chunks.extend(out.to_ndarray().reshape(-1) for out in resampler.resample(None))
            native_chunks.extend(out.to_ndarray() for out in native_resampler.resample(None))
        pcm=np.concatenate(chunks)
        native_pcm=np.concatenate(native_chunks,axis=1)
        rms=np.array([np.sqrt(np.mean(pcm[i:i+320]**2)) for i in range(0,len(pcm),320)])
        threshold=max(.005,float(rms.max())*.1)
        active=np.flatnonzero(rms>=threshold)
        audio_measurements={'decoded_seconds':len(pcm)/32000,'av_duration_difference_seconds':len(pcm)/32000-len(frames)/fps,
                            'all_samples_finite':bool(np.isfinite(native_pcm).all()),
                            'source_channel_peak_abs':np.abs(native_pcm).max(axis=1).tolist(),
                            'source_channel_samples_at_or_above_full_scale':np.count_nonzero(np.abs(native_pcm)>=1,axis=1).tolist(),
                            'mono_analysis_peak_abs':float(np.abs(pcm).max()),
                            'mono_analysis_samples_at_or_above_full_scale':int(np.count_nonzero(np.abs(pcm)>=1)),
                            'activity_threshold_rms':threshold,'activity_window_seconds':.01,
                            'first_active_window_seconds':float(active[0]/100) if len(active) else None,
                            'last_active_window_end_seconds':float((active[-1]+1)/100) if len(active) else None,
                            'limits':'Mono analysis uses FFmpeg equal-power downmix and may exceed individual channel amplitude. Only source_channel_* describes original per-channel full-scale headroom. Signal activity is not speech segmentation, voice quality or lip-sync validation.'}
    report={'video':str(video),'sha256':hashlib.sha256(video.read_bytes()).hexdigest(),'width':width,'height':height,'fps':fps,'codec':codec,'frame_count':len(frames),'duration_seconds':len(frames)/fps,'audio_streams':audio,'audio_measurements':audio_measurements,'strictly_increasing_frame_timestamps':all(a<b for a,b in zip(times,times[1:])), 'max_adjacent_frame_rgb_mean_step':max(frame_steps),'median_adjacent_frame_rgb_mean_step':float(np.median(frame_steps)),'identical_adjacent_frame_pairs':sum(v==0 for v in frame_steps),'stable_wall_box':box,'max_adjacent_wall_rgb_step':float(np.abs(diffs).max()),'wall_boundaries_every24':[{'frame':i,'delta_rgb':diffs[i-1].tolist()} for i in range(24,len(frames),24)],'sampled_frames':selected,'all_face_sheets':all_face_sheets,'all_scene_sheets':all_scene_sheets,'status':'measurements_only_visual_and_speech_review_required'}
    report['all_hand_sheets']=all_hand_sheets
    report['adjacent_frame_rgb_mean_steps']=frame_steps
    report['final_eight_frame_steps']={'mean_rgb_255':float(np.mean(frame_steps[-8:])),
                                     'max_rgb_255':max(frame_steps[-8:]),
                                     'limits':'Whole-frame RGB differences include texture and compression. Inspect actual end poses; low values alone do not establish a completed physical action.'}
    (output/'measurements.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('video',type=Path)
    inspect(parser.parse_args().video.resolve())
