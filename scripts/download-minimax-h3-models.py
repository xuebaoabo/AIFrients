"""Dry-run by default; download only the approved, pinned official H3 data files."""
from __future__ import annotations
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT=Path(__file__).resolve().parents[1]
PLAN=ROOT/'docs/comfyui-desktop-life/reference-v2/model-download-plan.json'
STATUS=ROOT/'build/minimax-h3-download-status.json'
MODEL_ROOT=Path('C:/AI/ComfyUI-Shared/models').resolve()
ALLOWED_NAMES={
    'vae/minimax_h3_audio_vae_fp32.safetensors',
    'vae/minimax_h3_video_vae_fp16.safetensors',
    'loras/minimax_h3_fl2v_turbo_8step_v1.0_comfyui_bf16.safetensors',
    'text_encoders/qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors',
    'diffusion_models/minimax_h3_fl2va_pruned_int8_convrot.safetensors',
}

def digest(path):
    sha=hashlib.sha256()
    with path.open('rb') as source:
        for chunk in iter(lambda:source.read(8*1024*1024),b''):
            sha.update(chunk)
    return sha.hexdigest()

def write_json(path,value):
    temporary=path.with_suffix(path.suffix+'.tmp')
    temporary.write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8')
    temporary.replace(path)

def validate(plan):
    if plan['repository']!='Comfy-Org/MiniMax-H3' or not re.fullmatch(r'[0-9a-f]{40}',plan['revision']):
        raise ValueError('Expected a pinned official Comfy-Org/MiniMax-H3 revision')
    if Path(plan['target_root']).resolve()!=MODEL_ROOT:
        raise ValueError('The approved target is the existing shared ComfyUI model directory')
    if {entry['repository_path'] for entry in plan['files']}!=ALLOWED_NAMES or len(plan['files'])!=5:
        raise ValueError('The approved bundle contains exactly five specified files')
    for entry in plan['files']:
        path=entry['repository_path']
        target=Path(entry['target']).resolve()
        expected=(MODEL_ROOT/path).resolve()
        if target!=expected or not target.is_relative_to(MODEL_ROOT):
            raise ValueError('Model target escaped the approved shared model folder')
        expected_url='https://huggingface.co/Comfy-Org/MiniMax-H3/resolve/'+plan['revision']+'/'+path
        if entry['url']!=expected_url or not re.fullmatch(r'[0-9a-f]{64}',entry['sha256']):
            raise ValueError('Expected pinned official URL and exact SHA-256')
        if not 0<entry['size_bytes']<30_000_000_000:
            raise ValueError('Unexpected file size')

class OfficialRedirects(urllib.request.HTTPRedirectHandler):
    def redirect_request(self,req,fp,code,msg,headers,newurl):
        parsed=urllib.parse.urlparse(newurl)
        host=(parsed.hostname or '').lower()
        if parsed.scheme!='https' or not (host=='huggingface.co' or host.endswith('.hf.co') or host.endswith('.huggingface.co')):
            raise ValueError('Refusing a redirect outside official Hugging Face HTTPS delivery domains')
        return super().redirect_request(req,fp,code,msg,headers,newurl)

def download(entry,status):
    target=Path(entry['target']).resolve()
    if target.exists():
        if target.stat().st_size!=entry['size_bytes'] or digest(target)!=entry['sha256']:
            raise ValueError('Existing final model differs; it will not be overwritten: '+target.name)
        return 'verified_existing'
    target.parent.mkdir(parents=True,exist_ok=True)
    if not target.parent.resolve().is_relative_to(MODEL_ROOT):
        raise ValueError('Target parent changed to a path outside shared models')
    partial=target.with_name(target.name+'.partial')
    receipt=target.with_name(target.name+'.partial.json')
    lock=target.with_name(target.name+'.download.lock')
    identity={key:entry[key] for key in ('url','size_bytes','sha256','target')}
    descriptor=os.open(lock,os.O_CREAT|os.O_EXCL|os.O_WRONLY)
    os.write(descriptor,str(os.getpid()).encode('ascii'))
    os.close(descriptor)
    try:
        if partial.exists():
            if not receipt.exists() or json.loads(receipt.read_text(encoding='utf-8'))!=identity:
                raise ValueError('Unrecognized partial file; refusing to append')
        else:
            write_json(receipt,identity)
        offset=partial.stat().st_size if partial.exists() else 0
        if offset>entry['size_bytes']:
            raise ValueError('Partial file exceeds expected official size')
        if shutil.disk_usage(target.parent).free<entry['size_bytes']-offset+512*1024*1024:
            raise ValueError('Insufficient free space for this file and a 512 MiB reserve')
        opener=urllib.request.build_opener(OfficialRedirects())
        attempts=0
        while offset<entry['size_bytes']:
            request=urllib.request.Request(entry['url'],headers={'User-Agent':'AIFriends-H3-Verified-Downloader/1.0','Accept-Encoding':'identity','Range':f'bytes={offset}-'})
            try:
                with opener.open(request,timeout=90) as response:
                    code=response.status
                    if code==206:
                        match=re.fullmatch(r'bytes (\d+)-(\d+)/(\d+)',response.headers.get('Content-Range',''))
                        if not match or int(match[1])!=offset or int(match[3])!=entry['size_bytes']:
                            raise ValueError('Server range metadata does not match the pinned file')
                    elif code==200 and offset==0:
                        length=response.headers.get('Content-Length')
                        if length and int(length)!=entry['size_bytes']:
                            raise ValueError('Server size does not match the pinned file')
                    else:
                        raise ValueError('Server did not honor safe range resume; partial bytes retained')
                    last_report=0.0
                    with partial.open('ab') as output:
                        while True:
                            chunk=response.read(4*1024*1024)
                            if not chunk:
                                break
                            if offset+len(chunk)>entry['size_bytes']:
                                raise ValueError('Received more bytes than the official file size')
                            output.write(chunk)
                            offset+=len(chunk)
                            now=time.monotonic()
                            if now-last_report>=20:
                                output.flush()
                                status['current']={'file':target.name,'downloaded_bytes':offset,'total_bytes':entry['size_bytes'],'percent':round(offset*100/entry['size_bytes'],2)}
                                status['updated_utc']=datetime.datetime.now(datetime.timezone.utc).isoformat()
                                write_json(STATUS,status)
                                print(f'{target.name}: {offset/1024**3:.3f} / {entry["size_bytes"]/1024**3:.3f} GiB',flush=True)
                                last_report=now
                    if offset<entry['size_bytes']:
                        raise ConnectionError('Response ended before the pinned file was complete')
            except (urllib.error.URLError,TimeoutError,ConnectionError,OSError) as error:
                attempts+=1
                offset=partial.stat().st_size if partial.exists() else 0
                if attempts>5:
                    raise RuntimeError('Network retries exhausted; partial file remains resumable') from error
                print(f'{target.name}: transient network error; retaining {offset} bytes, retry {attempts}/5',flush=True)
                time.sleep(min(5*attempts,25))
        print('Verifying SHA-256: '+target.name,flush=True)
        if partial.stat().st_size!=entry['size_bytes'] or digest(partial)!=entry['sha256']:
            raise ValueError('SHA-256 verification failed; partial retained, final model not installed')
        if target.exists():
            raise ValueError('Another process created the final path; refusing replacement')
        # Windows rename fails if destination exists; no replace-overwrite operation.
        partial.rename(target)
        receipt.unlink()
        return 'verified_downloaded'
    finally:
        lock.unlink(missing_ok=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--download',action='store_true',help='Execute the explicitly approved five-file shared-model download')
    args=parser.parse_args()
    plan=json.loads(PLAN.read_text(encoding='utf-8'))
    validate(plan)
    if not args.download:
        print(json.dumps({'mode':'dry_run','target_root':str(MODEL_ROOT),'revision':plan['revision'],'total_bytes':plan['total_bytes'],'files':[{'target':entry['target'],'size_bytes':entry['size_bytes'],'already_exists':Path(entry['target']).exists()} for entry in plan['files']]},indent=2))
        return
    STATUS.parent.mkdir(exist_ok=True)
    status={'status':'downloading','plan_sha256':digest(PLAN),'revision':plan['revision'],'total_bytes':plan['total_bytes'],'verified':[],'current':None}
    write_json(STATUS,status)
    try:
        for entry in plan['files']:
            result=download(entry,status)
            status['verified'].append({'target':entry['target'],'sha256':entry['sha256'],'size_bytes':entry['size_bytes'],'result':result})
            write_json(STATUS,status)
            print('Verified: '+Path(entry['target']).name,flush=True)
        status.update(status='complete',current=None)
        write_json(STATUS,status)
        print('All five official H3 files verified in the shared model folders.',flush=True)
    except Exception as error:
        status.update(status='failed',error=type(error).__name__+': '+str(error))
        write_json(STATUS,status)
        raise

if __name__=='__main__':
    main()
