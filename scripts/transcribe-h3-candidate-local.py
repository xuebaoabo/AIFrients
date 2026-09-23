"""Check generated speech through the project's already installed CPU whisper.cpp runtime."""
import argparse
import ctypes as C
import hashlib
import json
from pathlib import Path
import time
import av
import numpy as np

ROOT=Path(__file__).resolve().parents[1]
RUNTIME=ROOT/'build/bin/Release/runtime/asr'
Abort=C.CFUNCTYPE(C.c_bool,C.c_void_p)
Create=C.CFUNCTYPE(C.c_int32,C.c_wchar_p,C.c_wchar_p,Abort,C.c_void_p,C.POINTER(C.c_void_p))
Destroy=C.CFUNCTYPE(None,C.c_void_p)
Vad=C.CFUNCTYPE(C.c_int32,C.c_void_p,C.POINTER(C.c_float),C.c_uint32,C.POINTER(C.c_float),C.c_uint32,C.POINTER(C.c_uint32))
Transcribe=C.CFUNCTYPE(C.c_int32,C.c_void_p,C.POINTER(C.c_float),C.c_uint32,Abort,C.c_void_p,C.POINTER(C.c_char),C.c_uint32)
class Api(C.Structure):
    _fields_=[('size',C.c_uint32),('version',C.c_uint32),('create',Create),('destroy',Destroy),('vad',Vad),('transcribe',Transcribe)]

def vad_summary(api,context,samples):
    # Match the installed v1 ABI: each call resets Silero's state, so retain
    # the rolling 1.024-second window and consume only the newest 32 ms value.
    values=[]
    for end in range(512,len(samples)+512,512):
        pcm=np.zeros(min(end,16384),dtype=np.float32)
        start=max(0,end-16384)
        available=samples[start:min(end,len(samples))]
        pcm[:len(available)]=available
        probabilities=(C.c_float*64)();written=C.c_uint32()
        result=api.vad(context,pcm.ctypes.data_as(C.POINTER(C.c_float)),len(pcm),probabilities,64,C.byref(written))
        if result or not written.value:raise RuntimeError('Local VAD failed with native result '+str(result))
        values.append(float(probabilities[written.value-1]))
    active=[i for i,value in enumerate(values) if value>=.5]
    return {'method':'Installed Silero v6.2.0; rolling 1.024-second context, newest 32 ms probability only',
            'window_seconds':.032,'threshold':.5,'window_count':len(values),
            'maximum_probability':max(values),'active_window_count':len(active),
            'active_window_fraction':len(active)/len(values),
            'first_active_seconds':active[0]*.032 if active else None,
            'last_active_end_seconds':min((active[-1]+1)*.032,len(samples)/16000) if active else None,
            'probabilities':values,
            'limits':'Speech likelihood is a separate signal check, not proof of words, absence of music or subjective sound quality.'}

def main(video):
    started=time.monotonic()
    # This is report metadata only. The native recognizer remains unprompted;
    # quiet actions must not inherit the original greeting's expected words.
    plan_path=video.parent/'action-plan.json'
    expected_phrase='你回来啦，今天想一起做什么？'
    if plan_path.exists():
        plan=json.loads(plan_path.read_text(encoding='utf-8'))
        expected_phrase=plan.get('expected_caption','')
        if not isinstance(expected_phrase,str):raise ValueError('Expected caption metadata must be text')
    chunks=[]
    resampler=av.AudioResampler(format='fltp',layout='mono',rate=16000)
    with av.open(str(video)) as source:
        if not source.streams.audio:raise ValueError('Generated file has no audio stream')
        for frame in source.decode(audio=0):
            for out in resampler.resample(frame):chunks.append(out.to_ndarray().reshape(-1))
        for out in resampler.resample(None):chunks.append(out.to_ndarray().reshape(-1))
    samples=np.ascontiguousarray(np.concatenate(chunks),dtype=np.float32)
    if not 0<len(samples)<=16000*60:raise ValueError('Audio exceeds the bounded local transcription scope')
    library=C.CDLL(str(RUNTIME/'AIFriendsAsrRuntime.dll'),winmode=0x00000100|0x00001000)
    get_api=library.AIFriendsGetPracticeAsrApi
    get_api.argtypes=[C.c_uint32,C.POINTER(Api)];get_api.restype=C.c_bool
    api=Api();api.size=C.sizeof(Api);api.version=1
    if not get_api(1,C.byref(api)):raise RuntimeError('Installed ASR C ABI did not match v1')
    # Abort remains alive for the entire native call and bounds this CPU check.
    abort=Abort(lambda _:time.monotonic()-started>180)
    context=C.c_void_p()
    model=RUNTIME/'models/ggml-large-v3-turbo-q8_0.bin'
    vad=RUNTIME/'models/ggml-silero-v6.2.0.bin'
    result=api.create(str(model),str(vad),abort,None,C.byref(context))
    if result:raise RuntimeError('ASR create failed with native result '+str(result))
    try:
        speech_likelihood=vad_summary(api,context,samples)
        buffer=C.create_string_buffer(8192)
        result=api.transcribe(context,samples.ctypes.data_as(C.POINTER(C.c_float)),len(samples),abort,None,buffer,len(buffer))
        if result:raise RuntimeError('ASR transcribe failed with native result '+str(result))
        text=buffer.value.decode('utf-8')
    finally:api.destroy(context)
    report={'video':str(video),'video_sha256':hashlib.sha256(video.read_bytes()).hexdigest(),'transcription':text,'method':'Existing AIFriendsAsrRuntime.dll / whisper.cpp1.8.3 large-v3-turbo-q8_0, CPU, native model hash validation, no prompt conditioning or LLM cleanup','sample_rate':16000,'samples':len(samples),'audio_seconds':len(samples)/16000,'elapsed_seconds':round(time.monotonic()-started,3),'expected_phrase':expected_phrase,'speech_likelihood':speech_likelihood,'limits':'ASR is an independent content check; it does not establish voice quality, exact phonemes or lip-sync quality by itself. Quiet/background audio can produce ASR hallucinations; recognized text alone cannot prove speech is present.'}
    output=video.parent/'qa/local-transcription.json';output.parent.mkdir(exist_ok=True)
    output.write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report,ensure_ascii=True))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('video',type=Path)
    main(parser.parse_args().video.resolve())
