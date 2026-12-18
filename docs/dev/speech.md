# Speech, listening and playback

[libagent](libagent.md#speech-listening-and-physical-tools) coordinates playback, capture and conversion. Live2Desktop supplies the microphone, speaker and Qt HTTP and WebSocket adapters through `SessionServices`. The model sees neither speech nor listening in its tool catalog. See [desktop settings](configuration.md#current-desktop-build).

## When speech and listening start

The built-in Chat Completions transport treats streamed text as provisional while it advertises tools. A later chunk may turn the response into a tool call. With the default history tool enabled, speech therefore waits for a confirmed final answer. For phrase-by-phrase playback on this transport, disable `tools.history_search.enabled` and leave skills, MCP and other tools off. Providers that can commit text explicitly can start playback while tools run.


| Trigger | Coordinator behavior |
|---|---|
| Committed answer text | When speech and `auto_speak` are enabled, queue each new speakable span once. A complete answer follows the same rule as streamed text. |
| Manual speech command | With speech enabled, speak the supplied text independently of automatic speech and generation. Live2Desktop exposes this through `/say`. |
| Native audio output | Play the returned audio once. Use its text as captions and suppress duplicate synthesis. |
| Record button, hotkey or host request | Check availability first. Stop and flush playback before opening the microphone. |
| Final transcript | Submit one nonempty utterance when generation is enabled. Otherwise show the transcript. Voice input cannot execute local slash commands. |
| User stops speech | Stop playback, discard queued segments and clear lip sync. Preserve the answer and any continuing generation. |

A voice boundary, the end of capture and a final transcript are separate [session events](interaction.md#event-identities). Device activity and partial transcripts never initiate a new capture. A registered gesture or motion tool can run while the agent speaks, with its own action ID and interruption policy.

## Provider-independent speech contract

Use the OpenAI Audio API as the baseline HTTP contract for transcription and synthesis. Configure the two endpoints independently in [agent settings](configuration.md#speech-and-listening). When a model handles a direction directly, skip the corresponding service. Speech inference runs in the selected service.

| Operation | Request | Result |
|---|---|---|
| [Transcribe a recording](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/methods/create) | `POST /v1/audio/transcriptions` with multipart WAV `file` and `model` | JSON `text` for a completed utterance |
| [Synthesize a segment](https://developers.openai.com/api/reference/resources/audio/subresources/speech/methods/create) | `POST /v1/audio/speech` with JSON `input`, `model`, `voice` and `response_format: "wav"` | WAV bytes for the output queue. The adapter requests the format selected for playback. |

Treat each configured URL as a complete endpoint. Send recording bytes so the service needs no access to desktop files. Accept short utterances such as “yes” and “no”. Move conversion off the UI thread. Use loopback for local services by default. Remote processing requires explicit configuration, protected transport and access control. Never silently redirect microphone data to another provider.

### Optional capabilities

Check each deployed service and model separately. Support for the two HTTP routes establishes only the baseline. The coordinator can overlap generation and playback by sending one committed segment per request.

| Capability | Adapter behavior |
|---|---|
| [Stream text from a recording](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/streaming-events) | Upload the recording with `stream=true`. Read server-sent events (SSE) for transcript deltas and completion. The recording has already been captured. |
| [Transcribe a live microphone](https://developers.openai.com/api/docs/guides/realtime-transcription) | Use a Realtime transcription session, for example over WebSocket. Append audio frames as they arrive. Map each committed input item to an utterance by `item_id`, since completions can arrive out of order. |
| [Stream synthesized audio](https://developers.openai.com/api/docs/guides/text-to-speech) | Read audio bytes as they arrive from the speech endpoint. Prefer PCM or WAV where supported. The synthesis adapter accepts binary audio responses. Each request still supplies a complete text segment. |

### Voice activity detection

Voice activity detection (VAD) can identify boundaries during an explicitly started recording. Choose the boundary source for each capture mode.

- **Push-to-talk** uses the user's start and stop commands. It works with the baseline HTTP routes and needs no VAD.
- **Recorded audio** services may support `chunking_strategy=auto` or a supported `server_vad` configuration to split the file during transcription. The transcription adapter uploads a single utterance and leaves chunking to the service.
- **Live audio** can use [Realtime turn detection](https://developers.openai.com/api/docs/guides/realtime-vad) on compatible models. Map `input_audio_buffer.speech_started` and `input_audio_buffer.speech_stopped` to activity events. For models requiring manual commits, use push-to-talk. Each capture ends after one utterance. Choose one authority for each utterance boundary.

For native audio input, send frames directly to the model provider. Treat an accompanying transcript as a caption so the same utterance cannot start a second run.

## Audio processing

The optional audio module converts samples in memory. It handles mono and stereo signed 16-bit and float 32-bit little-endian PCM at 8 to 192 kHz. The transcription adapter prepares 16 kHz mono WAV recordings or 24 kHz mono PCM for a live connection. Conversion requires no external program or temporary audio file.

```mermaid
flowchart TB
    Mic["Host microphone"] --> Input["Convert input PCM"]
    Input --> Upload["WAV upload or live frames"]
    Upload --> STT["Transcription service"]
    STT -->|Final text| Session["Session"]
    Input -->|Native audio| Provider["Model provider"]
    Session <-->|Text| Provider
    Session -->|Committed or manual text| TTS["Synthesis service"]
    Provider -->|Native audio| Decode["Decode and convert"]
    TTS --> Decode
    Decode --> Queue["Bounded PCM buffer"] --> Device["Host speaker"]
    Device -->|Playback position| RMS["Amplitude for current frame"]
```

| Owner | Responsibility |
|---|---|
| Host | Open the microphone and speaker, report formats, supply captured frames, consume playback frames and acknowledge stops. |
| Audio streams | Decode and encode WAV, resample, mix channels and track queued frames. Keep conversion off the UI thread and device callbacks. |
| Service adapters | Prepare HTTP or Realtime messages and exchange bytes in the negotiated format. |
| Physical coordinator | Select the route, track operation IDs and report completion, failure and interruption through [typed events](interaction.md#commands-events-and-state). |

### Format and stream rules

- Describe each stream by sample rate, channel layout and sample representation. For raw PCM, agree on the format before the first frame. For WAV, read the header incrementally. Preserve matching PCM unchanged. Convert only where source and destination differ.
- A microphone may supply 48 kHz stereo while recognition expects 16 kHz mono. A model may return 24 kHz mono for a 48 kHz stereo device. Negotiate the two directions independently. The recognition rate has no bearing on playback.
- Retain incomplete frames and resampler state across chunks. Timestamp output by frame position. On normal completion, flush delayed samples once. A malformed header, unsupported encoding or truncated frame fails the affected stream once and leaves text interaction available.
- Bound pending audio by duration or bytes. Apply backpressure before accepting more frames. On cancellation, invalidate the operation, discard buffered samples and converter state, and tell the host to flush the device. Resume capture after the host acknowledges the stop.

## Where latency accumulates

Measure the time from a committed span to the first audible sample separately from model generation time. The interval includes phrase segmentation, the service response, conversion and device buffering. A complete WAV sent in one block delays playback until that block arrives.

### Playback and lip synchronization

```mermaid
flowchart TB
    Buffer[Ordered PCM buffer] --> Device[Host audio output]
    Buffer --> Envelope[Amplitude by sample range]
    Envelope --> Sample[Select current amplitude]
    Device -->|Playback position| Sample
    Sample --> Mouth[Avatar mouth]
```

The library computes optional RMS amplitude over the converted output frames. Match each value to the frame range the device has played, accounting for output latency. A silent range yields zero. Drain, stop or failure clears the override so avatar animation can resume. Switching characters keeps the playback clock.

### Latency comparison

| Playback strategy | When synthesis starts | When playback starts |
|---|---|---|
| Complete reply | After generation finishes | After decoding the full reply |
| Sentence requests over HTTP | When the first sentence is committed | Once the first segment is decoded, while later sentences can still be generated |
| Incremental audio | When the first speakable span is committed | Once the buffer holds enough samples to start, while more audio arrives |

## Playback sequence

1. Reconcile streamed deltas with committed text ranges. Exclude reasoning, fenced code and tool payloads. If a provider can commit part of an answer during tool execution, begin speech immediately. Otherwise wait until the text is final.
2. Split committed text at sentence boundaries. Use a timed phrase check for long sentences and flush any unsent remainder on completion. A complete reply goes through the same segmentation step. Mark the final span consumed so completion cannot trigger a second reading.
3. Queue up to 64 pending segments under one speech operation. Request segments serially. Start the next request while the preceding audio plays. Feed one PCM output device incrementally and stop reading the response when the two-second playback buffer reaches its limit.
4. On error, stop that utterance and keep the readable answer. On interruption, clear pending audio and reset the device before opening the microphone. A separate text-append protocol would require a provider that supports it.

```mermaid
sequenceDiagram
    participant A as Session
    participant C as Physical coordinator
    participant T as HTTP speech service
    participant P as Output queue
    A-->>C: Committed sentence 1
    C->>T: Synthesize 1
    A-->>C: More answer text
    T-->>C: WAV 1
    C->>P: Start segment 1
    A-->>C: Committed sentence 2
    C->>T: Synthesize 2 during playback
    A-->>C: Run completed
    T-->>C: WAV 2
    C->>P: Append segment 2
    P-->>C: Playback drained
```

## Measurements

Compare identical short, long and mixed Chinese/English inputs on the same hardware. Report cold and warm runs separately, including recognition errors, time from end of recording to final transcript, memory use and playback underruns. Record end-to-end time from submission to audible speech as well as time spent waiting for a committed span.

Initial engineering targets are under 800 ms from first speakable segment to audible output on a warm local service, under 150 ms from interruption to silence and under 80 ms of lip-sync error. These are proposed targets pending measurements. Test slow and out-of-order responses, cancellation between segments, a late audio chunk, and switching characters during playback.
