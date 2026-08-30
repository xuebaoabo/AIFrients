# Legacy Qwen3-TTS Migration Baseline

Status: frozen extraction baseline for **TTS Migration Phase 0**. This document records the final verified legacy implementation as found in source on 2026-08-29. It is not an implementation plan approval and does not change either runtime.

Legacy source root: `C:\Projects\Personal\AIFriends`

Verified external Qwen environment root: `C:\AI\Qwen3-TTS`

## 1. Final verified architecture

The final production PCM-parity path is:

```text
completed Assistant reply
  -> frontend/src/composables/useChat.ts
  -> frontend/src/services/ttsService.ts
  -> frontend/src/services/tts/qwenPcmStreamingProvider.ts
  -> POST backend /api/tts/stream
  -> backend/app/routers/tts.py
  -> backend/app/services/tts_proxy.py
  -> POST independent TTS runtime /stream
  -> tts_runtime/api.py
  -> RuntimeManager.create_pcm_stream()
  -> QwenSynthesizer.stream_synthesize()
  -> FastTalkerPatch + FastCodePredictorPatch
  -> CodecPlaybackPipeline / IncrementalCodecDecoder
  -> HttpPcmSink (float32 -> mono s16le bytes)
  -> bounded PcmStreamSession queue
  -> runtime HTTP stream -> backend relay -> frontend ReadableStream
  -> Web Audio AudioBuffer scheduling
```

The independent Python runtime process entry is `C:\Projects\Personal\AIFriends\tts_runtime\runtime_main.py`. The Tauri owner is `frontend/src-tauri/src/tts_lifecycle.rs`; it selects a dynamic loopback port and launches the runtime with the external Python and model paths. The backend sidecar receives that runtime URL through `AI_FRIENDS_TTS_RUNTIME_URL` and acts only as an HTTP proxy.

The verified generation algorithms are not duplicated in `tts_runtime`. `tts_runtime/standalone_parity.py` dynamically loads the benchmark implementations from `C:\AI\Qwen3-TTS\benchmark` (overridable by `AIFRIENDS_TTS_BENCHMARK_DIR`). `tts_runtime/fast_generation.py` is only a compatibility re-export.

Sources: `tts_runtime/runtime_main.py:25-35, 82-115`; `frontend/src-tauri/src/tts_lifecycle.rs:22-23, 117-126, 290-312, 346-379`; `frontend/src-tauri/src/backend_lifecycle.rs:334-335`; `tts_runtime/standalone_parity.py:12-53`; `tts_runtime/fast_generation.py:1-5`.

## 2. Exact file locations

### Final production files

- Assistant completion and TTS handoff: `C:\Projects\Personal\AIFriends\frontend\src\composables\useChat.ts`
- TTS request lifecycle and full-reply parity mode: `C:\Projects\Personal\AIFriends\frontend\src\services\ttsService.ts`
- PCM HTTP consumer and Web Audio playback: `C:\Projects\Personal\AIFriends\frontend\src\services\tts\qwenPcmStreamingProvider.ts`
- Frontend request contract: `C:\Projects\Personal\AIFriends\frontend\src\api\client.ts`
- Backend TTS routes: `C:\Projects\Personal\AIFriends\backend\app\routers\tts.py`
- Backend-to-runtime proxy: `C:\Projects\Personal\AIFriends\backend\app\services\tts_proxy.py`
- Runtime HTTP API: `C:\Projects\Personal\AIFriends\tts_runtime\api.py`
- Runtime model, generation, sessions and cancellation: `C:\Projects\Personal\AIFriends\tts_runtime\service.py`
- Production adapter around the verified codec: `C:\Projects\Personal\AIFriends\tts_runtime\streaming_codec.py`
- Parity module loader: `C:\Projects\Personal\AIFriends\tts_runtime\standalone_parity.py`
- Generation compatibility exports: `C:\Projects\Personal\AIFriends\tts_runtime\fast_generation.py`
- Runtime process entry: `C:\Projects\Personal\AIFriends\tts_runtime\runtime_main.py`
- Tauri process owner: `C:\Projects\Personal\AIFriends\frontend\src-tauri\src\tts_lifecycle.rs`

### Verified benchmark implementation

- Demo/reference orchestration: `C:\AI\Qwen3-TTS\benchmark\demo_streaming_tts.py`
- Fast Talker: `C:\AI\Qwen3-TTS\benchmark\fast_talker.py`
- Fast Predictor: `C:\AI\Qwen3-TTS\benchmark\fast_code_predictor.py`
- Streaming codec: `C:\AI\Qwen3-TTS\benchmark\streaming_codec.py`
- Benchmark-only WinMM player: `C:\AI\Qwen3-TTS\benchmark\winmm_pcm_player.py`
- Voice prompt audio: `C:\AI\Qwen3-TTS\benchmark\clone_2.wav`

### Installed model and implementation files used to resolve implicit values

- Model: `C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base`
- Model config: `...\Qwen3-TTS-12Hz-1.7B-Base\config.json`
- Generation config: `...\Qwen3-TTS-12Hz-1.7B-Base\generation_config.json`
- Speech tokenizer config: `...\Qwen3-TTS-12Hz-1.7B-Base\speech_tokenizer\config.json`
- Installed Qwen generation implementation: `C:\AI\Qwen3-TTS\.venv\Lib\site-packages\qwen_tts\core\models\modeling_qwen3_tts.py`
- Installed 12 Hz decoder implementation: `C:\AI\Qwen3-TTS\.venv\Lib\site-packages\qwen_tts\core\tokenizer_12hz\modeling_qwen3_tts_tokenizer_v2.py`

Observed environment versions: `qwen_tts 0.1.1`, `transformers 4.57.3`, and `torch 2.12.0+rocm7.14.0`. Model loading still uses the PyTorch-compatible device string `cuda:0`.

## 3. Exact voice prompt and model

| Item | Final value | Source |
|---|---|---|
| Model/checkpoint directory | `C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base` | `tts_lifecycle.rs:23, 122-124`; `demo_streaming_tts.py:15` |
| Model type | `base` | model `config.json` (`tts_model_type`) |
| Voice audio | `C:\AI\Qwen3-TTS\benchmark\clone_2.wav` | `tts_runtime/service.py:24, 197-199`; demo line 16 |
| Voice audio size observed | 775,738 bytes | filesystem metadata; informational only |
| Reference mode | ICL voice clone, `x_vector_only_mode=False` | `service.py:214-218` |
| Device | `cuda:0` | `service.py:23, 126`; `tts_lifecycle.rs:492` |
| Weight dtype | `torch.bfloat16` | `service.py:124-129` |
| Attention implementation | `sdpa` | `service.py:124-129` |
| Evaluation mode | `self._model.model.eval()` | `service.py:130` |

No individual checkpoint filename or Hugging Face revision is selected in the final path: **Not present in final path**. The complete local model directory is passed to `Qwen3TTSModel.from_pretrained()`.

## 4. Exact REF_TEXT

The complete default text is:

```text
Okay. Yeah. I resent you. I love you. I respect you. But you know what? You blew it! And thanks to you.
```

It is byte-for-byte the same text construction in `tts_runtime/service.py:25-28` and `benchmark/demo_streaming_tts.py:19-22`.

Production permits `AIFRIENDS_TTS_REF_AUDIO` and `AIFRIENDS_TTS_REF_TEXT` overrides (`service.py:197-201`). No repository `.env` was found that changes them; see Unknowns for the limit of static verification.

The runtime creates exactly one prompt item, requires a non-null `ref_code`, then caches:

- the prompt item list used by the non-streaming API;
- the converted `voice_clone_prompt` dictionary used by root generation;
- tokenized `_build_ref_text(REF_TEXT)` as `ref_ids`;
- the prompt's `ref_code` tensor as `reference_codes` for codec context.

Source: `service.py:214-227`.

## 5. Exact generation parameters

These values come from the production `A_DEFAULT` and match the final benchmark demo:

| Parameter | Final PCM parity value |
|---|---:|
| `max_new_tokens` | `2048` |
| `do_sample` | `True` |
| `top_k` | `50` |
| `top_p` | `1.0` |
| `temperature` | `0.9` |
| `repetition_penalty` | `1.05` |
| `subtalker_dosample` | `True` |
| `subtalker_top_k` | `50` |
| `subtalker_top_p` | `1.0` |
| `subtalker_temperature` | `0.9` |
| seed | `1234` |
| language | exact string `Chinese` |
| `non_streaming_mode` passed to root generation | `True` |
| batch size | `1` |

Sources: `service.py:22, 29-45, 301-334`; `demo_streaming_tts.py:24-35, 42, 118-145`.

Additional values injected by the installed root model or required by parity patches:

| Parameter | Effective value / behavior |
|---|---|
| `min_new_tokens` | `2` |
| Talker `eos_token_id` | `2150` (`codec_eos_token_id`) |
| `suppress_tokens` | every ID `2048..3071` except `2150` |
| `output_hidden_states` | `True` |
| `return_dict_in_generate` | `True` |
| Talker cache | `use_cache=True`, `DynamicCache` |
| `num_beams` | `1` (Fast Talker rejects other values) |
| `num_return_sequences` | `1` (Fast Talker rejects other values) |
| Predictor steps | exactly `15` for 16 code groups |
| Predictor EOS | none; fixed-length Predictor generation requires `eos_token_id is None` |
| Predictor cache | `use_cache=True`, `DynamicCache` |

Sources: installed `modeling_qwen3_tts.py:2044-2063`; model `config.json:112-143`; `fast_talker.py:106-202, 273-303, 324-419`; `fast_code_predictor.py:14-28, 82-119, 195-233`.

Other common sampling controls such as `typical_p`, `min_p`, beam search controls, guidance scale, length penalty overrides, or arbitrary logits processors are **Not present in final path**.

## 6. EOS behavior

The generation stop token is the Talker's `codec_eos_token_id = 2150`, not the text-side `tts_eos_token_id = 151673`.

1. The installed root model supplies `eos_token_id=codec_eos_token_id` and suppresses the upper 1024 Talker vocabulary IDs except that EOS.
2. Fast Talker builds standard Transformers stopping criteria for that EOS.
3. After every sampled token it updates `unfinished_sequences`; generation exits when all sequences are finished.
4. The root model constructs complete 16-codebook frames, finds the first frame whose first codebook equals 2150, and truncates returned audio codes before that frame.
5. The streaming callback emits completed codec frames during the same generation. Production verifies that the streamed frame count equals the root model's returned, EOS-trimmed frame count.

Sources: model `config.json:9, 113`; installed `modeling_qwen3_tts.py:2044-2063, 2279-2291`; `fast_talker.py:192-202, 325-419`; `service.py:329-351`.

No separate custom EOS heuristic, silence detector, sentence stop, or timeout stop is used: **Not present in final path**.

## 7. Codec context and Streaming Codec

The verified codec path is `benchmark/streaming_codec.py`, imported unchanged by `tts_runtime/standalone_parity.py` and wrapped by `tts_runtime/streaming_codec.py`.

Exact context behavior:

- tokenizer type must be `qwen3_tts_tokenizer_12hz`;
- number of quantizers is 16;
- decode upsample rate is 1920 samples per generated code frame;
- `left_context_size` is discovered from the installed decoder method signature and is exactly 25 frames;
- initial context is the last 25 frames of the cached `clone_2.wav` reference codes;
- for each decode, the decoder receives `[rolling context + new frames]` in `[batch, quantizers, frames]` order;
- it discards `context_frames * 1920` samples from the decoded prefix;
- the rolling context is then replaced with the last 25 frames of the combined window.

Sources: `benchmark/streaming_codec.py:16-88`; installed tokenizer decoder `modeling_qwen3_tts_tokenizer_v2.py:886-896`; speech tokenizer `config.json` (`output_sample_rate=24000`, `decode_upsample_rate=1920`, `num_quantizers=16`).

`chunk_frames` is frozen to 8 in all final PCM layers:

- frontend sends 8;
- backend/runtime request schemas accept 1..32;
- `RuntimeManager.create_pcm_stream()` validates the request but deliberately sets `effective_chunk_frames = DEFAULT_CHUNK_FRAMES`;
- `QwenSynthesizer.stream_synthesize()` also constructs the pipeline with `DEFAULT_CHUNK_FRAMES`, not the caller value.

Sources: `ttsService.ts:70-71, 331-340`; `qwenPcmStreamingProvider.ts:10, 76-84`; `service.py:29, 627-661`; `api.py:37-40`.

## 8. Fast Talker

Initialization is exactly:

```python
FastTalkerPatch(self._root.talker)
patch.enable()
```

It monkey-patches `talker.generate`, uses a single active `capture_stream(callback)` scope, reproduces the official outer sampling loop with `DynamicCache`, and invokes the callback once per complete `[batch, 16]` codec frame. It enforces the exact Talker and Predictor sampling parameters listed above.

The feature defaults enabled and can be disabled only through `AIFRIENDS_TTS_FAST_TALKER`. Source: `service.py:229-242`; `benchmark/fast_talker.py:13-71, 273-303, 324-419`.

## 9. Fast Predictor

Initialization is exactly:

```python
FastCodePredictorPatch(
    self._root.talker.code_predictor,
    num_code_groups=self._root.talker.config.num_code_groups,
)
patch.enable()
```

The model config supplies 16 groups, so the Predictor performs exactly 15 sampled steps. It requires keyword-only `inputs_embeds`, a two-token prefill, `do_sample=True`, no EOS, `output_hidden_states=True`, `return_dict_in_generate=True`, and DynamicCache semantics. Sampling is `softmax` followed by `torch.multinomial` at each step.

The feature defaults enabled and can be disabled only through `AIFRIENDS_TTS_FAST_PREDICTOR`. Source: `service.py:229-242`; `benchmark/fast_code_predictor.py:11-28, 73-119, 181-280`.

## 10. PCM format and chunk structure

| Property | Final value |
|---|---|
| Sample rate | 24,000 Hz |
| Sample format | signed 16-bit little-endian (`s16le`, two bytes/sample) |
| Channels | 1 (mono) |
| Interleaving | conventional frame interleaving; trivial for mono |
| Codec samples per code frame | 1,920 |
| Code frames per normal codec chunk | 8 |
| Samples per full producer chunk | 15,360 |
| Bytes per full producer chunk | 30,720 |
| Tail chunk | 1..7 frames, therefore `3,840 * frame_count` bytes |

The benchmark codec produces float32 mono arrays. Production `HttpPcmSink` clips to `[-1, 1]`, scales negative samples by 32768 and non-negative samples by 32767, rounds, converts to NumPy `"<i2"`, and emits contiguous C-order bytes.

Sources: `tts_runtime/streaming_codec.py:14-56`; speech tokenizer config; `benchmark/streaming_codec.py:155-183`.

An HTTP/Fetch chunk is not guaranteed to preserve the 30,720-byte producer boundary. The frontend joins incomplete bytes, only consumes lengths aligned to `channels * 2`, and rejects a stream ending mid-frame. A future native consumer must likewise treat IPC transport boundaries separately from PCM frame boundaries.

## 11. Generation lifecycle

One final PCM-parity utterance has this lifecycle:

1. A completed Assistant reply is trimmed and enqueued once.
2. Frontend checks runtime readiness and streaming support.
3. One `/api/tts/stream` request is opened with one `session_id`.
4. Runtime creates one `PcmStreamSession` and one daemon generation thread.
5. The process-wide `_synthesis_lock` guarantees only one GPU synthesis at a time.
6. The seed is reset to 1234 on CPU and all CUDA-compatible devices.
7. The complete text is wrapped by `_build_assistant_text()` and tokenized once.
8. One `root.generate(...)` call runs with the cached voice prompt, `ref_ids`, `languages=["Chinese"]`, `non_streaming_mode=True`, and merged parity parameters.
9. Fast Talker emits each complete code frame to the codec pipeline while that single generation continues.
10. Codec worker batches eight frames, decodes with rolling 25-frame context, and emits s16le PCM.
11. At EOS, the pipeline flushes a possible final partial frame batch, finishes the PCM sink, and drains.
12. Runtime asserts streamed frame count equals returned frame count, logs metrics, sends the stream-end sentinel, and unregisters the session.
13. Frontend drains already scheduled Web Audio sources, then emits playback end.

There is no per-sentence model restart in this path.

## 12. Full-reply single-generation behavior

For a non-streaming chat response, `useChat.speakCompleteResponse()` calls `ttsService.speak(response.text)` only after the complete `AIResponse` is available. In PCM mode, `speak()` explicitly uses `[text.trim()]`, so `enqueue()` is called exactly once.

For streaming chat input, `startStreaming()` collects all text deltas into `pcmParityText`. In PCM mode it does not create an `IncrementalTtsSegmenter`. Only `complete()` enqueues the accumulated full text, exactly once, after `streamChatMessage()` has resolved and the Assistant draft has been finalized.

Therefore `sentenceQueue.ts` remains in the codebase but does not participate in final PCM parity. It only serves non-PCM paths.

Sources: `useChat.ts:40-51, 88-134`; `ttsService.ts:100-134, 170-240`.

The runtime API limits a single text request to 600 characters (`tts_runtime/api.py:18-38`; backend model mirrors the same limit). This is an HTTP-era boundary, not a model sampling parameter.

## 13. Streaming and playback lifecycle

There are two bounded queues/schedulers:

- Codec queue: `max(16, chunk_frames * 4)` code-frame items; with 8 frames this is 32 items. Each item carries a detached GPU frame and a CUDA ready event.
- Runtime HTTP-facing PCM queue: `queue.Queue(maxsize=8)`. `emit()` retries with 100 ms timeouts, providing backpressure and checking cancellation.

The backend proxy relays bytes without a deliberate audio startup buffer. Production playback uses Web Audio, not the benchmark WinMM player:

- an `AudioContext({ latencyHint: "interactive" })` is created/resumed at first playable PCM;
- each received aligned PCM block becomes an `AudioBuffer`;
- samples are converted from s16le to float channels;
- buffers are scheduled continuously at `max(currentTime + 25 ms, previousEnd)`;
- a 15 ms tolerance is used only to diagnose gaps/underruns;
- `drain()` waits until all `AudioBufferSourceNode` instances end.

Sources: `benchmark/streaming_codec.py:92-183`; `service.py:378-435`; `qwenPcmStreamingProvider.ts:10-12, 75-157, 158-310`.

The benchmark demo's WinMM `startup_buffer_ms=600` is not used by Production playback. It belongs only to `demo_streaming_tts.py` and `winmm_pcm_player.py`; do not migrate it as a Production constant.

## 14. Interrupt and cancellation

Interrupt is generation-scoped and verified end-to-end:

1. `TtsService.stop()` increments its generation identity, marks current state cancelled, cancels sentence segmentation if present, and aborts the active `AbortController`.
2. It calls all provider cancel methods and ends playback state.
3. `QwenPcmStreamingProvider.cancel()` sends `/api/tts/cancel` for every active session, stops/disconnects scheduled Web Audio sources, clears timers and state, resolves drain waiters, and closes the `AudioContext`.
4. Aborting Fetch also closes the backend relay. The backend relay's `finally` closes upstream HTTP and sends runtime cancellation.
5. Runtime `/cancel` calls `RuntimeManager.cancel_stream()`, which sets the session's `threading.Event`.
6. The generation callback checks this event at every emitted Talker frame; PCM emission and sink drain also check it. Cancellation raises or absorbs `GenerationCancelled`, ends the pipeline, emits the stream-end sentinel, and removes the session.

Generation cancellation therefore exists, but it is cooperative at generated-frame/PCM/queue boundaries. There is no separate GPU-kernel preemption or custom Transformers stopping criterion driven directly by the cancel event: **Not present in final path**.

Sources: `ttsService.ts:137-149`; `qwenPcmStreamingProvider.ts:188-218`; `backend/app/routers/tts.py:64-102`; `tts_runtime/api.py:105-181`; `service.py:389-435, 648-716`; `tts_runtime/streaming_codec.py:31-57, 87-114`.

## 15. Mute

Mute is a control-state operation, not PCM gain manipulation:

- `settings.ttsEnabled == false` prevents creation of new TTS speech sessions.
- Disabling TTS through settings or the tray immediately calls `ttsService.stop()`, so active generation and playback follow the interrupt path above.
- The tray checkmark stores the inverse (`tts_muted = !enabled`) and emits `desktop-tts-toggle-request` to the character frontend.
- The Python model process remains loaded; mute does not unload weights or alter generated PCM.

No zero-gain mixer, per-chunk muting, or volume DSP exists in the final PCM path: **Not present in final path**.

Sources: `useChat.ts:40-43, 97-106`; `desktopConversationCoordinator.ts:137-168`; `tray_manager.rs:15-19, 64-70, 179-184, 251-255`.

## 16. Request fields that do not alter Base PCM parity

- `speaker`: retained in frontend/backend contracts, but `RuntimeManager.create_pcm_stream()` resolves `DEFAULT_SPEAKER` and Base generation uses the cached clone prompt. It does not select another speaker.
- `language`: request field is retained, but RuntimeManager and root generation force exact `Chinese`.
- `style`: carried to the runtime request schema but not passed into `create_pcm_stream()` generation.
- `rate` and `pitch`: present in frontend `TtsProviderRequest`, but not serialized by `openTtsPcmStream()` and not present in the runtime PCM API.
- arbitrary `instruct`: not sent by the final frontend PCM request and not used by the PCM runtime.

Thus speaker/rate/pitch/style changes do not alter the frozen Base PCM waveform generation path.

## 17. Files recommended for migration

Migrate or preserve semantically, with parity-first changes only:

- `tts_runtime/service.py`: model loading, voice prompt cache, generation parameters, one-synthesis lock, session and cooperative cancellation. Remove HTTP-specific portions only after an IPC adapter exists.
- `tts_runtime/standalone_parity.py`: keep the verified loading contract during the first migration step, or replace it only by vendoring the exact three verified benchmark modules below.
- `tts_runtime/fast_generation.py`: keep initially because `service.py` imports this compatibility surface.
- `tts_runtime/streaming_codec.py`: production s16le sink and adapter.
- `tts_runtime/streaming_types.py`: cancellation and metrics contracts.
- Exact verified algorithm files: `benchmark/fast_talker.py`, `benchmark/fast_code_predictor.py`, and `benchmark/streaming_codec.py`. If moved under `workers/tts`, preserve their code and initialization parameters before any optimization.
- The model directory, Python environment, and `clone_2.wav` should remain external resources referenced by validated configuration; do not copy multi-gigabyte weights or the voice asset into source control.

Configuration that must migrate unchanged: model path, Python path/runtime environment, benchmark/parity module path or vendored module version, reference audio, exact REF_TEXT, device/dtype/attention implementation, all sampling values, seed, language, EOS behavior, 25-frame codec context, 8-frame chunks, and fast-patch enablement.

## 18. Files explicitly NOT recommended for migration

Do not copy these into AIFriendsNext's new TTS architecture:

- `tts_runtime/api.py`: FastAPI transport surface.
- `tts_runtime/runtime_main.py` as-is: Uvicorn/loopback HTTP and Tauri ownership are legacy transport/lifecycle concerns. Its logging and parent-watchdog ideas may be reimplemented behind the new worker boundary.
- `backend/app/routers/tts.py`, `backend/app/services/tts_proxy.py`, and backend TTS models: redundant FastAPI proxy layer.
- `frontend/src/services/ttsService.ts` and `frontend/src/services/tts/qwenPcmStreamingProvider.ts` as runtime code: Tauri/Web Audio/TypeScript orchestration does not belong in the native host. Use them as behavioral references only.
- `frontend/src/services/tts/sentenceQueue.ts`: explicitly bypassed by PCM parity.
- `frontend/src/services/tts/qwenLocalTtsProvider.ts`, WAV cache/storage, browser provider and browser fallback code: not the frozen PCM path.
- `frontend/src-tauri/src/tts_lifecycle.rs`: Tauri-specific process owner.
- `benchmark/demo_streaming_tts.py`: manual demo/benchmark entry, not Production.
- `benchmark/winmm_pcm_player.py`: benchmark playback with a 600 ms startup buffer, not Production playback.
- benchmark-generated WAV files, `__pycache__`, frontend `target`, `node_modules`, logs, and temporary artifacts.
- Any legacy lip-sync code: audio-driven lip sync is explicitly deferred.

## 19. Recommended AIFriendsNext migration boundary

AIFriendsNext already has `apps/character-host`, `apps/core`, `shared/protocol`, and `workers/tts`; no directory restructuring is needed.

Recommended ownership:

```text
apps/character-host
  - receives complete Assistant replies from the existing ConversationCoordinator
  - owns native audio device/playback and user-visible mute/interrupt commands
  - consumes raw 24 kHz mono s16le PCM plus lifecycle events
  - does not import Python or know Fast Talker/codec internals

apps/core
  - owns one TTS request/session lifecycle
  - starts/stops and monitors the Python worker
  - enforces one full reply -> one enqueue -> one generation
  - routes cancel/mute without changing Chat or CharacterRuntime

shared/protocol
  - versioned request, stream-header, PCM-frame, completion, error and cancel contracts
  - includes session ID, sample rate, channel count, sample format and payload length

workers/tts
  - owns Python/Qwen process and model lifetime
  - owns voice prompt cache, seed/sampling/EOS, Fast Talker, Fast Predictor and codec
  - emits PCM; never owns native HWND/rendering/playback
```

The best Windows IPC fit is a private, owner-created named pipe with explicit length-prefixed frames. Use small typed control messages (request/start/format/end/error/cancel acknowledgement) and binary PCM payload frames on the same framed protocol or a paired data pipe. Do not assume a pipe read equals a PCM chunk. This preserves streaming/backpressure and avoids reintroducing FastAPI, a browser frontend, or base64/audio files. IPC implementation remains a later phase.

The native CharacterHost should consume raw `s16le`, 24,000 Hz, mono PCM and schedule it continuously. It should validate format metadata once per session, maintain its own bounded playback queue, and discard stale session IDs after interrupt. The exact native audio API and buffer depth are intentionally not selected in Phase 0.

## 20. Migration invariants

The first executable migration must preserve all of the following before any tuning:

- one complete Assistant reply is enqueued once;
- one continuous `root.generate()` call per reply;
- Base voice clone with `clone_2.wav` and exact REF_TEXT;
- all A_DEFAULT values and seed 1234;
- `Chinese`, regardless of legacy UI language field;
- Talker EOS 2150 and matching suppression/stopping behavior;
- Fast Talker and Fast Predictor enabled with current targets and constraints;
- 16 code groups / 15 Predictor steps;
- 25 codec context frames initialized from reference codes;
- `chunk_frames=8`;
- 24 kHz mono s16le PCM;
- cooperative interrupt and stale-session rejection;
- mute stops current output and prevents new generation;
- speaker/rate/pitch/style do not silently begin altering Base PCM generation;
- no sentence-level generation, TTS tuning, chat streaming changes, or lip sync.

## 21. Unknowns and ambiguities

- Static source confirms defaults and override hooks, but cannot prove the exact process environment used during the manual acceptance run. No project `.env` was found. In particular, external values for `AI_FRIENDS_TTS_MODEL_PATH`, `AIFRIENDS_TTS_REF_AUDIO`, `AIFRIENDS_TTS_REF_TEXT`, `AIFRIENDS_TTS_BENCHMARK_DIR`, `AIFRIENDS_TTS_FAST_TALKER`, `AIFRIENDS_TTS_FAST_PREDICTOR`, and `VITE_TTS_PCM_STREAMING` are not persisted in the inspected source. The verified baseline supplied for this phase matches the code defaults and requires PCM parity enabled.
- The model is selected by directory, with no immutable checkpoint hash/revision in code. Exact model directory contents are external.
- The exact number of reference audio code frames is logged at runtime but not a source constant. Only the deterministic context rule (last 25 frames) can be established statically.
- HTTP and Fetch may split or coalesce producer PCM chunks. The 30,720-byte full producer chunk is deterministic before transport; observed network chunk sizes are not a stable contract.
- Production Web Audio uses a 25 ms scheduling lead but no fixed startup buffer. Choosing a native playback buffer depth is a future migration decision and must not be confused with the benchmark-only 600 ms WinMM default.
- The legacy runtime accepts at most 600 text characters through its HTTP schema. Whether the future IPC retains this transport-era limit requires a later product/engineering decision; Phase 0 does not change it.
- AIFriendsNext's future native audio API (WASAPI, XAudio2, or another Windows API) is not selected here.
