# Sessions, events and public hooks

This is the Stage 10 event contract for [libagent](libagent.md#public-api-and-hooks). The [current build](architecture.md#distribution-and-reuse) has a smaller callback API. The names below describe the proposed public events.

## Ownership

| Owner | State and decisions |
|---|---|
| Agent | Shared settings, provider instances, extension registrations and agent-wide subscriptions |
| Session | Active run, message IDs, ordered transitions, cancellation and the current snapshot |
| History and context | Original conversation, checkpoints, model input and private provider continuation data |
| Tool registry | Call IDs, validation, discovery, execution and results returned to the model |
| Physical coordinator | Speech, user-triggered capture, resource ownership and the outcome of each physical action |
| Host | Device clocks, view state, rendering, hotkeys and application-specific extensions |

A session can outlive any chat window or character. Opening a view reads the current snapshot and history. Only submitting new input starts a run.

## Commands, events and state

> [!NOTE]
> These specifications inform the design. Adopting their concepts requires no new runtime dependency.
>
> | Reference | Concept | Application in Live2Desktop |
> |---|---|---|
> | [AG-UI](https://docs.ag-ui.com/concepts/events) | Separate run, message and tool lifecycles | Ending a message can leave a run waiting for tools. |
> | [SCXML](https://www.w3.org/TR/scxml/) | Concurrent state regions and ordered transitions | Generation can end while playback continues. Finish one transition before processing the next event. |
> | [CloudEvents](https://github.com/cloudevents/spec/blob/main/cloudevents/spec.md) | Source-scoped event identity | Correlate operations within a session and reject duplicate frame sequences. |

A command requests work. An event reports a fact after the session has applied a transition. Interception hooks decide whether a pending tool or action may start. Observers cannot replace an event or veto work that has already started.

```mermaid
flowchart TB
    Input["Command or worker completion"] --> Queue["Session queue"]
    Queue --> Check["Validate ID and phase"]
    Check --> State["Apply transition"]
    State --> View["Snapshot and sequenced event"]
    View --> Observers["Filtered observer queues"]
    State --> Request["Pending tool or physical action"]
    Request --> Policy["Availability, arguments and before hooks"]
    Policy -->|Decision with operation ID| Queue
    State -->|Approved work| Execution["Tool or action"]
    Execution -->|Progress and result| Queue
```

The session executor serializes transitions. It checks the operation ID and phase again when an asynchronous decision arrives. A callback can enqueue a command without reentering a transition. One pending permission decision leaves unrelated generation, playback and cancellation responsive.

### Public subscriptions

1. Subscribe at agent scope for matching events across sessions, or at session scope for one conversation. Filter by category or event type. Keep the subscription handle alive.
2. Attach before reading the snapshot. Buffer live events until the snapshot and its sequence number arrive. Apply later updates by stable message, call and action ID. Merge older history pages without replacing newer state.
3. Deliver in order within each session. A bounded queue may coalesce progress. A filtered sequence can skip numbers, so use an explicit overflow notification to trigger snapshot recovery.
4. Unsubscribe to prevent new callbacks. An observer can detach itself. Closing the session invalidates producers and waits for in-flight callbacks before releasing their data. A close requested from a callback finishes after that callback returns.

The [public hook API](libagent.md#two-hook-contracts) uses versioned payloads and opaque C handles. A callback can copy its data or acquire a media stream handle. Observers run outside the executor. An observer failure produces a diagnostic without ending the run. Interceptor failure, timeout or denial prevents the pending operation from starting.

### Event identities

| Event family | Identity | How the host uses it |
|---|---|---|
| `session.*` | Session ID and sequence | Attach a view and resynchronize after overflow. |
| `run.*` | Run ID | Show generation status until one terminal outcome. Speech and actions can continue. |
| `message.*` | Message ID and text range | Append provisional deltas and reconcile committed ranges in place. Finalizing a message cannot repeat displayed text. |
| `context.*`, `skill.*` | Checkpoint or skill ID | Show compaction and task-specific skill activity without exposing private context. |
| `tool.*` | Call ID | Update each invocation independently, including out-of-order results. |
| `action.*` | Action ID and initiating call ID when present | Distinguish an accepted request from actual completion, cancellation or failure. |
| `listen.*`, `transcript.*` | Capture and utterance IDs | Display partial text and accept a single nonempty final transcript. |
| `speech.*` | Playback operation ID | Display speech progress and drive lip sync. Manual speech can exist without a run. |
| `audio.available`, `image.available` | Stream or attachment ID | Read from the associated stream or load the referenced asset. |

## Concurrent output

In the [eclipse example](architecture.md#background-and-purpose), one run can produce several messages, media streams and tool calls. Each proceeds when its own dependencies are ready.

| Observation | User experience | Work still in progress |
|---|---|---|
| `tool.started` | The drawing tool appears in chat. | The model can keep generating independent text. |
| `message.committed` followed by `speech.started` | The avatar begins explaining the eclipse. | The drawing can continue while the user hears the first sentence. |
| `image.available` | The diagram appears in the appropriate row. | Playback continues without a restart. |
| `run.completed` | The answer is complete. | Queued speech or a previously accepted gesture can finish independently. |

Commit only user-facing text that the provider can no longer revise. If the provider cannot distinguish provisional text from a final answer during tool use, defer commitment until the answer is known. With automatic speech enabled, the coordinator consumes each eligible span once. A full non-streamed answer follows the same path.

### Media streams

Open a stream with a modality, format and parent operation. Frame sequence numbers order data within a stream. Timestamps relative to a shared session clock synchronize output. Bound queues by bytes or media duration. Pause producers on backpressure and reject duplicate or stale frames. A gap that cannot be recovered ends the affected stream. Keep cancellation responsive while media queues are full.

End of input, last frame queued and audible playback drain are separate transitions. Use the [device clock](speech.md#playback-and-lip-synchronization) to update the avatar.

## Ordering and interruption

```mermaid
sequenceDiagram
    participant H as Host
    participant S as Session
    participant R as Runtime
    participant P as Physical coordinator
    H->>S: Submit text
    S->>R: Start run 12
    R-->>S: Committed text for run 12
    S->>P: Speak segment of playback 7
    P-->>H: Playback started
    H->>S: Request microphone
    S->>P: Check capture availability
    alt Available
        S->>S: Invalidate run 12 and playback 7
        S->>R: Cancel remaining generation
        S->>P: Stop and flush playback 7
        P-->>S: Device stopped
        S->>P: Start capture 8
        R-->>S: Late delta for run 12
        S->>S: Discard stale delta
    else Unavailable
        S-->>H: Keep current generation and playback
    end
```

- A run ends once by completion, failure or cancellation. Keep completed conversation records. Exclude interrupted work from future model input and retain the status of operations with possible external effects.
- A tool that returns an action ID has finished dispatching the request. The coordinator tracks the action until it ends. Its interruption policy determines whether a new run can share the resource, wait or cancel it.
- Cancelling a pending approval invalidates its decision ID. A late approval cannot execute a tool. A restored snapshot never replays an external effect.
- Stopping speech alone leaves the answer and active run intact. A device stop acknowledgement can release the capture gate. Other callbacks from that playback ID are stale.

## Event logging

The library assigns severity and formats metadata. The host chooses the destination. [Agent configuration](configuration.md#settings-schema) sets the event threshold. Diagnostic lines contain severity, event name, sequence and correlation IDs. Keep message content, raw service errors, media, credentials and tool arguments out of logs.

| Level | Additional observations |
|---|---|
| `off` | No event output |
| `error` | Failed runs and unrecoverable errors |
| `warn` | Recoverable failures and dropped observer updates |
| `info` | Session, generation, tool, action and speech transitions |
| `debug` | Text, transcript and media progress metadata |

## Character behavior

Live2Desktop maps audible playback to speaking, an active utterance to listening and pending transcription, generation or tool work to thinking. Otherwise it shows idle. An open microphone waiting for a voice boundary can remain idle. Expression changes and [playback amplitude](speech.md#playback-and-lip-synchronization) use the public API. The renderer retains ownership of animation and model-specific parameters.
