# Multimodal sessions, agents and events

Proposed event contract for the [multimodal library](architecture.md). A conversation can outlive a dialog, a character and an individual request.

## Inside the library

```mermaid
flowchart TB
    Host["Host application"]
    Host <--> API["Public interface<br/>Commands and subscriptions<br/>Snapshots and stream handles"]
    subgraph Control["Control plane"]
        direction TB
        Queue["Ordered input queue"] --> State["Session state machine"]
        State --> Ops["Operation and stream lifecycle<br/>Cancellation and errors"]
    end
    subgraph Data["Data plane"]
        direction TB
        Content["Text deltas and audio frames<br/>Images and metadata"]
        Content <--> Buffers["Bounded buffers<br/>Ordering and timing"]
    end
    subgraph Integration["Integration layer"]
        direction LR
        Backend["IAgentBackend"]
        Audio["OpenAI Audio client"]
    end
    API <-->|Commands and events| Control
    API <-->|Stream handles| Data
    Control <-->|Commands and events| Integration
    Data <-->|Content| Integration

    style Control fill:#f2fcf9,stroke:#168270,color:#0d4138
    style Data fill:#eff6ff,stroke:#3973b7,color:#183552
```

The **control plane** records discrete facts. For example, `SpeechStarted` identifies an utterance and the point in the capture stream where speech began. The **data plane** carries the microphone samples, including samples that preceded detection. A slow audio consumer must leave cancellation responsive.

Open a stream with its modality, format and parent operation. Use sequence numbers for order and timestamps relative to a shared session clock for synchronization. A text delta event can contain a small span directly. Reference larger chunks through stream handles. An image can be a single finite attachment to a turn. Future video can reuse the timed stream contract.

Bound queues by bytes or media duration. Signal backpressure to writers, resume when capacity returns and fail the affected stream on unrecoverable overflow. Keep the control queue available for stop and error events. End of input closes the writer. Playback drains buffered samples separately. Cancellation discards them immediately.

## Ownership

| Owner | Authority |
|---|---|
| Agent backend | Conversation history, model context, tool calls, retries and any durable memory |
| Interaction controller | Active conversation and run IDs, logical capture ownership, cancellation and a read-only session snapshot |
| Stream processing | Ordered input and output, bounded buffers, [audio conversion and amplitude analysis](speech.md#audio-processing), optional transcription and synthesis |
| Host application | Device access, local commands, playback clock and presentation |
| Character controller | Activity, independent emotional expression and mapping to available avatar actions |
| Avatar engine | Model resources, animation and drawing |

## Agent backends

```mermaid
flowchart TB
    Session["Multimodal session"] <-->|Commands, events and streams| Port["IAgentBackend"]
    Port --> BuiltIn["Built-in agent"]
    Port --> Framework["Framework adapter<br/>e.g. LangGraph"]
    Port --> External["External agent adapter"]
    Port --> Custom["Host implementation"]
    BuiltIn --> Chat["OpenAI-compatible chat<br/>and MCP tools"]
    Framework --> Runtime["Agent runtime"]
    External --> Remote["Remote agent service"]
    Custom --> Logic["Native application logic"]
```

Each conversation uses one backend. These profiles illustrate possible capability declarations. Query the selected implementation before accepting a turn.

| Capability | Text agent | Multimodal agent | Native voice agent |
|---|---|---|---|
| Text input and output | Yes | Yes | Optional |
| Image input | No | Yes | Optional |
| Audio input and output | No | Optional | Yes |
| Tool execution | Optional | Optional | Optional |
| Persistent memory | Optional | Optional | Optional |

1. **Open or resume.** Bind the conversation ID, query input and output capabilities independently and read the initial snapshot. Declare support for remote cancellation, streaming, committed text and resumption separately.
2. **Submit.** Validate all parts of the turn and the requested output. Select a [route](architecture.md#routing-a-turn) before sending content. A native audio path bypasses the corresponding speech service. Accompanying transcripts provide captions. A speech-only host can omit the backend.
3. **Observe.** Map provider callbacks to correlated message, tool, stream and run events. Expose enough state to rebuild a view without copying the backend's private context into the controller.
4. **Cancel or close.** Invalidate local operations immediately, request remote cancellation where available and detach on close. Selecting another backend starts a new conversation.

Extract the current OpenAI-compatible chat and MCP loop as the first backend. For a local backend the history can stay in memory. A remote backend accepts a conversation ID and new input, and supplies snapshots and events. Only the selected backend may continue a tool turn. Reopening chat reads a snapshot. Switching avatar models preserves the active run, tool calls and audio position.

Consider [LangGraph persistence](https://docs.langchain.com/oss/python/langgraph/persistence) behind this interface if conversations need durable checkpoints or resumption after a crash. The desktop stays independent of the backend's memory format.

## Concurrent output

The controller orders state changes within a session. Generation, tool execution and playback can still run concurrently. In the [eclipse example](architecture.md#background-and-purpose), the session can observe all three activities in one turn.

| Event | What the user experiences | Work still in progress |
|---|---|---|
| `ToolCallStarted` | The avatar shows its thinking animation. | The drawing tool runs while the agent generates the explanation. |
| `TextCommitted` followed by `PlaybackStarted` | The avatar speaks the first sentence. | The agent continues writing while the tool draws. |
| `ToolCallCompleted` and an image ready for display | The illustration appears while the avatar speaks. | Playback continues without restarting. |

An explanation of the eclipse can start immediately. A reference to a specific label in the drawing must wait until the image is visible. Even if the backend pauses generation during a tool call, the host can keep playing previously committed speech. If the user interrupts, stop playback and discard late output from that turn, including an image that finishes rendering after cancellation.

## Commands, events and state

> [!NOTE]
> These specifications inform the design. Adopting their concepts requires no new runtime dependency.
>
> | Reference | Concept | Application in Live2Desktop |
> |---|---|---|
> | [AG-UI](https://docs.ag-ui.com/concepts/events) | Separate run, message and tool lifecycles | Ending a message can leave a run waiting for tools. |
> | [SCXML](https://www.w3.org/TR/scxml/) | Concurrent state regions and ordered transitions | Generation can end while playback continues. Finish one transition before processing the next event. |
> | [CloudEvents](https://github.com/cloudevents/spec/blob/main/cloudevents/spec.md) | Source-scoped event identity | Deduplicate by source and event ID, even after reconnection. |

A command requests work. An event records an observation. The controller processes one input at a time, updates the state, publishes a snapshot and then issues effects. Queue callbacks until the current transition finishes. Workers deliver typed C++ values to this queue. Keep Qt signals, HTTP payloads and provider event names in adapters. Check session and operation IDs before applying a transport callback.

```mermaid
flowchart TB
    Command[User command] --> Queue[Ordered input queue]
    Queue --> Transition[Apply one transition]
    Transition --> Snapshot[UI and character state]
    Transition -->|Service command| Adapter[Backend or audio adapter]
    Adapter -->|Observed event| Queue
```

Use a closed set of payload types, for example `std::variant`. Give each event a source and event ID. Include a conversation ID and run ID for agent events, an operation ID for capture or speech, and an utterance, message, tool call or segment ID where relevant. Ordered deltas also carry a sequence number within their stream. A recording can start before a run exists. A local `/say` needs only a speech operation.

| Command or trigger | Observed events | Transition rule |
|---|---|---|
| `StartCapture`, `StopCapture` | `CaptureStarted`, `CaptureStopped`, `CaptureFailed` | Only the owning input can stop capture. In push-to-talk mode, stopping capture closes the utterance. |
| Voice activity detection | `SpeechStarted`, `SpeechStopped` | Mark speech boundaries within an active capture. Automatic mode can close an utterance while capture continues. |
| Transcription | `TranscriptPartial`, `TranscriptFinal`, `TranscriptionFailed` | Preview partials. Submit one nonempty final per utterance through the typed input path. Ignore late results from invalidated captures. |
| `SubmitText` or a multipart turn | `RunStarted`, `MessageStarted`, `TextDelta`, `TextCommitted`, `MessageCompleted` | Show provisional content. Only committed, user-facing text can enter the speech queue. |
| Stream producer | `StreamOpened`, `StreamCompleted`, `StreamFailed`, `StreamCancelled` | Scope each stream to one operation and accept exactly one terminal event. |
| Agent requests tools | `ToolCallStarted`, `ToolCallCompleted`, `ToolCallFailed` | Correlate by call ID. Record one outcome per call. After the batch settles, the backend resumes dependent work exactly once. |
| Run ends | `RunCompleted`, `RunFailed`, `RunCancelled` | Close generation once. Successful completion flushes the last speakable text. Audio may still be playing. |
| `SynthesizeSegment` | `SegmentReady`, `SynthesisFailed` | Readiness means playable samples exist. Queue them in segment order. |
| Output device | `PlaybackStarted`, `PlaybackDrained`, `PlaybackStopped`, `PlaybackFailed` | Speaking follows device playback. Clear mouth input on drain, stop or failure. |

`TextCommitted` is an application guarantee about a specific span. A backend can mark a span as safe to speak through an explicit final-answer channel even while a tool is running. An adapter can also derive it from a completed assistant reply without tool calls. For a text-only response with tools disabled, the built-in adapter can commit visible spans incrementally when the provider separates reasoning and guarantees append-only output. A generic text delta or message end alone cannot make this guarantee.

An event envelope identifies the session and source. A stream event also identifies the stream, operation and modality. A single turn can open several streams. Cancelling it invalidates them together.

## Ordering and interruption

- Accept an event only for the current operation and a legal phase. Drop duplicate source/event ID pairs and repeated sequence numbers. On a gap, pause that stream and request a snapshot or fail the operation if the backend cannot recover it. Never replay speech or tool effects from a snapshot.
- Track generation, capture, synthesis and playback separately. A run can finish before playback drains. Segment two can be synthesizing while segment one plays.
- On interruption invalidate the old run and speech IDs first. Cancel pending work, discard queued audio and reset lip sync. Start the microphone once local output has stopped. A fresh capture does not wait for a remote cancellation acknowledgment.
- Preserve completed conversation history. Mark any already presented or spoken portion of a cancelled answer as interrupted. A tool that already ran can have external effects. Retain its outcome in the backend and avoid automatic retries.

```mermaid
sequenceDiagram
    participant U as User
    participant C as Controller
    participant A as Agent
    participant P as Audio
    U->>C: Submit text
    C->>A: Start run 12
    A-->>C: Text committed for run 12
    C->>P: Speak segment 1 of speech 7
    P-->>C: Playback started for speech 7
    U->>C: Start capture
    C->>C: Invalidate run 12 and speech 7
    C->>A: Cancel run 12
    C->>P: Stop and flush speech 7
    P-->>C: Output stopped for speech 7
    C->>P: Start capture 8
    A-->>C: Late delta for run 12
    C->>C: Ignore stale delta
```

Keep the stopped output ID only for acknowledging the pending stop. All content for that ID is stale.

## Character behavior

Show listening during a push-to-talk recording or a detected live utterance. An open microphone between utterances leaves the avatar free to speak or think. Otherwise show speaking during audible playback, thinking during outstanding transcription, generation, tool work or synthesis, then idle. An emotion such as happiness can persist through all four activities. A short failure reaction can overlay the current activity. Fall back to supported actions when an expression is missing. Read [playback amplitude](speech.md#playback-and-lip-synchronization) from the audio stream at the position reported by the host. Pass that value to the renderer and keep PCM samples off the event queue.
