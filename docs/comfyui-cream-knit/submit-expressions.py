"""Submit independent edits of the same source to the local ComfyUI queue."""
import argparse
import datetime
import json
from pathlib import Path
import urllib.error
import urllib.request

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
INVARIANTS = (
    "Edit only the facial expression of this illustrated character. {expression} "
    "Keep the same character identity, exact head position, head angle, face outline, "
    "nose position, brown hair and bangs, skin tone, cream knitted clothing, body pose, "
    "framing, white background, lighting, linework, and illustration style. "
    "Do not move or resize the head or any body part. Preserve every detail outside "
    "the eyes, eyebrows, cheeks, and mouth. One image of the same character, "
    "without captions, text, logos, or watermarks."
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--names", nargs="+", required=True)
    parser.add_argument("--url", default="http://127.0.0.1:8190")
    parser.add_argument("--submit", action="store_true", help="Actually queue the jobs.")
    args = parser.parse_args()
    expressions = json.loads((HERE / "expressions.json").read_text(encoding="utf-8"))
    unknown = set(args.names) - expressions.keys()
    if unknown:
        parser.error("Unknown expression(s): " + ", ".join(sorted(unknown)))
    if not args.submit:
        print("Ready to submit:", ", ".join(args.names))
        print("Add --submit to start local generation.")
        return
    template = json.loads((HERE / "qwen_expression_edit.api.json").read_text(encoding="utf-8"))
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    job_dir = ROOT / "build/comfyui-validation/batches" / stamp
    job_dir.mkdir(parents=True, exist_ok=False)
    manifest = {"created_at": datetime.datetime.now().isoformat(), "url": args.url,
                "source": "cream_knit_face_input.png", "jobs": []}
    for name in dict.fromkeys(args.names):
        graph = json.loads(json.dumps(template))
        graph["9"]["inputs"]["prompt"] = INVARIANTS.format(expression=expressions[name])
        graph["14"]["inputs"]["seed"] = 2026091101 + list(expressions).index(name)
        graph["16"]["inputs"]["filename_prefix"] = "cream_knit_expressions/" + name
        (job_dir / (name + ".api.json")).write_text(json.dumps(graph, indent=2), encoding="utf-8")
        body = json.dumps({"prompt": graph, "client_id": "aifriends-expressions"}).encode()
        request = urllib.request.Request(args.url.rstrip("/") + "/prompt", body,
                                         {"Content-Type": "application/json"})
        try:
            response = json.load(urllib.request.urlopen(request, timeout=30))
        except urllib.error.HTTPError as error:
            raise RuntimeError(error.read().decode("utf-8")) from error
        manifest["jobs"].append({"name": name, **response})
        (job_dir / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        print(name, response, flush=True)
    print("Manifest:", job_dir / "manifest.json", flush=True)


if __name__ == "__main__":
    main()
