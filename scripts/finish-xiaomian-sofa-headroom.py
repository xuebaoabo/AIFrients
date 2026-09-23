"""Finish narrow background borders with native Comfy image nodes; preserve the portrait."""
import importlib.util
from pathlib import Path
import shutil
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('desktop_life', ROOT / 'scripts/generate-desktop-life.py')
G = importlib.util.module_from_spec(spec)
spec.loader.exec_module(G)
NAME = 'xiaomian_sofa_v3_seated_final'
source = G.OUTPUT / 'realistic/xiaomian_sofa_v3_seated_v3/poster.png'
target = G.RUNTIME / 'input/xiaomian_sofa_v3' / (NAME + '.png')
workflow = ROOT / 'docs/comfyui-desktop-life/xiaomian-sofa-v3' / (NAME + '.api.json')
if workflow.exists() or (G.OUTPUT / 'realistic' / NAME).exists():
    raise ValueError('Version exists; do not overwrite it')
if target.exists() and G.sha(target) != G.sha(source):
    raise ValueError('Different input exists')
if not target.exists():
    shutil.copyfile(source, target)


def node(kind, **inputs):
    return {'class_type': kind, 'inputs': inputs}


graph = {
    '1': node('LoadImage', image=target.relative_to(G.RUNTIME / 'input').as_posix()),
    '2': node('ImageCrop', image=['1', 0], width=1, height=576, x=16, y=0),
    '3': node('ImageScale', image=['2', 0], width=16, height=576, upscale_method='nearest-exact', crop='disabled'),
    '4': node('ImageCompositeMasked', destination=['1', 0], source=['3', 0], x=0, y=0, resize_source=False),
    '5': node('ImageCrop', image=['4', 0], width=1, height=576, x=1007, y=0),
    '6': node('ImageScale', image=['5', 0], width=16, height=576, upscale_method='nearest-exact', crop='disabled'),
    '7': node('ImageCompositeMasked', destination=['4', 0], source=['6', 0], x=1008, y=0, resize_source=False),
    '8': node('ImageCrop', image=['7', 0], width=1024, height=1, x=0, y=18),
    '9': node('ImageScale', image=['8', 0], width=1024, height=18, upscale_method='nearest-exact', crop='disabled'),
    '10': node('ImageCrop', image=['7', 0], width=1024, height=18, x=0, y=0),
    '11': node('SolidMask', value=1.0, width=1024, height=18),
    '12': node('FeatherMask', mask=['11', 0], left=0, top=0, right=0, bottom=4),
    '13': node('ImageCompositeMasked', destination=['9', 0], source=['10', 0], x=0, y=0, resize_source=False, mask=['12', 0]),
    '14': node('ImageCompositeMasked', destination=['7', 0], source=['13', 0], x=0, y=0, resize_source=False),
    '16': node('SaveImage', images=['14', 0], filename_prefix=NAME),
}
G.write(workflow, graph)
G.prepare(SimpleNamespace(workflow=workflow, style='realistic', name=NAME, kind='image', output_node='16'))
G.write(G.OUTPUT / 'realistic' / NAME / 'derivation.json', {
    'source': source.relative_to(ROOT).as_posix(), 'source_sha256': G.sha(source),
    'operation': 'Native Comfy background-only edge extension and four-row top-border blend',
    'protected_original_scaled_region': [16, 18, 1008, 576],
    'person_modified_by_this_step': False,
    'reason': 'Remove gray outpaint side margins and the top boundary seam without changing face, hair, dress or pose',
})
