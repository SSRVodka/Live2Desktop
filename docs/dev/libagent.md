# libagent design

**Stage 10 proposal for review.** This document defines the library boundary and public API. See the [system overview](architecture.md) for desktop integration and the [current build](architecture.md#distribution-and-reuse) for runnable examples. The API and configuration examples below are proposals.

## Purpose

An avatar should be able to explain a diagram while drawing it, show the image as soon as it arrives and stop speaking when the user interrupts. Waiting for each output to finish before starting the next makes this interaction feel slow. The agent needs to coordinate generation, tools, speech and actions on independent timelines.

We propose two deliverables. **libagent** is a reusable C++17 library that owns the agent and its sessions. **Live2Desktop** is a Qt 5 application that connects to the same public API available to any other host. It renders Live2D characters and presents the conversation.

The agent and interaction runtime ship together. Applications extend the agent by registering model providers, tools and physical capabilities. A text-only application can run without Qt, Cubism, audio devices or a display.

## Architecture

```mermaid
flowchart TB
    Desktop["Live2Desktop"] <--> API
    Host["Other hosts"] <--> API
    subgraph Library["libagent"]
        API["Public API and hooks"]
        API <-->|Commands and snapshots| Session["Session and run state"]
        API <-->|Subscriptions and decisions| Events["Event system"]
        Session --> Events
        Session <--> Runtime["Agent runtime"]
        Runtime <--> Context["Context, prompts and skills"]
        Context <--> History["History and attachments"]
        Runtime <--> Model["Model provider"]
        Runtime <--> Tools["Tool registry"]
        Tools -->|Physical requests| Physical["Physical coordinator"]
        Events <-->|Committed text and progress| Physical
        Physical <--> Streams["Audio and media streams"]
        Streams <--> API
    end
    Model <--> Inference["Model service"]
    Tools <--> MCP["MCP servers"]
    Physical <--> Devices["Speech services and host devices"]
```

### Responsibilities

| Component | Owns |
|---|---|
| Agent | Configuration, shared resources, extension registration and opening or resuming conversations |
| Session and runtime | One conversation, input validation, run lifecycle, model requests, tool continuation, interruption and cancellation |
| Event system | Workflow customization, authorization, ordered observations, subscription lifetime and diagnostic logging |
| Streams | Bounded media queues, ordering, backpressure, audio conversion and playback timing |
| Context and prompts | Ordered system instructions, token budgets, context checkpoints and the model input for each request |
| History | Original messages, attachment references, tool records, search and paged transcript reads |
| Skills | Discovery, activation, instruction loading and access to referenced resources |
| Model provider | Transport, streaming and complete responses, multimodal encoding, provider parameters and continuation state |
| Tool registry | Built-in tools, MCP clients, host tools, discovery, argument validation and execution |
| Physical coordinator | Speech and listening policies, action lifetimes, resource conflicts and interruption |
| Live2Desktop | Settings editor, chat, microphone and speaker adapters, tray, hotkeys, window placement, avatar rendering and lip sync |

A conversation has a durable ID. Opening it creates a live session. Each accepted model turn starts a run, which can span several model requests and tool calls. Speech and physical actions have their own operation IDs and may outlive generation. Switching the displayed character preserves all of these identities.

## Public API and hooks

See the [event guide](interaction.md) for ordering, interruption and subscription recovery. A host uses `Agent` for setup, `Session` for commands and snapshots, and hooks to observe or influence specific operations. The extension API registers implementations with the agent. Live2Desktop uses these interfaces without reaching into the database or runtime.

```cpp
auto agent = Agent::open("agent.json");
auto session = agent.openSession("default");

auto messages = session.on<MessageCommitted>([](const auto& event) {
    queueTextForDisplay(event.messageId, event.text);
});

auto workflow = session.prepare<HistorySearch>([](const auto& request) {
    return request.limit > 5 ? request.withLimit(5) : request;
});

auto policy = agent.before<ToolInvocation>([](const auto& request) {
    return request.name == "screenshot" ? Decision::RequireApproval : Decision::Allow;
});

session.submit("Find our earlier notes about the diagram.");
```

Keep each C++ registration handle alive for as long as the hook should run. Removing a required access handler while its decision is pending denies that request. The stable binary interface uses a versioned C ABI with opaque handles, fixed-width identifiers, size-tagged structures and explicit subscribe, unsubscribe and release operations. Callback views expire on return. A host copies retained data or acquires a stream handle. Qt and C++ standard library types stay within their respective modules.

### Hook contracts

Hosts can tailor how a task proceeds, control access to an operation and observe the outcome. Each registration has a distinct role.

| Hook | Receives | May return or do |
|---|---|---|
| `prepare<T>` | A typed draft before execution | Keep the draft, adjust permitted fields or stop this step. For example, limit a history search to five matches. |
| `before<T>` | The final validated request and trusted caller context | Allow, deny or require host approval. A policy can narrow existing permissions. |
| `on<T>` | An immutable event after a state transition | Update a view or enqueue a separate command. Each new command goes through its own checks. |

In the example, the session limits search results. The agent-wide policy requires confirmation if an enabled screenshot tool is requested. With screenshots disabled, the request stops before the host sees a confirmation prompt.

The [workflow and access rules](interaction.md#workflow-and-access-control) define ordering, approval lifetime and failure behavior. The initial customization points cover tool invocations and physical actions. Access checks also protect reads and disclosure of stored content. Critical workflow steps use the runtime's command path so a slow observer or a missed progress event cannot skip a required check.

### Event contract

Each event carries a stable type ID, payload version, timestamp and sequence number. Session events also identify their session. Include run, operation, message and call IDs where applicable. Agent-wide subscriptions see all matching sessions. Session subscriptions see one. Filter by category or event type. Ordering is per session, including when a callback submits another command.

| Category | Representative public events |
|---|---|
| Agent and session | `agent.started`, `agent.error`, `session.created`, `session.resumed`, `session.closed` |
| Run | `run.started`, `run.completed`, `run.failed`, `run.cancelled` |
| Message | `message.created`, `message.delta`, `message.committed`, `message.completed` |
| Context and skills | `context.compacting`, `context.compacted`, `skill.activated`, `skill.deactivated` |
| Tools and actions | `tool.started`, `tool.progress`, `tool.completed`, `tool.failed`, `action.started`, `action.completed`, `action.cancelled`, `action.failed` |
| Speech and listening | `speech.started`, `speech.progress`, `speech.completed`, `speech.interrupted`, `listen.started`, `listen.stopped`, `transcript.partial`, `transcript.final` |
| Media | `image.available`, `audio.available` |

- Treat deltas as provisional display updates. Each committed span identifies a range of the same message. A UI reconciles it with displayed deltas. A subscriber that only needs committed text can consume the spans directly.
- Use a snapshot and its sequence number when attaching to an open session. Apply only later events. Keep media bytes in bounded streams. Coalesce progress updates for slow observers. On queue overflow, signal a gap and let the host resynchronize from a snapshot and its sequence number. Filtered events alone do not signal a gap.
- Unsubscribing prevents new callbacks from starting. A callback can unsubscribe itself. Closing a session invalidates outstanding operations and drains in-flight callbacks before host data is released.
- Preserve field meanings and event IDs across compatible releases. Consumers skip unknown events and trailing fields. Test the published C header with an independently built consumer.
- Event subscribers may receive user content. Diagnostic logs record event names, severity and correlation IDs only. Keep credentials, reasoning, raw errors, tool arguments and media out of logs. The host chooses the output destination and filters by `off`, `error`, `warn`, `info` or `debug`.

## Speech, listening and physical tools

[Speech and listening](speech.md) are intrinsic capabilities. They work without a model tool call. The host can also request speech or start listening explicitly when model generation is disabled.

| Capability | Trigger | Behavior |
|---|---|---|
| Automatic speech | `message.committed` with `auto_speak` enabled | Queue each new user-facing span once. Start synthesis at phrase boundaries and flush the remainder at completion. |
| Manual speech | Explicit API call or `/say` | Speak the supplied text even when automatic speech is off. |
| Listening | Record button, hotkey or explicit API call | Check capture availability before interrupting playback. Present partial transcripts and submit one nonempty final transcript. |
| Other physical actions | Registered tools such as `point_at` or `play_motion` | Validate the call and ask the coordinator to schedule the action through the registered implementation. |

Streaming and complete model responses share one commitment rule. A complete answer commits its remaining visible text once. Provisional output, reasoning, code blocks and tool payloads stay out of synthesis. A native audio reply uses its transcript as captions. Voice activity detection can end user-initiated capture. It never opens the microphone by itself.

```mermaid
sequenceDiagram
    participant R as Runtime
    participant T as Tool registry
    participant P as Physical coordinator
    participant H as Host
    R->>T: Invoke point_at, call 7
    T->>P: Request gesture
    P-->>T: Accepted, action 12
    T-->>R: Tool result with action ID
    par Continue generating
        R-->>H: Message delta
        R-->>P: Committed phrase
        P-->>H: Playback and amplitude
    and Perform gesture
        P-->>H: Action 12 started
        P-->>H: Action 12 completed
    end
    R-->>H: Run completed
```

A synchronous tool returns its result before dependent inference resumes. An asynchronous tool returns an action ID on acceptance. Track the action's outcome separately, even if the run has finished. Each physical capability declares the resource it occupies and how it handles interruption. The first implementation needs speech, listening and a test action. Hosts supply any future gesture or motion implementation.

On interruption, invalidate the relevant run and playback IDs, discard queued speech and stop the device before recording. A local cancellation ends the run once. Ignore late callbacks and never replay completed side effects. Stopping speech alone preserves the answer.

## History and context compaction

Keep three representations of a conversation. SQLite stores the original messages, timestamps, tool calls, results and checkpoints. Media files have stable attachment IDs and MIME types. The chat view pages through display records. The context manager builds a smaller input for the model.

```mermaid
flowchart TB
    Input["New turn"] --> Estimate["Budget prompt, skills, tools, media and reply"]
    Estimate --> Threshold{"Compaction threshold reached?"}
    Threshold -->|No| Request["Build model request"]
    Threshold -->|Yes| Summary["Summarize older completed turns"]
    Summary --> Save["Store checkpoint and covered message IDs"]
    Save --> Request
    History["Original history"] --> Summary
    History --> Recent["Recent turns and active exchange"]
    Recent --> Request
    History --> Search["history_search and transcript pages"]
```

1. Reserve output capacity first. Estimate the remaining input with a model-specific counter when available. Include active skills, tool schemas, attachments and the next input.
2. At the threshold, summarize a group of older completed turns toward a lower target. Preserve decisions, facts, preferences, unfinished tasks and references to original records. Keep recent turns verbatim where space permits. Never split a pending tool exchange.
3. Commit the checkpoint atomically. Reuse the same prompt, checkpoint and tool ordering between compactions to preserve a stable request prefix. Track provider cache hit and miss counts when available.
4. If compaction fails, retain the previous checkpoint and all originals. Retry with the existing context only if it fits. Otherwise report a context limit error. An explicit `/compact` uses the same procedure.

The provider adapter controls replay of protocol-specific fields. Omit obsolete tool details where the protocol permits. Preserve required continuation data across requests, including a provider's required reasoning fields. Keep it separate from display records, retrieval, speech and logs. Compact only at a boundary the provider can resume from.

The chat view updates one row per tool call ID, including its status, result and associated images. Merge live events with saved rows by stable IDs. Reopening the window or restoring a conversation reads history without repeating requests or tool effects.

## Prompts, Agent Skills and tools

Load system prompt files in declaration order, then append inline instructions. Keep this prefix stable within a session. A skill contributes instructions for a particular task. A tool performs an operation.

### Skill lifecycle

Use the [Agent Skills format](https://agentskills.io/specification). Each skill directory contains a `SKILL.md` file with YAML frontmatter and Markdown instructions. Optional `references/`, `assets/` and `scripts/` directories hold supporting files.

1. **Discover.** Scan configured directories. Validate the name and description, report malformed or duplicate entries and advertise only metadata.
2. **Activate.** An explicit user selection or a model request loads the selected instructions. Emit `skill.activated` once and count the instructions against the context budget.
3. **Use resources.** Read referenced files relative to the skill directory as needed. A bundled script can run only through an enabled execution tool and its normal policy checks.
4. **Release.** When the task ends, emit `skill.deactivated` and stop injecting its instructions into later requests. Preserve the conversation records.

### Tool registry

Advertise frequently used tools directly and discover additional definitions on demand. Return matching schemas in deterministic order. The same registry validates and dispatches built-in, MCP and host-provided tools. Only enabled and available tools can be discovered or invoked.

| Built-in tool | Default | Behavior |
|---|---|---|
| `history_search` | Enabled | Return bounded matches or a range around a message ID in the current conversation, including records covered by a checkpoint. |
| `screenshot` | Disabled | Capture through a platform implementation. Return an attachment and include image bytes in model input only when supported. |
| `shell` | Disabled | Execute through a platform implementation with cancellation, a timeout and bounded output. Report exit status and captured output. |

All three implementations and their platform code live in libagent. Live2Desktop displays their events. A host may register additional tools backed by physical capabilities, including avatar motions. A headless build can omit unavailable platform implementations.

## Configuration

The [configuration guide](configuration.md) defines field ownership and validation. Live2Desktop accepts an inline `agent` object or a path to a standalone agent document. A standalone consumer can load the same document directly. The following two host configurations are equivalent when `agent.json` contains the inner object in the first example.

```json
{
  "agent": {
    "model": { "enabled": false },
    "physical": { "speech": { "enabled": false, "auto_speak": false } }
  }
}
```

```json
{
  "agent": "agent.json"
}
```

Resolve the agent file relative to the host settings file. Resolve prompt and skill paths relative to the document that declares them. The host owns appearance, window placement and device selection. The library validates the agent document and accepts an application data directory for the database and attachments. Store credentials in environment variables and configure their names through `credential_env`.

### Example agent.json

This example assumes a local chat service, an existing prompt file and a skills directory. The proposed starter template keeps external services disabled. The numbers below are initial tuning suggestions. Compaction ratios apply to the input budget after reserving output tokens.

```json
{
  "logging": { "event_level": "info" },
  "model": {
    "enabled": true,
    "endpoint": "http://127.0.0.1:8888/v1/chat/completions",
    "name": "chat-model",
    "credential_env": "",
    "stream": true,
    "images": false,
    "extra_body": {}
  },
  "prompt": { "files": ["prompts/system.md"], "text": "" },
  "context": {
    "max_tokens": 32768,
    "reserved_output_tokens": 4096,
    "compact": { "threshold": 0.8, "target": 0.4, "preserve_recent_turns": 4 }
  },
  "history": { "enabled": true },
  "skills": { "directories": ["skills"] },
  "tools": {
    "history_search": { "enabled": true },
    "screenshot": { "enabled": false },
    "shell": { "enabled": false }
  },
  "mcp": { "enabled": false, "servers": {} },
  "physical": {
    "speech": {
      "enabled": false,
      "auto_speak": true,
      "tts": {
        "endpoint": "http://127.0.0.1:8082/v1/audio/speech",
        "model": "synthesizer",
        "voice": "default",
        "mode": "stream_wav"
      }
    },
    "hearing": {
      "enabled": false,
      "stt": {
        "endpoint": "http://127.0.0.1:8081/v1/audio/transcriptions",
        "model": "recognizer",
        "mode": "recording"
      }
    }
  }
}
```

With this example, enabling `physical.speech.enabled` starts automatic speech on the next committed answer. Set `auto_speak` to `false` for manual playback only. Set `physical.hearing.enabled` to `true` to allow user-triggered recording. The two directions are independent.

## Review decisions

- **Hook policy.** Workflow hooks prepare a typed request. Access hooks evaluate that exact request and can pause it for host approval. Observers receive the outcome.
- **Storage.** SQLite and separate attachment files are the proposed persistence mechanism. The host chooses the data location.
- **Scope.** The first release covers speech, user-triggered listening and a generic asynchronous action contract. Hosts can supply future motion and rendering implementations.
