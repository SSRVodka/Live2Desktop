# Speech services and playback

Proposed design for the [desktop architecture](architecture.md). Recognizers and synthesizers may run on the same machine or on different hosts. Each has its own endpoint, model, capability settings and timeout. Keep inference libraries, model loading and provider-specific parameters in the service.

## Provider-independent speech contract

Use the OpenAI Audio API as the baseline HTTP contract for transcription and synthesis. Configure the two endpoints independently in [host settings](configuration.md#proposed-schema). A native audio agent can handle either direction directly. Use returned transcripts as captions and skip synthesis when the agent already supplies audio. Run speech models in the service so the desktop has no recognizer dependency.

| Operation | Request | Result |
|---|---|---|
| [Transcribe a recording](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/methods/create) | `POST /v1/audio/transcriptions` with multipart WAV `file` and `model` | JSON `text` for a completed utterance |
| [Synthesize a segment](https://developers.openai.com/api/reference/resources/audio/subresources/speech/methods/create) | `POST /v1/audio/speech` with JSON `input`, `model`, `voice` and `response_format: "wav"` | WAV bytes for the output queue. Request WAV explicitly because OpenAI defaults to MP3. |

Treat each configured URL as a complete endpoint. Send recording bytes so the service needs no access to desktop files. Accept short utterances such as “yes” and “好”. Move conversion off the UI thread. Use loopback for local services by default. Remote processing requires explicit configuration, protected transport and access control. Never silently redirect microphone data to another provider.

### Optional capabilities

Check each deployed service and model separately. Support for the two HTTP routes establishes only the baseline. With the proposed pipeline, the desktop can overlap generation and playback by sending one committed segment per request.

| Capability | Adapter behavior |
|---|---|
| [Stream text from a recording](https://developers.openai.com/api/reference/resources/audio/subresources/transcriptions/streaming-events) | Upload the recording with `stream=true`. Read server-sent events (SSE) for transcript deltas and completion. The recording has already been captured. |
| [Transcribe a live microphone](https://developers.openai.com/api/docs/guides/realtime-transcription) | Use a Realtime transcription session, for example over WebSocket. Append audio frames as they arrive. Map each committed input item to an utterance by `item_id`, since completions can arrive out of order. |
| [Stream synthesized audio](https://developers.openai.com/api/docs/guides/text-to-speech) | Read audio bytes as they arrive from the speech endpoint. Prefer PCM or WAV where supported. Decode SSE only when explicitly requested and supported. Each request still supplies a complete text segment. |

### Voice activity detection

OpenAI exposes voice activity detection (VAD) within transcription and Realtime. There is no documented standalone `/v1/audio/vad` route. Keep three decisions separate.

- **Push-to-talk** uses the user's start and stop commands. It works with the baseline HTTP routes and needs no VAD.
- **Recorded audio** can use `chunking_strategy=auto` or a supported `server_vad` configuration to split the file during transcription. Internal chunks belong to the same utterance.
- **Live audio** can use [Realtime turn detection](https://developers.openai.com/api/docs/guides/realtime-vad) on compatible models. Map `input_audio_buffer.speech_started` and `input_audio_buffer.speech_stopped` to activity events. For models requiring manual commits, let push-to-talk or an optional local detector decide when to commit. Choose one authority for each utterance boundary.

A speech boundary, microphone shutdown and transcript completion are distinct [interaction events](interaction.md). Submit only a nonempty final transcript once per utterance. If silence must stay on the device, detection must occur locally before upload.

## Audio processing

The library owns the audio path from captured samples to agent input and from agent output to playable samples. Keep this module optional so text-only applications can build and run without audio libraries. The first implementation handles raw PCM and PCM in WAV containers in memory. It requires no FFmpeg executable, converter subprocess or temporary audio file. Additional codecs can use a separate in-process adapter later.

```mermaid
flowchart TB
    Mic["Host microphone"] -->|PCM and capture format| Input
    Input["Convert for the input route"] --> WAV["Prepare WAV upload"]
    Input --> Live["Stream PCM frames"]
    WAV --> STT["Recorded transcription"]
    Live --> Realtime["Live transcription"]
    Live --> Agent["Native audio agent"]
    Agent --> Decode["Read WAV or raw PCM"]
    TTS["Speech synthesis"] --> Decode
    Decode --> Convert["Convert for the output device"]
    Convert --> Queue["Bounded PCM buffer"] --> Device["Host speaker"]

    classDef audio fill:#e1f6ef,stroke:#168270,color:#0d4138
    class Input,WAV,Live,Decode,Convert,Queue audio
```

Green boxes show processing inside the library.

| Owner | Responsibility |
|---|---|
| Host | Open the microphone and speaker, report their actual formats, supply captured frames, consume playback frames and acknowledge stops. |
| Audio streams | Decode and encode WAV, convert sample formats, resample, mix channels and track the timing of queued frames. Keep conversion off the UI thread and device callbacks. |
| Protocol adapters | Declare the service format, prepare HTTP or Realtime messages and pass audio bytes to and from the stream. Native audio skips the corresponding speech service but can still need format conversion. |
| Interaction controller | Choose the route, track operation IDs and handle completion, failure and interruption through [typed events](interaction.md#commands-events-and-state). |

### Format and stream rules

- Describe each stream by sample rate, channel layout and sample representation. For raw PCM, agree on the format before the first frame. For WAV, read the header incrementally. Preserve matching PCM unchanged. Convert only where source and destination differ.
- A microphone may supply 48 kHz stereo while recognition expects 16 kHz mono. A voice agent may return 24 kHz mono for a 48 kHz stereo device. Negotiate the two directions independently. The recognition rate has no bearing on playback.
- Retain incomplete frames and resampler state across chunks. Timestamp output by frame position. On normal completion, flush delayed samples once. A malformed header, unsupported encoding or truncated frame fails the affected stream once and leaves text interaction available.
- Bound pending audio by duration or bytes. Apply backpressure before accepting more frames. On cancellation, invalidate the operation, discard buffered samples and converter state, and tell the host to flush the device. Resume capture after the host acknowledges the stop.

## Where latency accumulates

Today the [recorder](../../src/modules/audio/audio_recorder.cpp) runs FFmpeg synchronously after capture. [Session::reply](../../src/core/session.cpp) waits for the entire response before requesting speech. The [TTS client](../../src/modules/tts/client.cpp) then waits for HTTP completion and launches FFmpeg to write a playback file. Both conversions force 16 kHz mono. Streaming text alone leaves these waits in place.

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

## Delivery sequence

1. **Stream text into sentence-sized HTTP requests.** Consume only spans allowed by the [interaction contract](interaction.md). Keep incomplete markup and multibyte characters across deltas. Exclude reasoning, tool payloads and fenced code. Split on Chinese and English sentence boundaries, protecting decimals, abbreviations and URLs. If punctuation is slow, use a bounded wait and a safe phrase boundary within committed text. Flush the last span on successful completion. During [concurrent tool calls](interaction.md#concurrent-output), speak only text the backend explicitly commits for the user. Defer ambiguous text until the backend confirms it.
2. **Overlap synthesis and playback.** Use one speech operation per utterance with increasing segment numbers. Synthesize the next segment while playing the previous one. Bound queued audio by duration and limit outstanding requests. Pause submission when full. Play only contiguous segments. On a failed segment, stop the utterance and retain the readable reply. Never restart already played audio.
3. **Consume incremental audio when supported.** Feed decoded chunks to one continuous PCM output, using the negotiated sample rate and channel layout. A small prebuffer absorbs jitter. Start playback as soon as enough frames are available, even if the HTTP response is still open.
4. **Consider incremental text input separately.** A server can return audio chunks while requiring complete input text for each request. Enable a persistent bidirectional session only if the selected server documents text append, flush and cancellation semantics.

```mermaid
sequenceDiagram
    participant A as Agent
    participant C as Controller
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

Initial engineering targets are under 800 ms from first speakable segment to audible output on a warm local backend, under 150 ms from interruption to silence and under 80 ms of lip-sync error. These are proposed targets pending measurements. Test slow and out-of-order responses, cancellation between segments, a late audio chunk, and switching characters during playback.
