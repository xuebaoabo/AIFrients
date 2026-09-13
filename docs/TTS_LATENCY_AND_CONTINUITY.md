# TTS startup latency and playback continuity

## Scope

This change targets the first utterance after application startup, interruptions
inside an utterance, and sentence-level text/audio synchronization. It preserves
model selection and reuses the external Qwen generation/codec algorithms.

The current product priority is to prepare the complete reply before speech,
then play it without waiting for further generation. Completion, not a fixed
time limit, determines when playback may start. Reducing preparation toward
3–5 seconds is a later optimization target, not a current acceptance gate or a
guarantee for the current model. Long replies can take longer to prepare.

## Sentence synchronization

The worker splits at natural sentence boundaries, preserving punctuation and
text. Unusually long sentences still use the existing length limits. Before each
sentence's PCM, it sends an ordered UTF-8 `SpeechText` cue over IPC Version 3.
The native reader submits cues and PCM through the same FIFO. The player assigns
each cue its post-DSP sample position and delivers it to the UI only after the
device cursor has consumed audio from that sentence. A cursor stalled at the
next sentence's boundary does not advance the text.

The reply bubble shows the current sentence, stays visible during playback and
buffering, and remains for 1.5 seconds after completion. Cancellation hides it;
failure falls back to the complete text. Muted/unavailable speech continues to
show text directly. Dismissed bubbles ignore late cues. Conversation history
retains the full reply. Host and worker must be updated together for IPC v3.

Each sentence requires a new model prefill, so this alignment can increase
generation overhead. With complete-reply preparation, that overhead occurs
before playback. It may still affect prosody between sentences; sample-aligned
captions alone do not make independently generated sentences sound natural.

## Startup

Previously, the worker sent READY after loading the model and enabling the Fast
Talker/Predictor patches. It had not exercised the complete generation and PCM
decode path. It now runs a bounded, silent warmup before READY: a fixed sentence,
8-frame codec chunks, and at most 41 generation steps (up to 40 audio frames).
CustomVoice uses a supported speaker. Warmup PCM is discarded, and every real
request resets its random seed as before. A failed warmup follows the existing
initialization error path instead of advertising readiness.

This moves first-inference preparation into startup. It is not a reduction in
model-loading time: total time from launching the application must be measured
separately from the first request after READY. Requests made before READY retain
the existing behavior (speech is skipped).

## Playback: prepare the whole reply first

The default speech path (`PlaybackSettings.waitForCompleteReply = true`)
collects the complete reply before starting playback.
The worker can still generate and transfer individual sentence chunks, but
receiving the first PCM chunk no longer starts the device. Waiting for the
complete request avoids playback pauses caused by a later sentence or chunk
that has not been generated yet. Playback processing and device submission are
also completed with the device paused, before it is restarted. A failed device
submission fails the reply instead of starting a partly submitted response.
This applies to chat and voice preview. Text continues to advance one sentence
at a time using the actual playback cursor.

This moves generation waiting to the beginning; it does not make synthesis
faster. First audible speech now follows the total preparation time, not the
first-PCM time. Long replies can take materially longer to prepare. Cancellation
and request replacement must discard prepared audio and its caption cues; a
failed or cancelled generation must not start playing a partial reply.

The advanced `voice.playbackPrebufferMs` setting is retained for compatibility
with the old streaming path (`waitForCompleteReply = false`) and is disabled in
the sound mixer. It does not control the current default start time. The
existing adaptive recovery policy remains useful for that compatibility path:
it consolidates
supply gaps using observed arrival timing, with recovery capped at 3000 ms and
40 ms of tolerance for small timing jitter.

Complete preparation removes dependency on generation keeping up after speech
starts. It does not remove silence already present in generated audio, natural
sentence pauses, device/driver faults, or playback-thread scheduling stalls.
Actual audio and device progress still need to be checked for those problems.

## Diagnostics and acceptance

- Worker startup: `TTS warmup begin/end` records warmup elapsed time before READY.
- Each segment: `segment metrics` records first PCM, generation time, audio
  duration, RTF (generation seconds divided by audio seconds), and codec frames.
- Each request: `PCM stream summary` records first PCM, largest PCM arrival
  interval, and largest pipe-write duration without logging spoken text.
- Native playback: `UNDERRUN`, `rebuffer_ready wait_ms`, and `playback_complete`
  record recovery count and total/maximum measured recovery waits. These are
  scheduling diagnostics, not an acoustic measurement.
- `continuous_reply_ready` records total preparation wait, post-processing
  audio duration and the number of buffers queued before the device starts.
  `time_waiting_ms` is the preparation metric for the default complete-reply
  mode; first PCM alone is no longer its start-of-speech latency.

For device acceptance, restart the app and wait for voice readiness, speak one
short sentence and then repeat it. Record startup time, first PCM after READY,
complete preparation time and first audible speech separately. Follow with a
longer reply that crosses a segment boundary. Verify that no speech or sentence
caption appears before preparation completes, and that generation supply gaps
do not interrupt playback. Test cancellation both before and after speech
starts, generation failure, and a replacement short utterance; old audio and
captions must not leak into the next request. Inspect actual audio alongside the
counters. An RTF above 1 now increases preparation time rather than necessarily
causing mid-reply starvation.

## Generation optimization and local measurements

The production Predictor adapter omits the all-ones attention mask only inside
the verified Fast Predictor generation loop. That loop creates its own unpadded
inputs. Other forward calls, other threads, disabled patches, and exception exit
retain the original behavior. This avoids repeated GPU-to-CPU mask checks.

Silent local probes used AMD Radeon 8060S, Torch 2.12.0+rocm7.14.0 and eight-frame
chunks. A 1.7B Base cold request produced its first PCM in 3.615 seconds; a fresh
process with the new 4.535-second warmup produced its first real PCM in 1.081
seconds. Model initialization was separately 32.20 and 19.58 seconds, illustrating
cache/load variability. Do not interpret these as a guaranteed speedup or as
application-launch-to-speech measurements.

In a same-process four-run Predictor mask A/B, all generated PCM SHA256 hashes
matched exactly. The two A/B pairs reduced total generation time by 23.4% and
4.7%; load/initialization drift affects timing. Optimized RTF was still 1.155 and
1.220 on this short input. A separate warmed 0.6B CustomVoice probe had RTF 1.412.
These measurements do not establish uninterrupted real-time synthesis on this
machine. The current full-preparation approach does not require it; improving
generation speed still directly reduces the user's wait before speech. Raw
timing reports and the local reproduction script are under
`build/tts-latency-validation/`.

## Automated checks

`AIFriendsPcmPlayerContinuityTests` links the real player and DSP to an in-memory
WinMM device. It verifies no playback before completion, all audio queued before
restart, ordered sentence cues at the device cursor, late-packet rejection,
cancel/replacement during a blocked device write, empty audio, and whole-reply
failure on Open/Pause/Prepare/Write/Restart errors. It cannot play real audio.

`python -m unittest discover -s workers/tts/tests -v` verifies silent bounded
warmup, CustomVoice selection, READY/error ordering, and preservation of the real
generation limit, sentence cue ordering, cancellation and Predictor patch scope.
The CMake target `AIFriendsPcmSpeechTimelineTests` checks sentence boundaries,
stalled progress, delayed observations and request reset.
`AIFriendsPcmBufferingPolicyTests` exercises
speed-aware thresholds, short tails, reset, minor jitter, and a deterministic
slow-producer trace. On that synthetic trace, recovery reduces interruptions
from 11 to 2; it does not eliminate the producer's audio shortfall.
