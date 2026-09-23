"""Run existing native Comfy H3 classes in four isolated, resumable processes."""
from __future__ import annotations
import argparse
import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import urllib.request
import urllib.error
import uuid

ROOT=Path(__file__).resolve().parents[1]
if '--workspace-root' in sys.argv:
    ROOT=Path(sys.argv[sys.argv.index('--workspace-root')+1]).resolve()
COMFY=Path('C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI')
OUT=ROOT/'output/character-resources/desktop_life_pilot_v1/realistic'
CARTOON_OUT=ROOT/'output/character-resources/desktop_life_pilot_v1/cartoon'
FAMILY_ROOTS={'realistic':OUT,'cartoon':CARTOON_OUT}
FAMILY_SCENES={'realistic':'realistic_xiaomian_sofa_v3','cartoon':'cartoon_xiaomian_sofa_v1'}
STAGES=('keyframe','conditioning','sampling','decoding')
FLAGS=['--cache-none','--reserve-vram','16','--disable-pinned-memory','--disable-async-offload','--preview-method','none']
MODEL_NAMES={'diffusion_models':'minimax_h3_fl2va_pruned_int8_convrot.safetensors','text_encoders':'qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors','video_vae':'minimax_h3_video_vae_fp16.safetensors','audio_vae':'minimax_h3_audio_vae_fp32.safetensors'}
TURBO_LORA='minimax_h3_fl2v_turbo_8step_v1.0_comfyui_bf16.safetensors'

def read(path):return json.loads(path.read_text(encoding='utf-8'))
def sha(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda:stream.read(4*1024*1024),b''):result.update(chunk)
    return result.hexdigest()
def write(path,value):
    temporary=path.with_suffix(path.suffix+'.tmp')
    temporary.write_text(json.dumps(value,ensure_ascii=False,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    # Windows readers/virus scanners may briefly deny replace while holding the
    # target. Retry this exact staged file; never truncate the existing JSON.
    for attempt in range(20):
        try:temporary.replace(path);return
        except PermissionError:
            if attempt==19:raise
            time.sleep(.05)
def inside(path,parent):
    path=Path(path).resolve()
    if not path.is_relative_to(parent.resolve()):raise ValueError('Path outside expected workspace output')
    return path

def output_root(family):
    if not isinstance(family,str) or family not in ('realistic','cartoon'):raise ValueError('Unsupported H3 output family')
    return FAMILY_ROOTS[family].resolve()

def candidate_directory(path):
    candidate=Path(path).resolve()
    for family in ('realistic','cartoon'):
        parent=output_root(family)
        if candidate!=parent and candidate.is_relative_to(parent):return candidate
    raise ValueError('Candidate directory must be inside a supported H3 output family')

def output_metadata(family,scene_id):
    output_root(family)
    # Legacy realistic preparation has no new recipe fields. Explicit scene
    # metadata and every cartoon recipe bind both values together.
    if family=='realistic' and scene_id is None:return {}
    if scene_id!=FAMILY_SCENES[family]:raise ValueError('Scene ID does not match the H3 output family')
    return {'output_family':family,'scene_id':scene_id}

def verify_output_family(directory,config):
    directory=candidate_directory(directory)
    if ('output_family' in config)!=('scene_id' in config):raise ValueError('Output family and scene ID must be bound together')
    family=config.get('output_family','realistic')
    metadata=output_metadata(family,config.get('scene_id'))
    if 'output_family' in config and not metadata:raise ValueError('Explicit output family requires its scene ID')
    if not directory.is_relative_to(output_root(family)):raise ValueError('Candidate directory differs from its recipe output family')
    return directory

def server(route):
    try:
        with urllib.request.urlopen('http://127.0.0.1:8190'+route,timeout=3) as response:return json.load(response)
    except urllib.error.URLError as error:
        if getattr(error.reason,'winerror',None)==10061 or isinstance(error.reason,ConnectionRefusedError):return None
        raise

def recipe_hash(config):
    keys=('source_image_sha256','workflow_sha256','model_revision','models','parameters','seed','steps','sampler','scheduler','attention','process_flags','native_source_fingerprints','workspace_root')
    values={k:config[k] for k in keys}
    if config.get('sampling_lora') is not None:values['sampling_lora']=config['sampling_lora']
    # Keep the original first-only recipe byte-for-byte compatible. A new
    # endpoint changes the recipe and invalidates every completed stage.
    if 'last_image_sha256' in config:
        values['last_image_sha256']=config['last_image_sha256']
        values['reference_binding_version']=config['reference_binding_version']
    for key in ('output_family','scene_id'):
        if key in config:values[key]=config[key]
    return hashlib.sha256(json.dumps(values,sort_keys=True,separators=(',',':')).encode()).hexdigest()

def reference_binding(config):
    """Small CPU-only contract shared by the independently encoded stages."""
    if 'last_image_sha256' not in config:return None
    if config.get('reference_binding_version')!=1:raise ValueError('Unsupported endpoint reference binding version')
    p=config['parameters']
    return {'version':1,'canvas':[p['width'],p['height']],'frame_count':p['length'],
            'images':[{'file':'first-frame.png','sha256':config['source_image_sha256'],'resize':'disabled','resolved_frame_index':0},
                      {'file':'last-frame.png','sha256':config['last_image_sha256'],'resize':'center','resolved_frame_index':p['length']-1}]}

def verify_stage_binding(config,stage):
    binding=reference_binding(config)
    if stage.get('reference_binding')!=binding:raise ValueError('Stage reference images do not match the first/last-frame recipe')

def keyframe_conditions(config,key):
    """Match native MiniMaxH3ImageToVideo keyframe order and frame indices."""
    p=config['parameters']
    if key.get('frame_count')!=p['length']:raise ValueError('Encoded keyframe frame count differs from the recipe')
    conditions=[{'resolved_frame_index':0,'latent':key['keyframe']}]
    binding=reference_binding(config)
    if binding is not None:
        if key.get('reference_binding')!=binding or 'last_keyframe' not in key:raise ValueError('First/last VAE output reference binding is missing or stale')
        conditions.append({'resolved_frame_index':key['frame_count']-1,'latent':key['last_keyframe']})
    elif 'last_keyframe' in key or key.get('reference_binding') is not None:
        raise ValueError('Unexpected endpoint latent in a first-only recipe')
    for condition in conditions:
        if tuple(condition['latent'].shape)!=(1,24,1,p['height']//16,p['width']//16):raise ValueError('Unexpected H3 image latent shape')
    return conditions

def conditioning_payload(config,payload):
    binding=reference_binding(config)
    if binding is None:
        if not isinstance(payload,list):raise ValueError('First-only conditioning must retain its legacy list format')
        return payload
    if not isinstance(payload,dict) or payload.get('reference_binding')!=binding or not isinstance(payload.get('conditioning'),list):raise ValueError('First/last CLIP output reference binding is missing or stale')
    return payload['conditioning']

def validate_graph(graph):
    expected={'1':'LoadImage','2':'UNETLoader','3':'CLIPLoader','4':'VAELoader','5':'VAELoader','6':'MiniMaxH3ImageToVideo','7':'BasicGuider','8':'KSamplerSelect','9':'BasicScheduler','10':'RandomNoise','11':'SamplerCustomAdvanced','12':'VAEDecode','13':'VAEDecodeAudio','14':'CreateVideo','15':'SaveVideo','16':'ModelAttentionBackend'}
    if '17' in graph:
        expected['17']='LoraLoaderModelOnly'
        if graph['17']['inputs']!={'model':['2',0],'lora_name':TURBO_LORA,'strength_model':1.0} or graph['9']['inputs'].get('steps')!=8:raise ValueError('Only the reviewed official eight-step H3 LoRA contract is supported')
    if '18' in graph:expected['18']='LoadImage'
    if set(graph)!=set(expected) or any(graph[k]['class_type']!=v for k,v in expected.items()):raise ValueError('Only the reviewed first/optional-last-frame native graph is supported')
    p=graph['6']['inputs']
    input_keys={'clip','vae','prompt','width','height','length','first_frame'}
    if '18' in graph:input_keys.add('last_frame')
    if set(p)!=input_keys or p['clip']!=['3',0] or p['vae']!=['4',0] or p['first_frame']!=['1',0] or ('18' in graph and p['last_frame']!=['18',0]):raise ValueError('Unsupported H3 conditioning graph contract')
    for image_node in ('1','18'):
        if image_node in graph and (set(graph[image_node]['inputs'])!={'image'} or not isinstance(graph[image_node]['inputs']['image'],str) or not graph[image_node]['inputs']['image']):raise ValueError('Expected a single local LoadImage input')
    if any(type(p[k]) is not int for k in ('width','height','length')) or p['width']<32 or p['height']<32 or p['width']%32 or p['height']%32 or not 5<=p['length']<=362 or p['length']%17!=5 or p['width']*p['height']>1344*768:raise ValueError('Unsupported H3 canvas/frame grid')
    if type(graph['9']['inputs'].get('steps')) is not int or graph['9']['inputs']['steps']<=0:raise ValueError('Sampler steps must be a positive integer')
    if graph['2']['inputs']!={'unet_name':MODEL_NAMES['diffusion_models'],'weight_dtype':'default'}:raise ValueError('Different diffusion model is not supported')
    if graph['3']['inputs']!={'clip_name':MODEL_NAMES['text_encoders'],'type':'minimax','device':'default'}:raise ValueError('Different text encoder contract')
    if graph['4']['inputs']!={'vae_name':MODEL_NAMES['video_vae']} or graph['5']['inputs']!={'vae_name':MODEL_NAMES['audio_vae']}:raise ValueError('Different VAE contract')
    links={'7':{'model':['16',0],'conditioning':['6',0]},'11':{'noise':['10',0],'guider':['7',0],'sampler':['8',0],'sigmas':['9',0],'latent_image':['6',1]},'12':{'samples':['11',0],'vae':['4',0]},'13':{'samples':['11',0],'vae':['5',0]},'14':{'images':['12',0],'audio':['13',0],'fps':24.0,'bit_depth':8}}
    if any(graph[k]['inputs']!=v for k,v in links.items()):raise ValueError('Graph wiring or AV settings differ from the reviewed contract')
    if graph['9']['inputs'].get('denoise')!=1.0 or graph['9']['inputs'].get('model')!=['16',0]:raise ValueError('Unsupported denoise/model scheduling')
    if graph['16']['inputs'].get('model')!=['17' if '17' in graph else '2',0] or graph['16']['inputs'].get('attention')!='pytorch attention':raise ValueError('Expected stock reference attention for the bounded native execution variant')
    save=graph['15']['inputs']
    if save.get('video')!=['14',0] or save.get('format')!='mp4' or save.get('codec')!='h264' or save.get('codec.encoding.crf')!=18.0:raise ValueError('Different video encoding contract')

def verify_run(directory,config):
    directory=verify_output_family(directory,config)
    graph=read(directory/'workflow-reference.api.json');validate_graph(graph)
    has_endpoint='last_frame' in graph['6']['inputs']
    if has_endpoint!=('last_image_sha256' in config) or has_endpoint!=('source_last_image' in config) or has_endpoint!=('reference_binding_version' in config):raise ValueError('Workflow and manifest disagree about the last-frame asset')
    if has_endpoint:
        reference_binding(config)
        if sha(directory/'last-frame.png')!=config['last_image_sha256']:raise ValueError('Last-frame input bytes changed')
    if recipe_hash(config)!=config['recipe_sha256'] or config['process_flags']!=FLAGS:raise ValueError('Run recipe fingerprint changed; do not reuse completed stages')
    if sha(directory/'first-frame.png')!=config['source_image_sha256'] or sha(directory/'workflow-reference.api.json')!=config['workflow_sha256']:raise ValueError('Run input bytes changed')
    values={'parameters':graph['6']['inputs'],'seed':graph['10']['inputs']['noise_seed'],'steps':graph['9']['inputs']['steps'],'sampler':graph['8']['inputs']['sampler_name'],'scheduler':graph['9']['inputs']['scheduler'],'attention':graph['16']['inputs']['attention']}
    if any(config[k]!=v for k,v in values.items()):raise ValueError('Run parameters differ from pinned workflow')
    if config.get('sampling_lora')!=graph.get('17',{}).get('inputs'):raise ValueError('LoRA recipe differs from the pinned graph')
    for model in config['models']:
        path=Path(model['target']);stat=path.stat()
        if stat.st_size!=model['size_bytes']:raise ValueError('Verified model size changed')
        if stat.st_mtime_ns!=model['verified_mtime_ns'] and sha(path)!=model['expected_sha256']:raise ValueError('Model changed after verification')
    for source in config['native_source_fingerprints']:
        if sha(Path(source['path']))!=source['sha256']:raise ValueError('Native Comfy source changed since this run was prepared')

def stage_data(directory,config,name,torch):
    stage=config['stages'].get(name,{})
    if stage.get('status')!='complete' or stage.get('recipe_sha256')!=config['recipe_sha256']:raise ValueError('Upstream stage is not complete for this exact recipe')
    verify_stage_binding(config,stage)
    for artifact in stage['artifacts']:
        if sha(inside(directory/artifact['path'],directory))!=artifact['sha256']:raise ValueError('Upstream stage artifact changed')
    base=inside(directory/stage['tensor_base'],directory)
    if {base.with_suffix('.safetensors'),base.with_suffix('.tree.json')}!={inside(directory/a['path'],directory) for a in stage['artifacts']}:raise ValueError('Tensor base is not the exact verified upstream artifact pair')
    return load_tree(base,torch)

def positive_float(value):
    value=float(value)
    if not math.isfinite(value) or value<=0:raise argparse.ArgumentTypeError('Memory bounds must be positive finite values')
    return value

def sampling_reserve(value):
    value=positive_float(value)
    if not 16<=value<=40:raise argparse.ArgumentTypeError('Sampling reserve must remain between 16 and 40 GiB')
    return value

def stage_process_flags(config,stage,reserve=None,conditioning_reserve=None):
    # The pinned recipe still describes the original graph and conditioning.
    # A larger sampling-only reserve changes native layer residency, not those
    # inputs. Bind the actual flags separately to each worker attempt receipt.
    flags=config['process_flags'].copy()
    if reserve is not None:
        reserve=sampling_reserve(reserve)
        if stage=='sampling':flags[flags.index('--reserve-vram')+1]=format(reserve,'g')
    if conditioning_reserve is not None:
        conditioning_reserve=sampling_reserve(conditioning_reserve)
        if stage=='conditioning':flags[flags.index('--reserve-vram')+1]=format(conditioning_reserve,'g')
    return flags

def resolve_memory_profile(config,sampling_reserve_vram=None,conditioning_reserve_vram=None):
    saved=config.get('resume_memory_profile',{})
    if not isinstance(saved,dict):raise ValueError('Saved memory profile must be an object')
    resolved={}
    for stage,requested in (('sampling',sampling_reserve_vram),('conditioning',conditioning_reserve_vram)):
        key=stage+'_reserve_vram'
        if requested is not None:value=requested
        elif key in saved:value=saved[key]
        else:
            command=config.get('stages',{}).get(stage,{}).get('command',[])
            option='--'+stage+'-reserve-vram'
            if not isinstance(command,list):raise ValueError('Saved stage command must be a list')
            if command.count(option)>1:raise ValueError('Ambiguous saved memory override')
            if option in command:
                index=command.index(option)+1
                if index>=len(command):raise ValueError('Incomplete saved memory override')
                value=command[index]
            else:value=None
        resolved[key]=sampling_reserve(value) if value is not None else None
    return resolved

def validate_conditioning_execution(result,flags,reserve):
    expected={'initial_device':'cpu' if reserve is not None else 'cuda','load_device':'cuda','offload_device':'cpu','native_partial_loading':reserve is not None,'actual_process_flags':flags}
    if result.get('conditioning_execution')!=expected:raise ValueError('Conditioning device/residency profile differs from its attempt receipt')

def terminate_family(process, launcher_created=None, known=()):
    import psutil
    candidates={}
    for identity in known:
        try:
            child=psutil.Process(identity['pid'])
            if abs(child.create_time()-identity['create_time'])<.0001:
                candidates[child.pid]=child
                for descendant in child.children(recursive=True):candidates[descendant.pid]=descendant
        except psutil.NoSuchProcess:pass
    try:
        parent=psutil.Process(process.pid)
        if launcher_created is not None and abs(parent.create_time()-launcher_created)<.0001:
            for child in parent.children(recursive=True):candidates[child.pid]=child
    except psutil.NoSuchProcess:pass
    children=list(candidates.values())
    stopped=[]
    for child in reversed(children):
        try:stopped.append(child.pid);child.terminate()
        except psutil.NoSuchProcess:pass
    if process.poll() is None:
        process.terminate();stopped.append(process.pid)
    try:process.wait(timeout=15)
    except subprocess.TimeoutExpired:process.kill();process.wait(timeout=10)
    if children:
        _,alive=psutil.wait_procs(children,timeout=10)
        for child in alive:child.kill()
        psutil.wait_procs(alive,timeout=10)
    return stopped

def device_snapshot():
    stats=server('/system_stats')
    if stats:return {'free':stats['devices'][0]['vram_free'],'total':stats['devices'][0]['vram_total'],'source':'idle_project_service'}
    command=[sys.executable,'-B','-c','import torch,json; f,t=torch.cuda.mem_get_info(); print(json.dumps({"free":f,"total":t,"source":"model_free_probe_process"}))']
    process=subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.PIPE,creationflags=subprocess.CREATE_NO_WINDOW)
    created=None
    try:
        import psutil
        created=psutil.Process(process.pid).create_time()
        output,error=process.communicate(timeout=30)
        if process.returncode:raise RuntimeError('Model-free device probe failed: '+error.decode(errors='replace')[-500:])
        return json.loads(output)
    finally:
        if process.poll() is None:terminate_family(process,created)

def prepare(args):
    import re
    if not re.fullmatch(r'[a-z0-9_]+',args.name):raise ValueError('Use a simple versioned candidate name')
    family=getattr(args,'output_family','realistic')
    metadata=output_metadata(family,getattr(args,'scene_id',None))
    target=candidate_directory(output_root(family)/args.name)
    verify_output_family(target,metadata)
    if target.exists():raise ValueError('Run already exists; use run to resume or choose a new name')
    workflow=inside(args.workflow,ROOT);image=inside(args.image,ROOT)
    graph=read(workflow);validate_graph(graph);completion=read(ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-completion.json')
    last_arg=getattr(args,'last_image',None)
    if ('last_frame' in graph['6']['inputs'])!=(last_arg is not None):raise ValueError('The optional last_frame graph input and --last-image must be supplied together')
    last_image=inside(last_arg,ROOT) if last_arg is not None else None
    if not image.is_file() or (last_image is not None and not last_image.is_file()):raise ValueError('Reference image is not an existing project file')
    if completion['status']!='all_five_verified_and_discoverable':raise ValueError('H3 bundle is not verified')
    target.mkdir(parents=True)
    shutil.copyfile(workflow,target/'workflow-reference.api.json')
    shutil.copyfile(image,target/'first-frame.png')
    if last_image is not None:shutil.copyfile(last_image,target/'last-frame.png')
    config={'schema_version':1,'run_id':str(uuid.uuid4()),'name':args.name,'generator':'Local ComfyUI native libraries through project-owned stage-isolated runner','status':'prepared','created_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'source_image':str(image),'source_image_sha256':sha(image),'workflow_sha256':sha(workflow),'model_completion_sha256':sha(ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-completion.json'),'model_revision':completion['revision'],'models':completion['files'],'parameters':graph['6']['inputs'],'seed':graph['10']['inputs']['noise_seed'],'steps':graph['9']['inputs']['steps'],'sampler':graph['8']['inputs']['sampler_name'],'scheduler':graph['9']['inputs']['scheduler'],'attention':graph['16']['inputs']['attention'],'stages':{},'process_flags':['--cache-none','--reserve-vram','8','--disable-pinned-memory','--disable-async-offload','--preview-method','none'],'execution_contract':['Only video VAE encodes the image, then process exits','Only CLIP encodes prompt/reference image, then process exits','Only diffusion UNet loads during sampling, then process exits','Only VAEs load during AV decoding'],'comfy_prompt_id':None,'comfy_history':None}
    config['workspace_root']=str(ROOT)
    config.update(metadata)
    config['process_flags']=FLAGS.copy()
    config['sampling_lora']=graph.get('17',{}).get('inputs')
    if last_image is not None:
        config.update(source_last_image=str(last_image),last_image_sha256=sha(last_image),reference_binding_version=1)
        config['execution_contract'][0]='Only video VAE encodes first and last images in native order, then process exits'
        config['execution_contract'][1]='Only CLIP encodes prompt and both reference images in native first/last order, then process exits'
    for model in config['models']:model['verified_mtime_ns']=Path(model['target']).stat().st_mtime_ns
    config['native_source_fingerprints']=[{'path':str(COMFY/path),'sha256':sha(COMFY/path)} for path in ('comfy/sd.py','comfy/ops.py','comfy/model_management.py','comfy/model_patcher.py','comfy/lora.py','comfy/weight_adapter/lora.py','comfy/text_encoders/minimax.py','comfy/ldm/minimax/model.py','comfy/ldm/minimax/vae.py','comfy/ldm/minimax/audio_vae.py','comfy/nested_tensor.py','nodes.py','comfy_extras/nodes_minimax_h3.py','comfy_extras/nodes_custom_sampler.py','comfy_extras/nodes_audio.py','comfy_extras/nodes_video.py')]
    config['recipe_sha256']=recipe_hash(config)
    write(target/'run.json',config)
    print(target,flush=True)

def bootstrap(config,stage=None,sampling_reserve_vram=None,conditioning_reserve_vram=None):
    sys.path.insert(0,str(COMFY))
    import comfy.options
    comfy.options.enable_args_parsing()
    sys.argv=[sys.argv[0],*stage_process_flags(config,stage,sampling_reserve_vram,conditioning_reserve_vram)]
    import torch
    import folder_paths
    import comfy.sd
    import comfy.utils
    import nodes
    for category in ('diffusion_models','text_encoders','vae','loras','embeddings'):
        folder_paths.add_model_folder_path(category,str(Path('C:/AI/ComfyUI-Shared/models')/category))
    for category,name in (('diffusion_models',MODEL_NAMES['diffusion_models']),('text_encoders',MODEL_NAMES['text_encoders']),('vae',MODEL_NAMES['video_vae']),('vae',MODEL_NAMES['audio_vae'])):
        if Path(folder_paths.get_full_path_or_raise(category,name)).resolve()!=(Path('C:/AI/ComfyUI-Shared/models')/category/name).resolve():raise ValueError('A different same-named model would shadow the verified shared file')
    if config.get('sampling_lora') and Path(folder_paths.get_full_path_or_raise('loras',TURBO_LORA)).resolve()!=(Path('C:/AI/ComfyUI-Shared/models/loras')/TURBO_LORA).resolve():raise ValueError('LoRA path shadows the verified shared file')
    return torch,nodes

def save_tree(value,base,torch):
    from safetensors.torch import save_file
    tensors={}
    def encode(item):
        if isinstance(item,torch.Tensor):
            if (item.is_floating_point() or item.is_complex()) and not bool(torch.isfinite(item).all()):raise ValueError('Refusing non-finite stage output')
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

def bounded_h3_attention(query,key,value,heads,mask=None,attn_precision=None,skip_reshape=False,skip_output_reshape=False,**kwargs):
    """Native sub-quadratic attention with bounded query batches and all keys."""
    import torch
    from comfy.ldm.modules.attention import attention_sub_quad
    if not skip_reshape or query.ndim!=4:raise ValueError('Expected native H3 [batch, heads, tokens, dim] attention layout')
    count=query.shape[2];outputs=[]
    for start in range(0,count,256):
        end=min(start+256,count)
        chunk_mask=mask
        if mask is not None and mask.shape[-2]==count:chunk_mask=mask[...,start:end,:]
        outputs.append(attention_sub_quad(query[:,:,start:end,:],key,value,heads,mask=chunk_mask,attn_precision=attn_precision,skip_reshape=True,skip_output_reshape=skip_output_reshape,**kwargs))
    return torch.cat(outputs,dim=2 if skip_output_reshape else 1)

def quantized_storage_summary(model):
    summary={'quantized_layer_count':0,'quantized_storage_bytes':0,'formats':{},'dense_quantized_layers':[]}
    for name,layer in model.model.named_modules():
        format=getattr(layer,'quant_format',None)
        if format is None:continue
        weight=getattr(layer,'weight',None);data=getattr(weight,'_qdata',None)
        summary['formats'][str(format)]=summary['formats'].get(str(format),0)+1
        if data is None:
            summary['dense_quantized_layers'].append(name)
        else:
            summary['quantized_layer_count']+=1
            summary['quantized_storage_bytes']+=data.numel()*data.element_size()
    return summary

def worker(args):
    import threading
    directory=candidate_directory(args.directory);config=read(directory/'run.json')
    verify_output_family(directory,config)
    stage_dir=inside(directory/'stages'/args.stage,directory);stage_dir.mkdir(parents=True,exist_ok=True)
    if sha(Path(__file__))!=args.expected_runner_sha:raise ValueError('Worker code differs from the recorded snapshot')
    verify_run(directory,config)
    import psutil
    owner=read(ROOT/'build/h3-staged-runner.lock.json')
    if owner['run_id']!=config['run_id'] or owner['pid'] not in [p.pid for p in psutil.Process().parents()]:raise ValueError('Worker must belong to its guarded controller')
    actual_flags=stage_process_flags(config,args.stage,args.sampling_reserve_vram,args.conditioning_reserve_vram)
    torch,nodes=bootstrap(config,args.stage,args.sampling_reserve_vram,args.conditioning_reserve_vram)
    import comfy.sd,comfy.utils,comfy.model_management
    from comfy_extras.nodes_minimax_h3 import _resize,_empty_av_latent
    import numpy as np
    from PIL import Image,ImageOps
    start=time.monotonic();lock=threading.Lock();stop=threading.Event()
    state={'stage':args.stage,'attempt':args.attempt,'pid':os.getpid(),'run_id':config['run_id'],'recipe_sha256':config['recipe_sha256'],'status':'running','actual_process_flags':sys.argv[1:],'samples':[],'progress':None}
    last_self_trim=0.0
    def record():
        nonlocal last_self_trim
        while not stop.is_set():
            try:
                # During direct-GPU CLIP loading, the native safetensors state
                # dictionary keeps already-uploaded CPU mappings alive until
                # construction returns. Reclaim only this worker's pageable
                # working set; never trim another app or weaken the hard guard.
                available=psutil.virtual_memory().available
                if args.stage in ('conditioning','sampling') and available<5*1024**3 and time.monotonic()-last_self_trim>3:
                    import ctypes as C
                    kernel=C.WinDLL('kernel32',use_last_error=True);kernel.GetCurrentProcess.restype=C.c_void_p
                    api=C.WinDLL('psapi',use_last_error=True).EmptyWorkingSet;api.argtypes=[C.c_void_p];api.restype=C.c_bool
                    before=psutil.Process().memory_info().rss
                    ok=bool(api(kernel.GetCurrentProcess()))
                    last_self_trim=time.monotonic()
                    with lock:state.setdefault('self_workingset_reclaims',[]).append({'seconds':round(last_self_trim-start,3),'only_pid':os.getpid(),'success':ok,'ram_free_before':available,'rss_before':before,'ram_free_after':psutil.virtual_memory().available,'rss_after':psutil.Process().memory_info().rss})
                free,total=torch.cuda.mem_get_info()
                with lock:
                    state['elapsed_seconds']=round(time.monotonic()-start,3)
                    state['samples'].append({'seconds':state['elapsed_seconds'],'device_free_bytes':free,'device_total_bytes':total,'device_used_bytes':total-free,'torch_reserved_bytes':torch.cuda.memory_reserved(),'torch_allocated_bytes':torch.cuda.memory_allocated(),'torch_peak_allocated_bytes':torch.cuda.max_memory_allocated(),'torch_peak_reserved_bytes':torch.cuda.max_memory_reserved()})
                    write(stage_dir/'worker-metrics.json',state)
            except Exception as e:
                with lock:state['metric_error']=str(e)
            stop.wait(1)
    monitor=threading.Thread(target=record,daemon=True);monitor.start()
    def progress(value,total,preview=None,node_id=None,**kwargs):
        # Logging must not abort an otherwise valid denoising step. The monitor
        # thread persists this state and handles transient file access failures.
        with lock:state['progress']={'value':value,'total':total,'node_id':node_id}
        if value==1 or value==total or value%5==0:print(f'{args.stage} progress {value}/{total}',flush=True)
    comfy.utils.set_progress_bar_global_hook(progress)
    p=config['parameters']; width,height,length=p['width'],p['height'],p['length']
    tensor_base=stage_dir/f'attempt-{args.attempt}-output'
    def image(last=False):
        pixels=np.asarray(ImageOps.exif_transpose(Image.open(directory/('last-frame.png' if last else 'first-frame.png'))).convert('RGB'),dtype=np.float32)/255.0
        return _resize(torch.from_numpy(pixels).unsqueeze(0),width,height,'center' if last else 'disabled')
    binding=reference_binding(config)
    try:
        with torch.inference_mode():
            if args.stage=='keyframe':
                # Native VAE constructors otherwise allocate FP32 CPU scaffolding
                # alongside the checkpoint. Only this isolated worker uses CUDA
                # as the default construction device; no global setting changes.
                with torch.device('cuda'):
                    vae=nodes.VAELoader().load_vae('minimax_h3_video_vae_fp16.safetensors')[0]
                keyframe=vae.encode(image())
                latent,count=_empty_av_latent(width,height,length)
                payload={'keyframe':keyframe,'initial_latent':latent,'frame_count':count}
                if binding is not None:payload.update(last_keyframe=vae.encode(image(last=True)),reference_binding=binding)
                keyframe_conditions(config,payload)
                artifacts=save_tree(payload,tensor_base,torch)
            elif args.stage=='conditioning':
                device=torch.device('cuda')
                # Native CLIP forces a complete upload when its construction
                # device equals load_device. CPU construction retains quantized
                # checkpoint mappings and enables its ordinary per-layer loader.
                # Opt in explicitly; existing cached conditioning stays intact.
                initial=torch.device('cpu') if args.conditioning_reserve_vram is not None else device
                with lock:state['conditioning_execution']={'initial_device':str(initial),'load_device':str(device),'offload_device':'cpu','native_partial_loading':args.conditioning_reserve_vram is not None,'actual_process_flags':actual_flags}
                clip=comfy.sd.load_clip(ckpt_paths=['C:/AI/ComfyUI-Shared/models/text_encoders/qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors'],clip_type=comfy.sd.CLIPType.MINIMAX,model_options={'initial_device':initial,'load_device':device,'offload_device':torch.device('cpu')})
                reference_images=[image()]
                if binding is not None:reference_images.append(image(last=True))
                tokens=clip.tokenize(p['prompt'],images=reference_images)
                cond=clip.encode_from_tokens_scheduled(tokens)
                if not isinstance(cond,list) or not cond or any(c[0].ndim!=3 or c[0].shape[-1]!=5120 for c in cond):raise ValueError('Unexpected H3 conditioning shape')
                if any('minimax_token_tags' not in c[1] or c[1]['minimax_token_tags'].numel()!=c[0].shape[1] for c in cond):raise ValueError('H3 token tags do not match text/reference tokens')
                artifacts=save_tree({'conditioning':cond,'reference_binding':binding} if binding is not None else cond,tensor_base,torch)
            elif args.stage=='sampling':
                import node_helpers
                if config.get('sampling_lora'):
                    import logging
                    class RejectPartialLora(logging.Handler):
                        def emit(self,record):
                            message=record.getMessage()
                            if 'ERROR LORA' in message.upper() or 'NOT LOADED' in message.upper():raise RuntimeError('LoRA failed or only partially applied: '+message)
                    logging.getLogger().addHandler(RejectPartialLora())
                from comfy_extras.nodes_custom_sampler import BasicGuider,BasicScheduler,KSamplerSelect,RandomNoise,SamplerCustomAdvanced
                from comfy_extras.nodes_model_advanced import ModelAttentionBackend
                key=stage_data(directory,config,'keyframe',torch)
                cond=conditioning_payload(config,stage_data(directory,config,'conditioning',torch))
                cond=node_helpers.conditioning_set_values(cond,{'minimax_keyframes':keyframe_conditions(config,key),'minimax_frame_count':key['frame_count']})
                model=nodes.UNETLoader().load_unet('minimax_h3_fl2va_pruned_int8_convrot.safetensors','default')[0]
                with lock:state['weight_storage_before_lora']=quantized_storage_summary(model)
                if config.get('sampling_lora'):
                    model=nodes.LoraLoaderModelOnly().load_lora_model_only(model,TURBO_LORA,1.0)[0]
                    with lock:state['lora_execution']={'file':TURBO_LORA,'strength':1.0,'steps':config['steps'],'native_loader':'LoraLoaderModelOnly','force_full_load':False,'force_patch_weights':False}
                # The reference graph remains stock dense attention. This native
                # PyTorch execution variant computes identical full-key rows in
                # bounded query batches, avoiding UMA-based oversized chunks.
                model.set_model_optimized_attention(bounded_h3_attention)
                with lock:
                    state['attention_execution']={'reference_graph':config['attention'],'actual_native_function':'comfy.ldm.modules.attention.attention_sub_quad','query_chunk_tokens':256,'keys_and_values':'complete sequence for every query chunk','custom_cuda_or_ck_attention':False}
                    write(stage_dir/'worker-metrics.json',state)
                guider=BasicGuider.execute(model,cond)[0]
                sigmas=BasicScheduler.execute(model,config['scheduler'],config['steps'],1.0)[0]
                sampler=KSamplerSelect.execute(config['sampler'])[0]
                noise=RandomNoise.execute(config['seed'])[0]
                result=SamplerCustomAdvanced.execute(noise,guider,sampler,sigmas,key['initial_latent'])[0]
                with lock:state['weight_storage_after_sampling']=quantized_storage_summary(model)
                if not getattr(result['samples'],'is_nested',False) or [tuple(t.shape) for t in result['samples'].tensors]!=[tuple(t.shape) for t in key['initial_latent']['samples'].tensors]:raise ValueError('Sampler changed native AV latent layout')
                artifacts=save_tree(result,tensor_base,torch)
            else:
                from comfy_extras.nodes_audio import VAEDecodeAudio
                from comfy_extras.nodes_video import CreateVideo
                from comfy_api.latest import Types
                samples=stage_data(directory,config,'sampling',torch)
                with torch.device('cuda'):
                    vae=nodes.VAELoader().load_vae('minimax_h3_video_vae_fp16.safetensors')[0]
                frames=nodes.VAEDecode().decode(vae,samples)[0]
                with torch.device('cuda'):
                    audio_vae=nodes.VAELoader().load_vae('minimax_h3_audio_vae_fp32.safetensors')[0]
                audio=VAEDecodeAudio.execute(audio_vae,samples)[0]
                expected_frames=stage_data(directory,config,'keyframe',torch)['frame_count']
                if tuple(frames.shape)!=(expected_frames,height,width,3) or not bool(torch.isfinite(frames).all()):raise ValueError('Decoded video shape/finite validation failed')
                if audio['sample_rate']!=32000 or audio['waveform'].ndim!=3 or tuple(audio['waveform'].shape[:2])!=(1,2) or not bool(torch.isfinite(audio['waveform']).all()):raise ValueError('Decoded H3 stereo audio validation failed')
                if abs(audio['waveform'].shape[-1]/audio['sample_rate']-expected_frames/24)>.15:raise ValueError('Decoded audio/video duration mismatch')
                video=CreateVideo.execute(frames,24.0,audio=audio,bit_depth=8)[0]
                destination=inside(directory/'sample.mp4',directory)
                if destination.exists():raise ValueError('Video candidate already exists')
                provisional=stage_dir/f'attempt-{args.attempt}-sample.mp4'
                video.save_to(str(provisional),format=Types.VideoContainer('mp4'),codec='h264',crf=18.0)
                import av
                with av.open(str(provisional)) as encoded:
                    if len(encoded.streams.video)!=1 or len(encoded.streams.audio)!=1:raise ValueError('Saved file must contain video plus generated audio')
                    stream=encoded.streams.video[0]
                    if (stream.width,stream.height,float(stream.average_rate))!=(width,height,24.0):raise ValueError('Saved media geometry/rate mismatch')
                    if sum(1 for _ in encoded.decode(video=0))!=expected_frames:raise ValueError('Saved video frame count mismatch')
                with av.open(str(provisional)) as encoded:
                    decoded_audio=[f.to_ndarray() for f in encoded.decode(audio=0)]
                    if not decoded_audio or not all(np.isfinite(a).all() for a in decoded_audio):raise ValueError('Saved audio did not decode to finite samples')
                provisional.rename(destination)
                artifacts=[destination]
        result={'status':'complete','stage':args.stage,'attempt':args.attempt,'pid':os.getpid(),'run_id':config['run_id'],'recipe_sha256':config['recipe_sha256'],'runner_sha256':args.expected_runner_sha,'actual_process_flags':actual_flags,'tensor_base':str(tensor_base.relative_to(directory)) if args.stage!='decoding' else None,'attention_execution':state.get('attention_execution'),'lora_execution':state.get('lora_execution'),'weight_storage_before_lora':state.get('weight_storage_before_lora'),'weight_storage_after_sampling':state.get('weight_storage_after_sampling'),'media_structurally_validated':args.stage=='decoding','visual_review':'pending','speech_review':'pending','elapsed_seconds':round(time.monotonic()-start,3),'artifacts':[{'path':str(path.relative_to(directory)),'sha256':sha(path),'size_bytes':path.stat().st_size} for path in artifacts]}
        if binding is not None:result['reference_binding']=binding
        if args.stage=='conditioning':result['conditioning_execution']=state['conditioning_execution']
        write(stage_dir/'worker-result.json',result)
        with lock:
            state['status']='complete'
            try:write(stage_dir/'worker-metrics.json',state)
            except OSError:pass  # worker-result/artifact receipts are authoritative.
        print(args.stage+' complete',flush=True)
    except Exception as error:
        with lock:state['status']='failed';state['error']=type(error).__name__+': '+str(error);write(stage_dir/'worker-metrics.json',state)
        raise
    finally:stop.set();monitor.join(timeout=3)

def run_stages(args,directory,config_path,config,lock_path):
    import psutil
    verify_run(directory,config)
    profile=resolve_memory_profile(config,getattr(args,'sampling_reserve_vram',None),getattr(args,'conditioning_reserve_vram',None))
    config['resume_memory_profile']=profile
    args.sampling_reserve_vram=profile['sampling_reserve_vram']
    args.conditioning_reserve_vram=profile['conditioning_reserve_vram']
    write(config_path,config)
    script=Path(__file__).resolve();script_sha=sha(script)
    snapshots=inside(directory/'runner-snapshots',directory);snapshots.mkdir(exist_ok=True)
    snapshot=snapshots/(script_sha+'.py')
    if not snapshot.exists():shutil.copyfile(script,snapshot)
    for stage in STAGES:
        previous=config['stages'].get(stage)
        if previous and previous['status']=='complete':
            if previous.get('recipe_sha256')!=config['recipe_sha256']:raise ValueError('Completed stage recipe differs')
            verify_stage_binding(config,previous)
            for artifact in previous['artifacts']:
                path=inside(directory/artifact['path'],directory)
                if sha(path)!=artifact['sha256']:raise ValueError('A completed stage artifact changed')
            print('Resume: verified '+stage+' outputs; stage is not repeated.',flush=True)
            if args.stop_after==stage:return
            continue
        queue=server('/queue')
        if queue and (queue['queue_running'] or queue['queue_pending']):raise ValueError('Project ComfyUI queue is busy; no process started or interrupted')
        ready=None
        for _ in range(4):
            gpu=device_snapshot();ready={'ram_free_bytes':psutil.virtual_memory().available,'device_free_bytes':gpu['free'],'device_total_bytes':gpu['total'],'device_probe_source':gpu['source']}
            if ready['ram_free_bytes']>=4*1024**3 and ready['device_free_bytes']>=32*1024**3:break
            time.sleep(1)
        else:raise RuntimeError('Prior stage memory has not been released; next stage was not started')
        stage_dir=inside(directory/'stages'/stage,directory);stage_dir.mkdir(parents=True,exist_ok=True)
        if previous:
            archive=stage_dir/f'attempt-{previous["attempt"]}-controller.json'
            if not archive.exists():write(archive,previous)
            prior_metrics=stage_dir/'worker-metrics.json';archive_metrics=stage_dir/f'attempt-{previous["attempt"]}-worker-metrics.json'
            if prior_metrics.exists() and not archive_metrics.exists():shutil.copyfile(prior_metrics,archive_metrics)
        attempt=len(list(stage_dir.glob('attempt-*.log')))+1;log_path=stage_dir/f'attempt-{attempt}.log'
        command=[sys.executable,'-B',str(snapshot),'worker','--directory',str(directory),'--stage',stage,'--workspace-root',str(ROOT),'--expected-runner-sha',script_sha,'--attempt',str(attempt)]
        reserve=getattr(args,'sampling_reserve_vram',None) if stage=='sampling' else None
        if reserve is not None:command.extend(['--sampling-reserve-vram',format(reserve,'g')])
        conditioning_reserve=getattr(args,'conditioning_reserve_vram',None) if stage=='conditioning' else None
        if conditioning_reserve is not None:command.extend(['--conditioning-reserve-vram',format(conditioning_reserve,'g')])
        config['status']='running';config['stages'][stage]={'status':'running','attempt':attempt,'run_id':config['run_id'],'recipe_sha256':config['recipe_sha256'],'runner_sha256':script_sha,'command':command,'ready_memory':ready,'memory_samples':[],'observed_worker_pids':[]}
        if reference_binding(config) is not None:config['stages'][stage]['reference_binding']=reference_binding(config)
        entry=config['stages'][stage];entry['actual_process_flags']=stage_process_flags(config,stage,reserve,conditioning_reserve);write(config_path,config)
        with log_path.open('wb') as log:
            process=subprocess.Popen(command,stdout=log,stderr=subprocess.STDOUT,cwd=str(ROOT),creationflags=subprocess.CREATE_NO_WINDOW)
            created=None;known=[];started=time.monotonic();last_save=0;last_gpu_metrics_written=None
            try:
                created=psutil.Process(process.pid).create_time()
                entry['launcher_pid']=process.pid;entry['launcher_create_time']=created;entry['observed_worker_identities']=known;write(config_path,config)
                owner=read(lock_path);owner['active_launcher_pid']=process.pid;owner['active_launcher_create_time']=created;write(lock_path,owner)
                print(f'Started isolated {stage} launcher PID {process.pid}; RAM {ready["ram_free_bytes"]/1024**3:.2f} GiB, device free {ready["device_free_bytes"]/1024**3:.2f} GiB',flush=True)
                while process.poll() is None:
                    memory=psutil.virtual_memory();sample={'seconds':round(time.monotonic()-started,3),'ram_free_bytes':memory.available}
                    try:
                        parent=psutil.Process(process.pid)
                        if abs(parent.create_time()-created)>=.0001:raise RuntimeError('Stage launcher identity changed')
                        family=[parent,*parent.children(recursive=True)]
                        sample['process_family_rss_bytes']=sum(p.memory_info().rss for p in family)
                        family_ids={p.pid for p in family}
                        for child in family:
                            if child.pid!=process.pid and child.pid not in entry['observed_worker_pids']:
                                entry['observed_worker_pids'].append(child.pid);known.append({'pid':child.pid,'create_time':child.create_time()})
                    except psutil.Error:family_ids={process.pid}
                    metrics_file=stage_dir/'worker-metrics.json'
                    if metrics_file.exists():
                        try:
                            worker_metrics=read(metrics_file)
                            if worker_metrics.get('pid') in family_ids and worker_metrics.get('attempt')==attempt and worker_metrics.get('recipe_sha256')==config['recipe_sha256'] and worker_metrics.get('samples'):
                                sample.update({k:worker_metrics['samples'][-1][k] for k in ('device_free_bytes','device_used_bytes')})
                                entry['actual_worker_pid']=worker_metrics['pid'];entry['progress']=worker_metrics.get('progress')
                                last_gpu_metrics_written=metrics_file.stat().st_mtime
                        except (OSError,ValueError):pass
                    entry['memory_samples'].append(sample)
                    stale_gpu=last_gpu_metrics_written is not None and time.time()-last_gpu_metrics_written>20
                    if stale_gpu:sample['gpu_telemetry_stale_seconds']=round(time.time()-last_gpu_metrics_written,3)
                    unsafe=stale_gpu or memory.available<args.ram_floor_gib*1024**3 or sample.get('device_free_bytes',10**15)<args.gpu_floor_gib*1024**3 or sample.get('device_used_bytes',0)>args.max_gpu_used_gib*1024**3
                    if unsafe:
                        entry['hard_guard']={'reason':'Physical-memory headroom guard','sample':sample,'ram_floor_gib':args.ram_floor_gib,'gpu_floor_gib':args.gpu_floor_gib,'max_gpu_used_gib':args.max_gpu_used_gib,'terminated_stage_family_pids':terminate_family(process,created,known)}
                        print('Hard memory guard terminated only the owned stage process family.',flush=True);break
                    if time.monotonic()-last_save>=2:write(config_path,config);last_save=time.monotonic()
                    time.sleep(.5)
            finally:
                entry['cleanup_terminated_pids']=terminate_family(process,created,known)
        entry['exit_code']=process.returncode;entry['elapsed_seconds']=round(time.monotonic()-started,3)
        if process.returncode!=0:
            entry['status']='failed';config['status']='failed';write(config_path,config)
            raise RuntimeError(stage+' worker failed; completed earlier stages preserved for resume')
        result=read(stage_dir/'worker-result.json')
        if result.get('run_id')!=config['run_id'] or result.get('recipe_sha256')!=config['recipe_sha256'] or result.get('stage')!=stage or result.get('attempt')!=attempt or result.get('runner_sha256')!=script_sha or result.get('pid') not in [process.pid,*entry['observed_worker_pids']]:raise ValueError('Worker completion identity does not match this attempt')
        if result.get('actual_process_flags')!=entry['actual_process_flags']:raise ValueError('Worker memory profile differs from its attempt receipt')
        if stage=='conditioning':validate_conditioning_execution(result,entry['actual_process_flags'],conditioning_reserve)
        verify_stage_binding(config,result)
        for artifact in result['artifacts']:
            if sha(inside(directory/artifact['path'],directory))!=artifact['sha256']:raise ValueError('Worker output hash did not match')
        entry.update(status='complete',artifacts=result['artifacts'],tensor_base=result.get('tensor_base'),attention_execution=result.get('attention_execution'),media_structurally_validated=result.get('media_structurally_validated',False));write(config_path,config)
        if stage=='conditioning':entry['conditioning_execution']=result['conditioning_execution'];write(config_path,config)
        print('Verified '+stage+' artifacts; worker has exited.',flush=True)
        if args.stop_after==stage:
            config['status']='stage_ready_for_review';write(config_path,config)
            return
    config['status']='stages_complete';config['media_structurally_validated']=True;config['visual_review']='pending';config['speech_review']='pending';config['video_sha256']=sha(directory/'sample.mp4');write(config_path,config)
    print('All isolated stages complete: '+str(directory/'sample.mp4'),flush=True)

def run(args):
    import psutil
    import msvcrt
    directory=candidate_directory(args.directory);config_path=directory/'run.json';config=read(config_path)
    verify_output_family(directory,config)
    lock_path=inside(ROOT/'build/h3-staged-runner.lock.json',ROOT)
    with (ROOT/'build/h3-staged-runner.lck').open('a+b') as lock_handle:
        if lock_handle.tell()==0:lock_handle.write(b'\0');lock_handle.flush()
        lock_handle.seek(0)
        try:msvcrt.locking(lock_handle.fileno(),msvcrt.LK_NBLCK,1)
        except OSError:raise RuntimeError('Another staged controller owns the workspace GPU lock')
        try:
            # Kernel lock acquisition is atomic; stale JSON cannot race another controller.
            for process in psutil.process_iter(['cmdline']):
                try:
                    command=process.info['cmdline'] or []
                    if 'worker' in command and '--directory' in command and '--expected-runner-sha' in command:
                        try:candidate_directory(command[command.index('--directory')+1])
                        except ValueError:continue
                        raise RuntimeError('An orphaned stage remains alive; no concurrent model load will start')
                except (psutil.AccessDenied,psutil.NoSuchProcess):pass
            owner={'pid':os.getpid(),'create_time':psutil.Process().create_time(),'run_id':config['run_id'],'directory':str(directory)}
            write(lock_path,owner)
            try:run_stages(args,directory,config_path,config,lock_path)
            finally:
                if lock_path.exists() and read(lock_path).get('pid')==os.getpid():lock_path.unlink()
        finally:
            lock_handle.seek(0);msvcrt.locking(lock_handle.fileno(),msvcrt.LK_UNLCK,1)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='mode',required=True)
    p=sub.add_parser('prepare');p.add_argument('--name',required=True);p.add_argument('--workflow',type=Path,required=True);p.add_argument('--image',type=Path,required=True);p.add_argument('--last-image',type=Path)
    p.add_argument('--output-family',choices=('realistic','cartoon'),default='realistic');p.add_argument('--scene-id')
    p=sub.add_parser('run');p.add_argument('--directory',type=Path,required=True);p.add_argument('--ram-floor-gib',type=positive_float,default=2);p.add_argument('--gpu-floor-gib',type=positive_float,default=2);p.add_argument('--max-gpu-used-gib',type=positive_float,default=28);p.add_argument('--stop-after',choices=STAGES);p.add_argument('--sampling-reserve-vram',type=sampling_reserve,help='Optional larger sampling-only native reserve (16..40 GiB); actual profile is recorded per attempt');p.add_argument('--conditioning-reserve-vram',type=sampling_reserve,help='Opt-in native CPU construction plus partial GPU CLIP residency (16..40 GiB), recorded per conditioning attempt')
    p=sub.add_parser('worker');p.add_argument('--directory',type=Path,required=True);p.add_argument('--stage',choices=STAGES,required=True);p.add_argument('--workspace-root',type=Path,required=True);p.add_argument('--expected-runner-sha',required=True);p.add_argument('--attempt',type=int,required=True);p.add_argument('--sampling-reserve-vram',type=sampling_reserve);p.add_argument('--conditioning-reserve-vram',type=sampling_reserve)
    args=parser.parse_args()
    {'prepare':prepare,'run':run,'worker':worker}[args.mode](args)
