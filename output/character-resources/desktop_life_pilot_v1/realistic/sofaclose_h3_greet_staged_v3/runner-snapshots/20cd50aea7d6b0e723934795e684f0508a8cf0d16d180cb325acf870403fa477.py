"""Run existing native Comfy H3 classes in four isolated, resumable processes."""
from __future__ import annotations
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import urllib.request
import uuid

ROOT=Path(__file__).resolve().parents[1]
COMFY=Path('C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI')
OUT=ROOT/'output/character-resources/desktop_life_pilot_v1/realistic'
STAGES=('keyframe','conditioning','sampling','decoding')

def read(path):return json.loads(path.read_text(encoding='utf-8'))
def sha(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda:stream.read(4*1024*1024),b''):result.update(chunk)
    return result.hexdigest()
def write(path,value):
    temporary=path.with_suffix(path.suffix+'.tmp')
    temporary.write_text(json.dumps(value,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    temporary.replace(path)
def inside(path,parent):
    path=Path(path).resolve()
    if not path.is_relative_to(parent.resolve()):raise ValueError('Path outside expected workspace output')
    return path
def server(route):
    with urllib.request.urlopen('http://127.0.0.1:8190'+route,timeout=3) as response:return json.load(response)

def prepare(args):
    import re
    if not re.fullmatch(r'[a-z0-9_]+',args.name):raise ValueError('Use a simple versioned candidate name')
    target=OUT/args.name
    if target.exists():raise ValueError('Run already exists; use run to resume or choose a new name')
    workflow=inside(args.workflow,ROOT);image=inside(args.image,ROOT)
    graph=read(workflow);completion=read(ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-completion.json')
    if completion['status']!='all_five_verified_and_discoverable':raise ValueError('H3 bundle is not verified')
    target.mkdir(parents=True)
    shutil.copyfile(workflow,target/'workflow-reference.api.json')
    shutil.copyfile(image,target/'first-frame.png')
    config={'schema_version':1,'run_id':str(uuid.uuid4()),'name':args.name,'generator':'Local ComfyUI native libraries through project-owned stage-isolated runner','status':'prepared','created_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'source_image':str(image),'source_image_sha256':sha(image),'workflow_sha256':sha(workflow),'model_completion_sha256':sha(ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-completion.json'),'model_revision':completion['revision'],'models':completion['files'],'parameters':graph['6']['inputs'],'seed':graph['10']['inputs']['noise_seed'],'steps':graph['9']['inputs']['steps'],'sampler':graph['8']['inputs']['sampler_name'],'scheduler':graph['9']['inputs']['scheduler'],'attention':graph['16']['inputs']['attention'],'stages':{},'process_flags':['--cache-none','--reserve-vram','8','--disable-pinned-memory','--disable-async-offload','--preview-method','none'],'execution_contract':['Only video VAE encodes the image, then process exits','Only CLIP encodes prompt/reference image, then process exits','Only diffusion UNet loads during sampling, then process exits','Only VAEs load during AV decoding'],'comfy_prompt_id':None,'comfy_history':None}
    write(target/'run.json',config)
    print(target,flush=True)

def bootstrap(config):
    sys.path.insert(0,str(COMFY))
    import comfy.options
    comfy.options.enable_args_parsing()
    sys.argv=[sys.argv[0],*config['process_flags']]
    import torch
    import folder_paths
    import comfy.sd
    import comfy.utils
    import nodes
    for category in ('diffusion_models','text_encoders','vae','loras','embeddings'):
        folder_paths.add_model_folder_path(category,str(Path('C:/AI/ComfyUI-Shared/models')/category))
    return torch,nodes

def save_tree(value,base,torch):
    from safetensors.torch import save_file
    tensors={}
    def encode(item):
        if isinstance(item,torch.Tensor):
            key=f'tensor_{len(tensors):05d}'
            tensors[key]=item.detach().to('cpu').contiguous().clone()
            return {'type':'tensor','key':key}
        if getattr(item,'is_nested',False) and hasattr(item,'tensors'):
            return {'type':'comfy_nested_tensor','items':[encode(v) for v in item.tensors]}
        if isinstance(item,dict):return {'type':'dict','items':{str(k):encode(v) for k,v in item.items()}}
        if isinstance(item,(list,tuple)):return {'type':'tuple' if isinstance(item,tuple) else 'list','items':[encode(v) for v in item]}
        if item is None or isinstance(item,(str,bool,int,float)):return {'type':'scalar','value':item}
        raise TypeError('Unsupported native output metadata type: '+type(item).__name__)
    tree=encode(value)
    tensor_path=base.with_suffix('.safetensors');tree_path=base.with_suffix('.tree.json')
    if tensor_path.exists() or tree_path.exists():raise ValueError('Stage output already exists; inspect or resume, never overwrite')
    temporary=tensor_path.with_suffix('.safetensors.partial')
    save_file(tensors,str(temporary));temporary.rename(tensor_path)
    write(tree_path,tree)
    return [tensor_path,tree_path]

def load_tree(base,torch):
    from safetensors.torch import load_file
    from comfy.nested_tensor import NestedTensor
    tensors=load_file(str(base.with_suffix('.safetensors')),device='cpu')
    def decode(item):
        kind=item['type']
        if kind=='tensor':return tensors[item['key']]
        if kind=='comfy_nested_tensor':return NestedTensor([decode(v) for v in item['items']])
        if kind=='dict':return {k:decode(v) for k,v in item['items'].items()}
        if kind=='list':return [decode(v) for v in item['items']]
        if kind=='tuple':return tuple(decode(v) for v in item['items'])
        if kind=='scalar':return item['value']
        raise ValueError('Unrecognized self-produced tensor tree node')
    return decode(read(base.with_suffix('.tree.json')))

def worker(args):
    import threading
    directory=inside(args.directory,OUT);config=read(directory/'run.json')
    stage_dir=directory/'stages'/args.stage;stage_dir.mkdir(parents=True,exist_ok=True)
    if sha(directory/'first-frame.png')!=config['source_image_sha256']:raise ValueError('First-frame bytes changed')
    torch,nodes=bootstrap(config)
    import comfy.sd,comfy.utils,comfy.model_management
    from comfy_extras.nodes_minimax_h3 import _resize,_empty_av_latent
    import numpy as np
    from PIL import Image,ImageOps
    start=time.monotonic();lock=threading.Lock();stop=threading.Event()
    state={'stage':args.stage,'pid':os.getpid(),'status':'running','actual_process_flags':sys.argv[1:],'samples':[],'progress':None}
    def record():
        while not stop.is_set():
            try:
                free,total=torch.cuda.mem_get_info()
                with lock:
                    state['elapsed_seconds']=round(time.monotonic()-start,3)
                    state['samples'].append({'seconds':state['elapsed_seconds'],'device_free_bytes':free,'device_total_bytes':total,'torch_reserved_bytes':torch.cuda.memory_reserved(),'torch_allocated_bytes':torch.cuda.memory_allocated()})
                    write(stage_dir/'worker-metrics.json',state)
            except Exception as e:
                with lock:state['metric_error']=str(e)
            stop.wait(1)
    monitor=threading.Thread(target=record,daemon=True);monitor.start()
    def progress(value,total,preview=None):
        with lock:state['progress']={'value':value,'total':total};write(stage_dir/'worker-metrics.json',state)
        if value==1 or value==total or value%5==0:print(f'{args.stage} progress {value}/{total}',flush=True)
    comfy.utils.set_progress_bar_global_hook(progress)
    p=config['parameters']; width,height,length=p['width'],p['height'],p['length']
    def image():
        pixels=np.asarray(ImageOps.exif_transpose(Image.open(directory/'first-frame.png')).convert('RGB'),dtype=np.float32)/255.0
        return _resize(torch.from_numpy(pixels).unsqueeze(0),width,height,'disabled')
    try:
        with torch.inference_mode():
            if args.stage=='keyframe':
                vae=nodes.VAELoader().load_vae('minimax_h3_video_vae_fp16.safetensors')[0]
                keyframe=vae.encode(image())
                latent,count=_empty_av_latent(width,height,length)
                artifacts=save_tree({'keyframe':keyframe,'initial_latent':latent,'frame_count':count},stage_dir/'output',torch)
            elif args.stage=='conditioning':
                device=torch.device('cuda')
                clip=comfy.sd.load_clip(ckpt_paths=['C:/AI/ComfyUI-Shared/models/text_encoders/qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors'],clip_type=comfy.sd.CLIPType.MINIMAX,model_options={'initial_device':device,'load_device':device,'offload_device':torch.device('cpu')})
                tokens=clip.tokenize(p['prompt'],images=[image()])
                cond=clip.encode_from_tokens_scheduled(tokens)
                artifacts=save_tree(cond,stage_dir/'output',torch)
            elif args.stage=='sampling':
                import node_helpers
                from comfy_extras.nodes_custom_sampler import BasicGuider,BasicScheduler,KSamplerSelect,RandomNoise,SamplerCustomAdvanced
                from comfy_extras.nodes_model_advanced import ModelAttentionBackend
                key=load_tree(directory/'stages/keyframe/output',torch)
                cond=load_tree(directory/'stages/conditioning/output',torch)
                cond=node_helpers.conditioning_set_values(cond,{'minimax_keyframes':[{'resolved_frame_index':0,'latent':key['keyframe']}],'minimax_frame_count':key['frame_count']})
                model=nodes.UNETLoader().load_unet('minimax_h3_fl2va_pruned_int8_convrot.safetensors','default')[0]
                model=ModelAttentionBackend().patch(model,config['attention'])[0]
                guider=BasicGuider.execute(model,cond)[0]
                sigmas=BasicScheduler.execute(model,config['scheduler'],config['steps'],1.0)[0]
                sampler=KSamplerSelect.execute(config['sampler'])[0]
                noise=RandomNoise.execute(config['seed'])[0]
                result=SamplerCustomAdvanced.execute(noise,guider,sampler,sigmas,key['initial_latent'])[0]
                artifacts=save_tree(result,stage_dir/'output',torch)
            else:
                from comfy_extras.nodes_audio import VAEDecodeAudio
                from comfy_extras.nodes_video import CreateVideo
                from comfy_api.latest import Types
                samples=load_tree(directory/'stages/sampling/output',torch)
                vae=nodes.VAELoader().load_vae('minimax_h3_video_vae_fp16.safetensors')[0]
                frames=nodes.VAEDecode().decode(vae,samples)[0]
                audio_vae=nodes.VAELoader().load_vae('minimax_h3_audio_vae_fp32.safetensors')[0]
                audio=VAEDecodeAudio.execute(audio_vae,samples)[0]
                video=CreateVideo.execute(frames,24.0,audio=audio,bit_depth=8)[0]
                destination=directory/'sample.mp4'
                if destination.exists():raise ValueError('Video candidate already exists')
                video.save_to(str(destination),format=Types.VideoContainer('mp4'),codec='h264',crf=18.0)
                artifacts=[destination]
        result={'status':'complete','stage':args.stage,'pid':os.getpid(),'elapsed_seconds':round(time.monotonic()-start,3),'artifacts':[{'path':str(path.relative_to(directory)),'sha256':sha(path),'size_bytes':path.stat().st_size} for path in artifacts]}
        write(stage_dir/'worker-result.json',result)
        with lock:state['status']='complete';write(stage_dir/'worker-metrics.json',state)
        print(args.stage+' complete',flush=True)
    except Exception as error:
        with lock:state['status']='failed';state['error']=type(error).__name__+': '+str(error);write(stage_dir/'worker-metrics.json',state)
        raise
    finally:stop.set();monitor.join(timeout=3)

def run(args):
    import psutil
    directory=inside(args.directory,OUT);config_path=directory/'run.json';config=read(config_path)
    if sha(directory/'first-frame.png')!=config['source_image_sha256'] or sha(directory/'workflow-reference.api.json')!=config['workflow_sha256']:
        raise ValueError('Run inputs changed')
    for model in config['models']:
        if Path(model['target']).stat().st_size!=model['size_bytes']:raise ValueError('Model size changed since verification')
    script=Path(__file__).resolve();script_sha=sha(script)
    snapshots=directory/'runner-snapshots';snapshots.mkdir(exist_ok=True)
    snapshot=snapshots/(script_sha+'.py')
    if not snapshot.exists():shutil.copyfile(script,snapshot)
    for stage in STAGES:
        previous=config['stages'].get(stage)
        if previous and previous['status']=='complete':
            for artifact in previous['artifacts']:
                path=inside(directory/artifact['path'],directory)
                if sha(path)!=artifact['sha256']:raise ValueError('A completed stage artifact changed')
            print('Resume: verified '+stage+' outputs; stage is not repeated.',flush=True);continue
        queue=server('/queue')
        if queue['queue_running'] or queue['queue_pending']:raise ValueError('Project ComfyUI queue is busy; no process started or interrupted')
        ready=None
        for _ in range(20):
            stats=server('/system_stats');ready={'ram_free_bytes':psutil.virtual_memory().available,'device_free_bytes':stats['devices'][0]['vram_free']}
            if ready['ram_free_bytes']>=4*1024**3 and ready['device_free_bytes']>=32*1024**3:break
            time.sleep(1)
        else:raise RuntimeError('Prior stage memory has not been released; next stage was not started')
        stage_dir=directory/'stages'/stage;stage_dir.mkdir(parents=True,exist_ok=True)
        attempt=len(list(stage_dir.glob('attempt-*.log')))+1;log_path=stage_dir/f'attempt-{attempt}.log'
        command=[sys.executable,'-B',str(script),'worker','--directory',str(directory),'--stage',stage]
        config['status']='running';config['stages'][stage]={'status':'running','attempt':attempt,'runner_sha256':script_sha,'command':command,'ready_memory':ready,'memory_samples':[]}
        entry=config['stages'][stage];write(config_path,config)
        with log_path.open('wb') as log:
            process=subprocess.Popen(command,stdout=log,stderr=subprocess.STDOUT,cwd=str(ROOT),creationflags=subprocess.CREATE_NO_WINDOW)
            entry['pid']=process.pid;write(config_path,config)
            print(f'Started isolated {stage} PID {process.pid}; RAM {ready["ram_free_bytes"]/1024**3:.2f} GiB, device free {ready["device_free_bytes"]/1024**3:.2f} GiB',flush=True)
            started=time.monotonic();last_save=0
            while process.poll() is None:
                memory=psutil.virtual_memory();sample={'seconds':round(time.monotonic()-started,3),'ram_free_bytes':memory.available}
                try:sample['worker_rss_bytes']=psutil.Process(process.pid).memory_info().rss
                except psutil.Error:pass
                metrics_file=stage_dir/'worker-metrics.json'
                if metrics_file.exists():
                    try:
                        worker_metrics=read(metrics_file)
                        if worker_metrics.get('pid')==process.pid and worker_metrics.get('samples'):
                            sample['device_free_bytes']=worker_metrics['samples'][-1]['device_free_bytes']
                            entry['progress']=worker_metrics.get('progress')
                    except (OSError,ValueError):pass
                entry['memory_samples'].append(sample)
                unsafe=memory.available<args.ram_floor_gib*1024**3 or sample.get('device_free_bytes',10**15)<args.gpu_floor_gib*1024**3
                if unsafe:
                    entry['hard_guard']={'reason':'Memory below configured floor','sample':sample,'ram_floor_gib':args.ram_floor_gib,'gpu_floor_gib':args.gpu_floor_gib,'terminated_only_pid':process.pid}
                    process.terminate();process.wait(timeout=15)
                    print('Hard memory guard terminated only stage PID '+str(process.pid),flush=True);break
                if time.monotonic()-last_save>=2:write(config_path,config);last_save=time.monotonic()
                time.sleep(.5)
        entry['exit_code']=process.returncode;entry['elapsed_seconds']=round(time.monotonic()-started,3)
        if process.returncode!=0:
            entry['status']='failed';config['status']='failed';write(config_path,config)
            raise RuntimeError(stage+' worker failed; completed earlier stages preserved for resume')
        result=read(stage_dir/'worker-result.json')
        for artifact in result['artifacts']:
            if sha(inside(directory/artifact['path'],directory))!=artifact['sha256']:raise ValueError('Worker output hash did not match')
        entry.update(status='complete',artifacts=result['artifacts']);write(config_path,config)
        print('Verified '+stage+' artifacts; worker has exited.',flush=True)
    config['status']='complete';config['video_sha256']=sha(directory/'sample.mp4');write(config_path,config)
    print('All isolated stages complete: '+str(directory/'sample.mp4'),flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='mode',required=True)
    p=sub.add_parser('prepare');p.add_argument('--name',required=True);p.add_argument('--workflow',type=Path,required=True);p.add_argument('--image',type=Path,required=True)
    p=sub.add_parser('run');p.add_argument('--directory',type=Path,required=True);p.add_argument('--ram-floor-gib',type=float,default=2);p.add_argument('--gpu-floor-gib',type=float,default=2)
    p=sub.add_parser('worker');p.add_argument('--directory',type=Path,required=True);p.add_argument('--stage',choices=STAGES,required=True)
    args=parser.parse_args()
    {'prepare':prepare,'run':run,'worker':worker}[args.mode](args)
