# Sessions, events and public hooks

See [libagent](libagent.md#public-api-and-hooks) for examples of the C++ hooks and their C equivalents. The dotted names in diagrams and examples describe event families. Use the public `Kind` enum or the `IA_*` constants in code.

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

A command requests work. An event reports a fact after the session has applied a transition. The `before` hook shapes and gates pending work. The `after` hook receives its terminal outcome. Use `on` to subscribe to events such as text deltas. Once execution begins, observers can report progress or submit a separate cancellation command.

```mermaid
flowchart TB
    Input["Command or worker completion"] --> Queue["Session queue"]
    Queue --> Check["Validate ID and phase"]
    Check --> State["Apply transition"]
    State --> View["Snapshot and sequenced event"]
    View --> Observers["Filtered observer queues"]
    State --> Request["Pending tool or physical action"]
    Request --> Prepare["Before hook edits"]
    Prepare --> Policy["Validate final arguments and check access"]
    Policy -->|Decision with operation ID| Queue
    State -->|Approved work| Execution["Tool or action"]
    Execution -->|Progress and result| Queue
    State -->|Terminal outcome| After["After hook"]
```

The session executor serializes transitions. It checks the operation ID and phase again when an asynchronous decision arrives. A callback can enqueue a command without reentering a transition. One pending permission decision leaves unrelated generation, playback and cancellation responsive.

### Workflow and access control

Suppose a user asks the agent to capture a diagram and send it to a model for analysis. A host with a window-specific capture tool can narrow the request to the selected window. The Wayland portal limits capture to the monitor selected at startup. Direct capture on Linux and Windows takes a full screenshot. The host can ask for approval to capture that window and separately decide whether the image may leave the device. Approving capture alone grants no authority to transmit the image.

1. **Identify the caller.** The host supplies the caller, session and permitted operations. Check tool availability and baseline permissions on every invocation, including direct calls, MCP calls and commands triggered by skills. A model or skill cannot assert the caller's identity.
2. **Apply edits.** Run agent-wide `before` edits before session edits, in registration order within each scope. Each sees the preceding draft. Only declared fields can change. Changing the operation or caller requires a new command. Stop if a required hook fails or times out.
3. **Check access within the same before phase.** Resolve the target, validate the final arguments and freeze the request. Apply configured permissions and all applicable access hooks. Any denial stops the operation. Otherwise, a requirement for approval takes precedence over an allowance. Without a grant the operation is denied. A session hook cannot override a disabled capability or an agent-wide denial.
4. **Resolve approval.** If required, show the host the operation, target and relevant parameters. Bind a single-use decision ID to the caller, session and frozen request. Only the affected operation waits. Deny on timeout, missing approval handler, handler failure or rejection. Cancellation or close invalidates outstanding decisions.
5. **Dispatch once.** Check the active operation, target and permissions again immediately before execution. A changed target, argument or policy invalidates prior approval and requires fresh checks. Ignore late or duplicate replies. Report a denial without emitting a started event or invoking the implementation.

A tool that schedules a physical action must also satisfy the action's policy. Denying one call leaves unrelated speech and generation running. A workflow that needs a result before continuing waits for the appropriate completion, including the separate action outcome for asynchronous work.

The host decides which callers may subscribe to a session and which fields they may read. Apply visibility rules to subscriptions, snapshots, history reads and attachment access. Before adding an attachment to a model request, check permission to share that attachment with the selected destination. An event filter selects among already authorized events. A trusted in-process hook runs with host privileges, so these controls govern operations routed through libagent.

Use `Session::setAttachmentPolicy` to filter attachments by message and destination before each model request. The default allows supported media. Only give session handles to trusted callers. A host can register a read-only `before` hook with `Phase::Policy`, then answer `ApprovalRequested` with `approve(id, allow)` on the session owner. The default decision timeout is 30 seconds. The library checks that the display selected for capture still matches the approved request. A physical action inherits its scheduling call’s approved arguments. Its own hooks can require further approval or deny the action. Changing the arguments requires a new call.

The checks follow OWASP guidance on [per-request authorization](https://cheatsheetseries.owasp.org/cheatsheets/Authorization_Cheat_Sheet.html) and [binding approval to the operation being executed](https://cheatsheetseries.owasp.org/cheatsheets/Transaction_Authorization_Cheat_Sheet.html).

### Public subscriptions

1. Subscribe at agent scope for matching events across sessions, or at session scope for one conversation. Filter by event type. Keep the subscription handle alive.
2. Attach before reading the snapshot. Buffer live events until the snapshot and its sequence number arrive. Apply later updates by stable message, call and action ID. Merge older history pages without replacing newer state.
3. Deliver in order within each session. The next event that would exceed 256 queued notifications or 8 MiB of queued event payloads triggers `Overflow`. Read `state()` and `sequence()` on the owner thread to resynchronize. Terminal `after` outcomes remain deliverable. A filtered sequence can skip numbers, so use an explicit overflow notification to trigger snapshot recovery.
4. Unsubscribe to prevent new callbacks. An observer can detach itself. Closing the session invalidates producers and waits for in-flight callbacks before releasing their data. Close on the owner thread. The C API returns `IA_BUSY` when a callback attempts to close its session.

The [public hook API](libagent.md#hook-contracts) uses versioned payloads and opaque C handles. Copy fields before returning. Hook observers run on a session worker. Queue follow-up commands with `Session::post` or `ia_post`. The owner runs them when polling the session. Exceptions in observers are isolated. Inline host callbacks receive borrowed media frames on the owner thread and must return promptly.

### Event identities

Operation IDs are unique across sessions in a running library instance. Use the session handle and operation ID together when answering an approval. Discard outstanding IDs on close. A physical action retains its original `run` and the scheduling tool’s ID in `parent` even if a new turn begins before it finishes. Durable message IDs belong to the conversation and survive a restart.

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
