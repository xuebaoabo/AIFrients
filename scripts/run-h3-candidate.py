"""Submit one prepared H3 candidate with an isolated client ID and runtime metrics."""
import argparse
import asyncio
import datetime
import importlib.util
import json
import time
from pathlib import Path
from types import SimpleNamespace
import aiohttp

SPEC=importlib.util.spec_from_file_location('desktop_life',Path(__file__).with_name('generate-desktop-life.py'))
G=importlib.util.module_from_spec(SPEC);SPEC.loader.exec_module(G)

async def run(job_path, ram_floor_gib=0, gpu_floor_gib=0, require_pre_sampler_release=False):
    path,job=G.load(job_path)
    if job['status']!='prepared':
        raise ValueError('Only a new prepared candidate may be submitted; no duplicate retries')
    completion=G.read(G.ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-completion.json')
    if completion['status']!='all_five_verified_and_discoverable':
        raise ValueError('Official H3 bundle has not completed verification')
    for entry in completion['files']:
        target=Path(entry['target'])
        if not target.exists() or target.stat().st_size!=entry['size_bytes']:
            raise ValueError('A verified model file is missing or changed size')
    queue=G.request('/queue')
    if queue.get('queue_running') or queue.get('queue_pending'):
        raise ValueError('H3 whole-model probe requires an idle project ComfyUI queue; no jobs interrupted')
    baseline=G.request('/system_stats')
    if ram_floor_gib and baseline['system']['ram_free']<(ram_floor_gib+1)*1024**3:
        raise ValueError('Insufficient free RAM before submission; no job started')
    client='aifriends-h3-'+job['prompt_id']
    started=time.monotonic()
    metrics={'candidate':job['name'],'prompt_id':job['prompt_id'],'client_id':client,'started_utc':datetime.datetime.now(datetime.timezone.utc).isoformat(),'state':'preparing','events':[],'memory_samples':[],'memory_guards':{'ram_floor_gib':ram_floor_gib,'gpu_floor_gib':gpu_floor_gib,'pre_sampler_release_required':require_pre_sampler_release},'limits':'Device memory includes other processes; only the ComfyUI Torch reserved field is process-specific. No custom nodes or global environment flags installed.'}
    metrics_path=path.parent/'runtime-metrics.json'
    def save():
        metrics['elapsed_seconds']=round(time.monotonic()-started,3)
        if metrics['memory_samples']:
            metrics['min_system_ram_free_bytes']=min(s['ram_free_bytes'] for s in metrics['memory_samples'])
            metrics['peak_estimated_device_used_bytes']=max(s['device_used_bytes'] for s in metrics['memory_samples'])
            metrics['peak_comfy_torch_reserved_bytes']=max(s['torch_reserved_bytes'] for s in metrics['memory_samples'])
        G.write(metrics_path,metrics)
    done=asyncio.Event()
    async with aiohttp.ClientSession(timeout=aiohttp.ClientTimeout(total=30)) as session:
        async def cancel_guard(reason, snapshot):
            if 'guard_cancel_requested' in metrics:
                return
            metrics['guard_cancel_requested']={'reason':reason,'snapshot':snapshot,'elapsed_seconds':round(time.monotonic()-started,3)}
            save()
            async with session.post(G.URL+'/api/jobs/'+job['prompt_id']+'/cancel',json={}) as reply:
                metrics['guard_cancel_result']=await reply.json()
            save()
            print('Memory guard cancelled only this H3 job: '+reason,flush=True)
        async def memory_loop():
            while not done.is_set():
                try:
                    async with session.get(G.URL+'/system_stats') as reply:stats=await reply.json()
                    device=stats['devices'][0]
                    sample={'elapsed_seconds':round(time.monotonic()-started,3),'ram_free_bytes':stats['system']['ram_free'],'device_used_bytes':device['vram_total']-device['vram_free'],'device_free_bytes':device['vram_free'],'torch_reserved_bytes':device['torch_vram_total'],'torch_free_reserved_bytes':device['torch_vram_free']}
                    metrics['memory_samples'].append(sample)
                    save()
                    if metrics['state']!='preparing' and 'guard_cancel_requested' not in metrics:
                        if ram_floor_gib and sample['ram_free_bytes']<ram_floor_gib*1024**3:
                            await cancel_guard('System free RAM below configured floor',sample)
                        elif gpu_floor_gib and sample['device_free_bytes']<gpu_floor_gib*1024**3:
                            await cancel_guard('Device free memory below configured floor',sample)
                except Exception as error:
                    metrics.setdefault('monitor_errors',[]).append(type(error).__name__+': '+str(error));save()
                try:await asyncio.wait_for(done.wait(),timeout=2 if ram_floor_gib or gpu_floor_gib else 5)
                except asyncio.TimeoutError:pass
        memory_task=asyncio.create_task(memory_loop())
        try:
            async with session.ws_connect(G.URL.replace('http:','ws:')+'/ws?clientId='+client,timeout=30) as socket:
                job.update(status='submission_uncertain',client_id=client)
                G.write(path,job)
                async with session.post(G.URL+'/prompt',json={'prompt':G.read(path.parent/'workflow.api.json'),'prompt_id':job['prompt_id'],'client_id':client}) as reply:
                    result=await reply.json()
                if result.get('prompt_id')!=job['prompt_id']:
                    raise RuntimeError('Server did not confirm the exact candidate id; outcome retained for audit')
                job['status']='submitted';G.write(path,job)
                metrics['state']='submitted';save()
                print('Submitted H3 candidate '+job['name']+' / '+job['prompt_id'],flush=True)
                while True:
                    try:message=await asyncio.wait_for(socket.receive(),timeout=15)
                    except asyncio.TimeoutError:
                        async with session.get(G.URL+'/history/'+job['prompt_id']) as reply:history=await reply.json()
                        if job['prompt_id'] in history:
                            metrics['state']=history[job['prompt_id']].get('status',{}).get('status_str','terminal');save();break
                        continue
                    if message.type!=aiohttp.WSMsgType.TEXT:
                        if message.type in (aiohttp.WSMsgType.CLOSED,aiohttp.WSMsgType.ERROR):
                            raise RuntimeError('Monitor socket closed; generation was not resubmitted or interrupted')
                        continue
                    event=json.loads(message.data);data=event.get('data',{})
                    if data.get('prompt_id')!=job['prompt_id']:continue
                    if event['type'] in ('execution_start','execution_cached','executing','progress','execution_error','execution_interrupted','execution_success'):
                        metrics['events'].append({'elapsed_seconds':round(time.monotonic()-started,3),**event});save()
                    if event['type']=='executing' and data.get('node') is not None:
                        node=data['node'];metrics['state']='executing_node_'+str(node);save()
                        print(f'H3 node {node} at {time.monotonic()-started:.1f}s',flush=True)
                        if require_pre_sampler_release and node=='11':
                            async with session.get(G.URL+'/system_stats') as reply:checkpoint=await reply.json()
                            dev=checkpoint['devices'][0]
                            release={'ram_free_bytes':checkpoint['system']['ram_free'],'device_used_bytes':dev['vram_total']-dev['vram_free'],'torch_reserved_bytes':dev['torch_vram_total']}
                            metrics['pre_sampler_release_check']=release;save()
                            if release['device_used_bytes']>12*1024**3 or release['ram_free_bytes']<3*1024**3:
                                await cancel_guard('TE/VAE release checkpoint before sampling did not meet 12 GiB device / 3 GiB RAM bounds',release)
                            else:
                                print('Pre-sampler memory release checkpoint passed.',flush=True)
                    if event['type']=='progress' and (data.get('value')==1 or data.get('value')==data.get('max') or data.get('value',0)%5==0):
                        print(f'H3 progress {data.get("value")}/{data.get("max")} at {time.monotonic()-started:.1f}s',flush=True)
                    if event['type'] in ('execution_error','execution_interrupted'):
                        metrics['state']='failed';save()
                        if 'memory' in str(data).lower() or 'allocation' in str(data).lower():
                            async with session.post(G.URL+'/api/jobs/'+job['prompt_id']+'/cancel',json={}) as reply:metrics['oom_cancel_only_this_job']=await reply.json()
                            save()
                        print('H3 failed; preserved exact event and history, no environment changes or blind retry.',flush=True)
                        break
                    if event['type']=='execution_success':
                        metrics['state']='generation_success';save();break
            # Terminal history may be persisted just after the websocket event.
            for _ in range(12):
                async with session.get(G.URL+'/history/'+job['prompt_id']) as reply:history=await reply.json()
                if job['prompt_id'] in history:break
                await asyncio.sleep(1)
            G.collect(SimpleNamespace(job=path,watch=False))
            metrics['state']='collected' if G.read(path)['status']=='complete' else G.read(path)['status']
            save()
        except Exception as error:
            metrics['driver_error']=type(error).__name__+': '+str(error);save();raise
        finally:
            done.set();await memory_task;save()
    print('H3 candidate state: '+metrics['state'],flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--job',type=Path,required=True)
    parser.add_argument('--ram-floor-gib',type=float,default=0)
    parser.add_argument('--gpu-floor-gib',type=float,default=0)
    parser.add_argument('--require-pre-sampler-release',action='store_true')
    args=parser.parse_args()
    asyncio.run(run(args.job,args.ram_floor_gib,args.gpu_floor_gib,args.require_pre_sampler_release))
