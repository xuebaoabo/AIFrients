"""Reuse a completed sofa sampler cache to compare a larger temporal VAE window."""
import argparse
import asyncio
import importlib.util
import json
from pathlib import Path
from types import SimpleNamespace
import aiohttp

SPEC=importlib.util.spec_from_file_location("desktop_life",Path(__file__).with_name("generate-desktop-life.py"))
G=importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)

async def compare(args):
    source=G.inside(args.source,G.OUTPUT)
    original=G.read(source / "job.json")
    if original["status"] != "complete":
        raise ValueError("Original sampling must have completed first")
    stats=G.request("/system_stats")
    if stats["system"]["ram_free"] < 8 * 1024**3:
        raise ValueError("Less than 8 GiB RAM free; skipping expanded temporal decode")
    graph=G.read(source / "workflow.api.json")
    graph["10"]["inputs"]["temporal_size"]=128
    workflow=G.ROOT / "docs/comfyui-desktop-life/sofa-life" / (args.name+".api.json")
    if workflow.exists():
        raise ValueError("Comparison candidate already exists")
    G.write(workflow,graph)
    G.prepare(SimpleNamespace(workflow=workflow,style="realistic",name=args.name,kind="video",output_node="13"))
    job_path=G.OUTPUT / "realistic" / args.name / "job.json"
    prompt_id=G.read(job_path)["prompt_id"]
    events=[]
    async with aiohttp.ClientSession() as session:
        async with session.ws_connect(G.URL.replace("http:","ws:")+"/ws?clientId=aifriends-desktop-life-pilot") as socket:
            G.submit(SimpleNamespace(job=job_path))
            async for message in socket:
                if message.type != aiohttp.WSMsgType.TEXT:
                    continue
                event=json.loads(message.data)
                data=event.get("data",{})
                if data.get("prompt_id") != prompt_id:
                    continue
                events.append(event)
                G.write(job_path.parent / "decode-comparison-events.json",events)
                if event["type"]=="execution_cached":
                    print("Cached nodes: "+str(data.get("nodes",[])),flush=True)
                if event["type"]=="executing":
                    node=data.get("node")
                    print("Executing node: "+str(node),flush=True)
                    if node=="9":
                        result=G.request("/api/jobs/"+prompt_id+"/cancel",{})
                        print("Sampler cache missing; cancelled ONLY comparison job: "+str(result),flush=True)
                    if node is None:
                        break
                if event["type"] in ("execution_error","execution_interrupted","execution_success"):
                    break
    G.collect(SimpleNamespace(job=job_path,watch=False))

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("--name",required=True)
    asyncio.run(compare(parser.parse_args()))
