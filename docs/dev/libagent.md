# libagent design

This guide describes the [public headers](../../libraries/agent/include/agent), [desktop integration](architecture.md) and [standalone build](architecture.md#distribution-and-reuse).

## Purpose

An avatar should be able to explain a diagram while drawing it, show the image as soon as it arrives and stop speaking when the user interrupts. Waiting for each output to finish before starting the next makes this interaction feel slow. The agent needs to coordinate generation, tools, speech and actions on independent timelines.

**libagent** is a reusable C++17 library that owns the agent and its sessions. **Live2Desktop** is a Qt 5 application that connects to the same public API available to any other host. It renders Live2D characters and presents the conversation.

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
| Agent | Configuration, shared capture, extension registration and the saved conversation catalog |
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

Load the [agent document](#configuration) from a C++17 host using `#include <agent/runtime.h>`.

```cpp
auto agentRuntime = agent::Agent::open("agent.json", "data");
auto conversation = agentRuntime.openSession("main");
auto& session = *conversation;
```

Call `session.poll()` regularly on the owner thread to advance HTTP, tools and posted commands. Keep any supplied model provider and device adapters alive until the session closes. Use `session.post(...)` from workers. The [integration example](../../libraries/agent/test/integration.cpp) exercises registration, approval and cancellation.

See the [event guide](interaction.md) for ordering, interruption and subscription recovery. A host uses `Agent` for setup, `Session` for commands and snapshots, and hooks to observe or influence specific operations. Pass a model provider to `openSession` or use the built-in HTTP provider. A custom provider receives a `ModelRequest` containing the current messages, system prompt and available tool schemas. Register host tools with `Session::addTool`. Live2Desktop uses these interfaces without reaching into the database or runtime.

```cpp
auto limit = session.hooks().before("history_search", [](agent::Request& call) {
    // Narrow the request before any access decisions.
    return agent::Decision::Allow;
});
auto policy = session.hooks().before("screenshot", [](const agent::Request&) {
    return agent::Decision::RequireApproval;
}, agent::Phase::Policy);
auto audit = session.hooks().after("screenshot", [](const agent::Outcome& result) {
    recordOutcome(result.id, result.status);
});
auto events = session.hooks().on(agent::Kind::TextCommitted, [](const agent::Event& event) {
    queueTextForDisplay(event.payload);
});
session.submit("Find our earlier notes about the diagram.");
```

Keep each C++ registration handle alive for as long as the hook should run. Removing a required access handler while its decision is pending denies that request. The stable binary interface uses a versioned C ABI with opaque handles, fixed-width identifiers, size-tagged structures and explicit subscribe, unsubscribe and release operations. Callback views expire on return. Copy any data you keep before returning. Qt and C++ standard library types stay within their respective modules.

### Hook contracts

| Hook | When | Contract |
|---|---|---|
| `before` | Before dispatch | Edit arguments, allow, deny or request approval. Register a read-only policy with `Phase::Policy` in the final validation phase of this hook. |
| `after` | Once an attempted operation reaches a terminal outcome | Observe success, denial, failure or cancellation. A follow-up starts a separate command. |
| `on` | Whenever a matching event occurs | Observe deltas, media, state changes or progress, including events with no paired operation. |

For a gesture, `after("wave", ...)` reports the scheduling result once. A successful result includes an action ID. Subscribe with `on` to see `ActionStarted` and the terminal event, or use `after("action:wave", ...)` for just the action outcome. A denied tool never emits `ToolStarted`.

All edits precede authorization, regardless of registration order. Validate the resulting arguments and freeze the target before collecting approvals. Approval for one request never applies to an edited request. Asynchronous dispatch and completion have separate operation IDs. See [workflow and access rules](interaction.md#workflow-and-access-control).

### Event contract

The [C event view](../../libraries/agent/include/agent/agent.h) carries a type, ABI version, timestamp, session ID, sequence, run and operation IDs. The table groups the corresponding [C++ kinds](../../libraries/agent/include/agent/session.h). Agent subscriptions cover every associated session. A session subscription sees only that conversation.

| Category | Representative public events |
|---|---|
| Delivery and decisions | `Overflow`, `ApprovalRequested` |
| Run | `RunStarted`, `RunCompleted`, `RunFailed`, `RunCancelled` |
| Message | `TextDelta`, `TextCommitted` |
| Context and skills | `Compacting`, `Compacted`, `SkillActivated`, `SkillDeactivated` |
| Tools and actions | `ToolStarted`, `ToolCompleted`, `ToolFailed`, `ActionStarted`, `ActionCompleted`, `ActionCancelled`, `ActionFailed` |
| Speech and listening | `SynthesisStarted`, `PlaybackStarted`, `PlaybackStopped`, `PlaybackDrained`, `CaptureStarted`, `CaptureStopped`, `SpeechStarted`, `SpeechStopped`, `TranscriptPartial`, `TranscriptFinal` |
| Media and errors | `Image`, `Audio`, `Failure` |

- Display deltas in the active reply. Private reasoning fields and text inside `<think>` or `<reasoning>` stay out of the visible stream even when tags span chunks. Committed spans are speakable text from that same reply. Appending both to the UI duplicates text.
- Use a snapshot and its sequence number when attaching to an open session. Apply only later events. Keep media bytes in bounded streams. On queue overflow, signal a gap and let the host resynchronize from a snapshot and its sequence number. Filtered events alone do not signal a gap.
- Unsubscribing prevents new callbacks from starting. A callback can unsubscribe itself. Closing a session invalidates outstanding operations and drains in-flight callbacks before host data is released.
- Preserve field meanings and event IDs across compatible releases. Consumers skip unknown events and trailing fields. Test the published C header with an independently built consumer.
- Event subscribers may receive user content. Diagnostic logs record event names, severity and correlation IDs only. Keep credentials, reasoning, raw errors, tool arguments and media out of logs. The host chooses the output destination and filters by `off`, `error`, `warn`, `info` or `debug`.

### C subscriptions

Create an agent with `ia_create` and use `ia_open_session` to associate a callback-driven session with it. Pass exactly one scope to `ia_subscribe`. Set `ia_hook.size` to `sizeof(ia_hook)` and `version` to `IA_VERSION`. Set the phase to `IA_BEFORE` for edits, `IA_POLICY` for final checks, `IA_AFTER` for outcomes or `IA_ON` for events. A callback may replace arguments only with a valid `ia_edit` handle. An empty name selects every operation and `IA_ALL_EVENTS` selects every event.

Drive the session with `ia_poll` on its owner thread. A hook can post a command with `ia_post`. The owner can cancel an individual call or action with `ia_cancel_operation`. Use `ia_unsubscribe` to release each registration, `ia_close` for the session and `ia_release` for the agent. The [C example](../../libraries/agent/test/consumer.c) shows both scopes. Configuration files, SQLite sessions and native tool registration are exposed by the C++ API.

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

Live2Desktop saves conversations in its application data directory. `Agent::open(file)` defaults to a `data` directory beside the configuration file. When constructing an agent from `ModuleConfig`, set `dataDirectory` for persistent storage or leave it empty for an in-memory session.

### Saved conversations

Use one C++ `Agent` per desktop profile. The SQLite catalog holds stable conversation IDs and editable titles, including empty conversations. `conversations()` lists them newest first. `openSession(id)` resumes an existing conversation or registers a host-chosen ID. The desktop opens `default` on first use.

```cpp
auto owner = agent::Agent::open("agent.json", "data");
auto chat = owner.createConversation("Planning");
auto session = owner.openSession(chat.id);
owner.renameConversation(chat.id, "Trip planning");
auto saved = owner.conversations();
```

Each conversation accepts one turn at a time. Poll every live session on the owner thread to overlap independent model requests. Keep one open session per ID. Each session has its own context, tools, approvals, history and cancellation. The desktop calls `setServices(nullptr)` when leaving a conversation to release the microphone and stop speech while its text request continues. Attach the foreground services with `setServices(devices)`.

Close the session before calling `owner.deleteConversation(chat.id)`. Deletion removes the title, messages, checkpoint and stored attachments. Submitting `/clear` removes the history and checkpoint while retaining the conversation. The catalog requires persistent storage.

### Conversation history

Keep three representations of a conversation. SQLite stores the original messages, timestamps, tool calls, results and checkpoints. Attachments retain their message ID, position, format, sequence number and timestamp. Tool images sent to a vision model follow their batch of results and identify the originating call. The session restores records in memory. Hosts can read up to 200 messages per page, using the first ID in a page as the exclusive upper bound for the next read. The context manager builds a smaller input for the model.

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

1. Reserve output capacity first. Estimate tokens from UTF-8 byte counts, with a higher weight for non-ASCII bytes and a fixed allowance per image. Include active skills, tool schemas and the next input. This estimate can differ from the provider’s tokenizer.
2. At the threshold, build a bounded extractive checkpoint from older complete turns. Each excerpt carries a message ID for `history_search`. Keep recent turns verbatim where space permits and preserve the active tool exchange.
3. Commit the checkpoint atomically. Reuse the prompt, checkpoint and tool ordering between compactions to preserve a stable request prefix.
4. If compaction fails, retain the previous checkpoint and all originals. Retry with the existing context only if it fits. Otherwise report a context limit error. An explicit `/compact` uses the same procedure.

The built-in provider includes tool exchanges during the active turn. Later turns retain the final answer. When a request advertises tools, each assistant message in the model context carries its saved `reasoning_content` if available, including answers without tool calls. Requests without tools omit reasoning. The library stores this data separately from display records and excludes it from search, speech and logs.

The chat view updates one row per tool call ID, including its status, result and associated images. Merge live events with saved rows by stable IDs. Reopening the window or restoring a conversation reads history without repeating requests or tool effects.

## Prompts, Agent Skills and tools

Load system prompt files in declaration order, then append inline instructions. Keep this prefix stable within a session. A skill contributes instructions for a particular task. A tool performs an operation.

### Skill lifecycle

Use the [Agent Skills format](https://agentskills.io/specification). Each skill directory contains a `SKILL.md` file with YAML frontmatter and Markdown instructions. Optional `references/`, `assets/` and `scripts/` directories hold supporting files.

1. **Discover.** Scan configured directories. Validate the name and description, report malformed or duplicate entries and advertise only metadata.
2. **Activate.** An explicit `/skill-name` prefix or a model request through `activate_skill` loads the selected instructions. Emit `skill.activated` once and count the instructions against the context budget.
3. **Use resources.** Read referenced files relative to the skill directory as needed. A bundled script can run only through an enabled execution tool and its normal policy checks.
4. **Release.** When the task ends, emit `skill.deactivated` and stop injecting its instructions into later requests. Preserve the conversation records.

### Tool registry

The session uses one registry for built-in, MCP and host tools. Every request carries the full schemas for enabled and available built-ins, including `history_search`, `shell` and `screenshot`. The session includes skill helpers when skills exist. Built-ins need no discovery and consume no retention slots.

When host or MCP tools are available, the model also receives `discover_tools` and a compact list of their names.

1. Call `discover_tools` with `{}` to browse or `{"query":"calendar"}` to search names and descriptions. Exact names come first. Keyword searches require every word and ignore ASCII case.
2. Each page returns up to four entries in `matches`, including each tool’s name, description and parameter schema. Pass the returned `next_cursor` as the sole `cursor` argument to continue. Restart the search when the session or available catalog changes.
3. Call a tool by its exact name. Searching leaves the advertised schemas unchanged. Every call, including a known name used without search, goes through availability, argument validation and the [same hooks](interaction.md#workflow-and-access-control).
4. After a successful call, subsequent requests include the full schema. The session keeps the 16 most recently used host or MCP tools and evicts the least recently used one. Denied and failed calls do not promote a tool. The selection survives turn boundaries and resets on `/clear` or session close.

Skill activation lasts for the current task. Retaining a tool schema across turns grants no permission to use it.

| Built-in tool | Default | Behavior |
|---|---|---|
| `history_search` | Enabled | Return bounded matches or a range around a message ID in the current conversation, including records covered by a checkpoint. |
| `screenshot` | Disabled | Capture through a platform implementation. Return an attachment and include image bytes in model input only when supported. |
| `shell` | Disabled | Execute through a platform implementation with cancellation, a timeout and bounded output. Report exit status and captured output. |

The `shell` tool takes `command` and an optional `timeout_ms` (10 seconds by default, clamped to 10–30,000 ms). A completed process returns `exit_code` and combined `output`. Nonzero exit status marks the call failed. Cancellation, timeout and output above 64 KiB stop execution. Windows PowerShell accepts up to 12,000 UTF-16 code units per command.

The `screenshot` tool takes `{}` and returns a PNG attachment up to 16 MiB. Windows and PipeWire also limit capture to 33,554,432 pixels. A change of capture target invalidates pending approval. See [platform requirements](configuration.md#skills-and-tools).

All three implementations and their platform code live in libagent. Live2Desktop displays their events. A host may register additional tools backed by physical capabilities, including avatar motions. Headless builds exclude capture. The registry reserves `screenshot` and `shell` even when unavailable. Session setup checks the requested capabilities and each call rechecks availability after approval.

### Wayland authorization

With screenshots enabled, opening a libagent session starts an asynchronous [ScreenCast portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html) request on a worker thread. Sessions opened by the same `Agent` share one grant. Live2Desktop opens its first session at startup and keeps the agent alive across conversation and character switches.

The portal selects one monitor and supplies a restricted PipeWire connection. No restore token is saved. The model receives the screenshot schema once the stream is ready. Each approved call activates the stream to read a frame, returns a PNG and pauses the stream. The runtime releases the stream once the agent and its sessions have closed. Revocation removes the tool from subsequent model requests. Hook decisions and the attachment policy still apply to each call.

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

Resolve the agent file relative to the host settings file. Resolve prompt and skill paths relative to the document that declares them. The host owns appearance, window placement and device selection. The library validates the agent document and accepts an application data directory for the database and attachments. Choose either `api_key_env` or `api_key` for each [authenticated service](configuration.md#service-credentials).

### Example agent.json

This example assumes a local chat service, an existing prompt file and a skills directory. The starter template keeps external services disabled. The numbers below are initial tuning suggestions. Compaction ratios apply to the input budget after reserving output tokens.

```json
{
  "logging": { "event_level": "info" },
  "model": {
    "enabled": true,
    "endpoint": "http://127.0.0.1:8888/v1/chat/completions",
    "model": "chat-model",
    "api_key": "",
    "api_key_env": "",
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

## Implementation decisions

- **Hook policy.** Workflow hooks prepare a typed request. Access hooks evaluate that exact request and can pause it for host approval. Observers receive the outcome.
- **Storage.** SQLite and separate attachment files are the persistence mechanism. The host chooses the data location.
- **Scope.** The first release covers speech, user-triggered listening and a generic asynchronous action contract. Hosts can supply future motion and rendering implementations.
