# Multimodal sessions, agents and events

Event contract for the [multimodal library](architecture.md). A conversation can outlive a dialog, a character and an individual request.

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
        Audio["OpenAI codecs and host I/O"]
    end
    API <-->|Commands and events| Control
    API <-->|Stream handles| Data
    Control <-->|Commands and events| Integration
    Data <-->|Content| Integration

    style Control fill:#f2fcf9,stroke:#168270,color:#0d4138
    style Data fill:#eff6ff,stroke:#3973b7,color:#183552
```

The **control plane** records discrete facts. For example, `SpeechStarted` marks a detected voice boundary within a capture. The **data plane** carries the microphone samples, including samples that preceded detection. A slow audio consumer must leave cancellation responsive.

Open a stream with its modality, format and parent operation. Use sequence numbers for order and timestamps relative to a shared session clock for synchronization. A text delta event can contain a small span directly. A binary event exposes a borrowed `Frame` for the duration of the callback. Copy the frame into a bounded `Stream` if consumption is deferred. An image can be a single finite attachment to a turn. Future video can reuse the timed stream contract.

Bound queues by bytes or media duration. Signal backpressure to writers, resume when capacity returns and fail the affected stream on unrecoverable overflow. Keep the control queue available for stop and error events. End of input closes the writer. Playback drains buffered samples separately. Cancellation discards them immediately.

## Ownership

| Owner | Authority |
|---|---|
| Agent backend | Conversation history, model context, tool calls, retries and any durable memory |
| Interaction controller | Active conversation and run IDs, logical capture ownership, cancellation and a read-only session snapshot |
| Stream processing | Ordered input and output, bounded buffers, [audio conversion and amplitude analysis](speech.md#audio-processing), optional transcription and synthesis |
| Host application | Device access, local commands, playback clock and presentation |
| Character controller | Activity, expression selection and mapping to available avatar actions |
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

Each conversation uses one backend. These profiles illustrate possible backend features. Query the selected implementation before accepting a turn.

| Capability | Text agent | Multimodal agent | Native voice agent |
|---|---|---|---|
| Text input and output | Yes | Yes | Optional |
| Image input | No | Yes | Optional |
| Audio input and output | No | Optional | Yes |
| Tool execution | Optional | Optional | Optional |
| Persistent memory | Optional | Optional | Optional |

1. **Open or resume.** Bind the conversation ID, query input and output capabilities independently and read the initial snapshot. The host supplies optional cancellation and a restored view for remote conversations.
2. **Submit.** Validate all parts of the turn and the requested output. Select a [route](architecture.md#routing-a-turn) before sending content. A native audio path bypasses the corresponding speech service. Accompanying transcripts provide captions. A speech-only host can provide a backend with text input disabled and consume final transcript events directly.
3. **Observe.** Map provider callbacks to correlated message, tool, stream and run events. Expose enough state to rebuild a view without copying the backend's private context into the controller.
4. **Cancel or close.** Invalidate local operations immediately, request remote cancellation where available and detach on close. Selecting another backend starts a new conversation.

[BuiltinAgent](../../src/modules/chat/builtinAgent.cpp) implements the desktop backend. [SessionAdapter](../../src/modules/sessionAdapter.cpp) connects the session to audio services and the GUI. An embedding host can supply an external backend that outlives the adapter. The built-in chat loop keeps history in memory and runs MCP tools on a worker. [RemoteAgent](../../libraries/interaction/include/interaction/remote_agent.h) passes the conversation ID and current input to a host transport. It can accept a restored view without replaying tools. Only the selected backend may continue a tool turn. Reopening chat reads a snapshot. Switching avatar models preserves the active run, tool calls and audio position.

Consider [LangGraph persistence](https://docs.langchain.com/oss/python/langgraph/persistence) behind this interface if conversations need durable checkpoints or resumption after a crash. The desktop stays independent of the backend's memory format.

The [proposed backend contract](agent-backends.md) describes how a framework adapter or the standalone built-in agent can own a complete run. It includes the tool event contract and the boundaries between stored history, provider context and the chat view.

## Concurrent output

The controller orders state changes within a session. Backends that explicitly commit text can overlap generation, tool execution and playback. The desktop chat adapter waits for a final answer when tools are enabled. In the [eclipse example](architecture.md#background-and-purpose), the session can observe all three activities in one turn.

| Event | What the user experiences | Work still in progress |
|---|---|---|
| `ToolStarted` | The avatar shows its thinking animation. | The drawing tool runs while the agent generates the explanation. |
| `TextCommitted` followed by `PlaybackStarted` | The avatar speaks the first sentence. | The agent continues writing while the tool draws. |
| `ToolCompleted` and an image ready for display | The illustration appears while the avatar speaks. | Playback continues without restarting. |

An explanation of the eclipse can start immediately. A reference to a specific label in the drawing must wait until the image is visible. Even if the backend pauses generation during a tool call, the host can keep playing previously committed speech. If the user interrupts, stop playback and discard late output from that turn, including an image that finishes rendering after cancellation.

## Commands, events and state

> [!NOTE]
> These specifications inform the design. Adopting their concepts requires no new runtime dependency.
>
> | Reference | Concept | Application in Live2Desktop |
> |---|---|---|
> | [AG-UI](https://docs.ag-ui.com/concepts/events) | Separate run, message and tool lifecycles | Ending a message can leave a run waiting for tools. |
> | [SCXML](https://www.w3.org/TR/scxml/) | Concurrent state regions and ordered transitions | Generation can end while playback continues. Finish one transition before processing the next event. |
> | [CloudEvents](https://github.com/cloudevents/spec/blob/main/cloudevents/spec.md) | Source-scoped event identity | Correlate operations within a session and reject duplicate frame sequences. |

A command requests work. An event records an observation. The controller processes one input at a time, updates the state, publishes a snapshot and then issues effects. Queue callbacks until the current transition finishes. Workers deliver typed C++ values to this queue. Keep Qt signals, HTTP payloads and provider event names in adapters. Check session and operation IDs before applying a transport callback.

```mermaid
flowchart TB
    Command[User command] --> Queue[Ordered input queue]
    Queue --> Transition[Apply one transition]
    Transition --> Snapshot[UI and character state]
    Transition -->|Service command| Adapter[Backend or audio adapter]
    Adapter -->|Observed event| Queue
```

Call [Session](../../libraries/interaction/include/interaction/session.h) on one executor. Commands issued during a callback wait until the current transition finishes. Each `Event` carries a `Kind`, session sequence number, run and operation IDs, text payload and optional borrowed frame. Capture can precede a run. Local `/say` uses a speech operation with no run.

| Command or trigger | Observed events | Transition rule |
|---|---|---|
| `toggleRecording` | `CaptureStarted`, `CaptureStopped` | Only the owning input can stop manual capture. |
| `boundary` | `SpeechStarted`, `SpeechStopped` | A server boundary can end automatic capture and start transcription. |
| Transcription | `TranscriptPartial`, `TranscriptFinal` | Submit one nonempty final as user text when chat is enabled. Voice input cannot execute local slash commands. |
| `submit` and streamed replies | `RunStarted`, `TextDelta`, `TextCommitted` | Display provisional text. Send only committed user-facing spans to synthesis. |
| `receive` | `Image`, `Audio`, `TextDelta` | Verify per-modality sequence numbers and timestamps. Native audio bypasses synthesis. |
| Local tool batch or observed remote activity | `ToolStarted`, `ToolCompleted` | Correlate by call ID. The built-in backend resumes once after all results arrive. Remote tools remain under remote control. |
| Run ends | `RunCompleted`, `RunFailed`, `RunCancelled` | End generation once. Output can continue playing. |
| Speech queue and device | `SynthesisStarted`, `PlaybackStarted`, `PlaybackDrained`, `PlaybackStopped` | A speech operation spans multiple segments. Clear mouth input on drain or stop. |
| Input, speech or validation error | `Failure` | Report the affected operation. A speech failure leaves the answer readable. |

`TextCommitted` is an application guarantee about a specific span. A backend can mark a span as safe to speak through an explicit final-answer channel even while a tool is running. An adapter can also derive it from a completed assistant reply without tool calls. For a text-only response with tools disabled, the built-in adapter can commit visible spans incrementally when the provider separates reasoning and guarantees append-only output. A generic text delta or message end alone cannot make this guarantee.

The session identifies the source. Each modality starts at sequence zero within its operation. A `Flow::Full` result leaves the frame available for retry.

## Event logging

The library classifies events, filters them by severity and formats their metadata. A host chooses the threshold and supplies a destination per session. Logging is opt-in for library consumers. The [desktop](configuration.md#settings-schema) defaults to `info`.

| Threshold | Additional events included |
|---|---|
| `off` | None |
| `error` | Failed runs |
| `warn` | Recoverable input, validation and speech failures |
| `info` | Run, tool, capture, speech and playback transitions, including final transcripts |
| `debug` | Text deltas, committed spans, partial transcripts, audio and image events |

C++ hosts subscribe an [EventLog](../../libraries/interaction/include/interaction/logging.h) alongside other listeners.

```cpp
session.subscribe(interaction::EventLog{
    interaction::EventLevel::Info,
    [](interaction::EventLevel level, const std::string& line) {
        std::clog << static_cast<int>(level) << " " << line << '\n';
    }
});
```

C hosts call [ia_set_event_log](../../libraries/interaction/include/interaction/interaction.h) outside callbacks. Pass `IA_LOG_OFF` with a null sink to detach it.

The sink receives the severity separately from a line such as `event=PlaybackStarted sequence=17 run=9 operation=42`. Sequence numbers count all events before filtering. Only these four fields reach the sink. Text, credentials, tool arguments, raw error messages and media stay out of the log. The callback runs on the session executor. Copy the line before queueing it for asynchronous output.

## Ordering and interruption

- Accept an event only for the current operation and a legal phase. Drop duplicates. A gap fails the operation. Never replay speech or tool effects from a snapshot.
- Track generation, capture, synthesis and playback separately. A run can finish before playback drains. Segment two can be synthesizing while segment one plays.
- Check capture support before interrupting a turn from chat or the hotkey. On interruption invalidate the old run and speech IDs first. Cancel pending work, discard queued audio and reset lip sync. Start the microphone once local output has stopped. A fresh capture does not wait for a remote cancellation acknowledgment.
- Preserve completed conversation history. The desktop discards the unfinished turn. External effects of a running tool can persist. Never retry tools automatically after cancellation.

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

Show listening during a push-to-talk recording or a detected live utterance. An open microphone between utterances leaves the avatar free to speak or think. Otherwise show speaking during audible playback, thinking during outstanding transcription, generation, tool work or synthesis, then idle. The desktop requests expressions named `listening`, `speaking`, `thinking` and `idle` when the activity changes or the model is replaced. When a name is missing it tries `idle` and leaves model animation running. Additional emotional cues belong to the host. Read [playback amplitude](speech.md#playback-and-lip-synchronization) from the audio stream at the position reported by the host. Pass that value to the renderer and keep PCM samples off the event queue.
