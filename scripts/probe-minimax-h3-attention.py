"""Small H3-head-dimension probe of the existing native HIP attention backend."""
from pathlib import Path
import json
import sys
sys.path.insert(0,'C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI')
import torch
import torch.nn.functional as F
import comfy.quant_ops
import comfy_kitchen as ck
from comfy_kitchen.backends import hip

def main():
    report={'scope':'Only small synthetic attention; no model weights or environment mutation','device':torch.cuda.get_device_name(0),'hip_attention_available':hip.int8_attention_is_available(),'head_dim':128,'results':[]}
    torch.cuda.reset_peak_memory_stats()
    with torch.inference_mode():
        torch.manual_seed(19)
        for dtype in (torch.float16,torch.bfloat16):
            q=torch.randn((1,2,64,128),device='cuda',dtype=dtype)
            k=torch.randn_like(q)
            v=torch.randn_like(q)
            reference=F.scaled_dot_product_attention(q,k,v)
            for masked in (False,True):
                mask=torch.ones((64,64),device='cuda',dtype=torch.bool).tril() if masked else None
                reference=F.scaled_dot_product_attention(q,k,v,attn_mask=mask)
                try:
                    result=ck.int8_attention(q,k,v,attn_mask=mask)
                    torch.cuda.synchronize()
                    report['results'].append({'dtype':str(dtype),'masked':masked,'status':'pass','finite':bool(torch.isfinite(result).all()),'mean_absolute_error_vs_stock_sdpa':float((result-reference).abs().float().mean()),'max_absolute_error_vs_stock_sdpa':float((result-reference).abs().float().max())})
                except Exception as error:
                    report['results'].append({'dtype':str(dtype),'masked':masked,'status':'failed','error':type(error).__name__+': '+str(error)})
    report['peak_tensor_allocation_bytes']=torch.cuda.max_memory_allocated()
    output=Path(__file__).resolve().parents[1]/'docs/comfyui-desktop-life/reference-v2/local-hip-attention-probe.json'
    output.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(report))

if __name__=='__main__':
    main()
