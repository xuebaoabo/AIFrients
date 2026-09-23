"""Small-tensor compatibility probe of already installed AMD kernels; loads no model weights."""
import importlib.util
import json
import sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
COMFY=Path("C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI")
sys.path.insert(0,str(COMFY))
import torch
import torch.nn.functional as F
import comfy.quant_ops
import comfy_kitchen as ck
from comfy_kitchen.tensor.int8 import TensorWiseINT8Layout
from comfy_kitchen.tensor.nvfp4 import TensorCoreNVFP4Layout

def main():
    report={"scope":"Small tensors only; no H3 weights, model inference, package installation, environment changes or generator queue mutations", "torch":torch.__version__,"hip":torch.version.hip,"device":torch.cuda.get_device_name(0),"arch":torch.cuda.get_device_properties(0).gcnArchName,"backends":ck.list_backends(),"triton_installed":importlib.util.find_spec("triton") is not None,"sageattention_installed":importlib.util.find_spec("sageattention") is not None,"tests":{}}
    torch.cuda.reset_peak_memory_stats()
    def test(name,fn):
        try:
            result=fn()
            torch.cuda.synchronize()
            report["tests"][name]={"status":"pass",**result}
        except Exception as error:
            report["tests"][name]={"status":"failed","error":type(error).__name__+": "+str(error)}
    def int8():
        torch.manual_seed(18)
        weight=torch.randn((64,256),device="cuda",dtype=torch.bfloat16)*0.02
        x=torch.randn((16,256),device="cuda",dtype=torch.bfloat16)
        quant,params=TensorWiseINT8Layout.quantize(weight,per_channel=True,convrot=True,convrot_groupsize=256)
        kwargs=dict(x=x,weight=quant,weight_scale=params.scale,bias=None,out_dtype=torch.bfloat16,convrot=True,convrot_groupsize=256,input_act=None)
        implementation=ck.registry.get_implementation("int8_linear",kwargs=kwargs)
        output=ck.int8_linear(**kwargs)
        reference=F.linear(x,weight)
        return {"shape":list(output.shape),"finite":bool(torch.isfinite(output).all()),"implementation_module":implementation.__module__,"mean_absolute_error_vs_bf16":float((output-reference).abs().float().mean())}
    def nvfp4():
        weight=torch.randn((16,256),device="cuda",dtype=torch.bfloat16)*0.02
        x=torch.randn((16,256),device="cuda",dtype=torch.bfloat16)
        quant,params=TensorCoreNVFP4Layout.quantize(weight)
        restored=TensorCoreNVFP4Layout.dequantize(quant,params)
        output=F.linear(x,restored)
        return {"shape":list(output.shape),"finite":bool(torch.isfinite(output).all()),"stored_bytes":quant.numel()*quant.element_size(),"dequantized_bytes":restored.numel()*restored.element_size(),"path":"NVFP4 storage -> existing dequantization -> BF16 matmul; does not test native NVFP4 tensor-core acceleration"}
    def attention(dtype):
        q=torch.randn((1,1,16,64),device="cuda",dtype=dtype)
        result=F.scaled_dot_product_attention(q,q,q)
        mask=torch.ones((16,16),device="cuda",dtype=torch.bool).tril()
        masked=F.scaled_dot_product_attention(q,q,q,attn_mask=mask)
        return {"shape":list(result.shape),"unmasked_finite":bool(torch.isfinite(result).all()),"masked_finite":bool(torch.isfinite(masked).all()),"path":"stock torch.nn.functional.scaled_dot_product_attention; no Sage/Triton patch"}
    with torch.inference_mode():
        test("int8_convrot_linear",int8)
        test("nvfp4_weight_storage_dequantized_bf16",nvfp4)
        test("torch_sdpa_fp16",lambda:attention(torch.float16))
        test("torch_sdpa_bf16",lambda:attention(torch.bfloat16))
    report["peak_tensor_allocation_bytes"]=torch.cuda.max_memory_allocated()
    output=ROOT / "docs/comfyui-desktop-life/reference-v2/local-amd-kernel-probe.json"
    output.write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(json.dumps({"report":str(output),"tests":report["tests"],"peak_tensor_allocation_bytes":report["peak_tensor_allocation_bytes"]}))

if __name__=="__main__":
    main()
