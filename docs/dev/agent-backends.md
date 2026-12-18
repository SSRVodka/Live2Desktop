# Agent backend design

This proposal describes the next revision of [agent integration](interaction.md#agent-backends). Today [Session](../../libraries/interaction/core/session.cpp) passes a history snapshot to the backend and coordinates tool batches. The proposed contract gives each backend control of the entire run, including any number of model requests and tool calls.

## Integration boundary

A host selects one backend for a conversation. A framework can coordinate several agents internally and present one backend to the host. Changing the displayed character leaves the conversation and its active run intact.

```mermaid
flowchart TB
    Host["Live2Desktop or another host"] <-->|Input, transcript and playback| Session["libinteraction session"]
    Session <-->|Current turn, output and cancellation| Port["IAgentBackend"]
    Port --> Adapter["External framework adapter"]
    Adapter <--> Service["Local framework or remote service"]
    subgraph Builtin["libagent"]
        Runtime["Built-in agent"]
        Runtime <--> Context["History and context compaction"]
        Runtime <--> Model["Provider adapter"]
        Runtime <--> Tools["Tool registry"]
        Tools --> History["history_search"]
        History --> Context
        Tools --> Capture["screenshot"]
        Tools --> Command["shell"]
        Tools --> MCP["MCP clients"]
        Capture --> Platform["Platform implementations"]
        Command --> Platform
    end
    Port --> Runtime
```

The host creates a backend and attaches it to a session. The built-in agent and framework adapters depend on the public interaction contract. A host using only a remote backend can omit `libagent`, its database and its tool dependencies.

## Minimal C++ contract

The following signatures illustrate the proposed interface. Bind the conversation when creating the backend. Keep provider options, credentials and storage handles out of the turn.

```cpp
class IAgentBackend {
public:
    virtual ~IAgentBackend() = default;
    virtual Capabilities capabilities() const = 0;
    virtual void submit(Turn turn, RunOutput output) = 0;
    virtual void cancel(Operation run) = 0;
};
```

- `Capabilities` advertises input and output modalities independently. A text-only adapter can submit a single final answer. The session checks support before interrupting existing work.
- `Turn` carries a session-issued run ID and only the new input, including owned text, attachments or bounded stream handles. The backend maps the conversation to its own thread or storage key.
- `RunOutput` is a value handle bound to that run. It accepts provisional text, committed text, media, optional tool progress and a terminal result. It queues owned data on the session executor and exposes [stream backpressure](interaction.md#inside-the-library). An adapter can finish with final text or finish a previously streamed answer without repeating it.
- `cancel` requests cancellation of one run. The session closes its output handle first, publishes cancellation once and immediately accepts new input. A backend without remote cancellation support detaches the local consumer. Late writes return `Closed`, including after session destruction.

Each accepted run has one terminal outcome. Completion ends generation while already committed speech may continue playing. A backend failure ends the run with a public error. The session serializes callbacks even when a backend responds inside `submit`. The host detaches the session before destroying the backend, and the backend stops its producers before unloading.

Keep this C++ interface within a compatible toolchain. Preserve the [C callback interface](../../libraries/interaction/include/interaction/interaction.h) for independent consumers. The design requires no runtime plugin discovery.

## What the session observes

| Backend | Input received | Work owned by the backend | Output seen by the session |
|---|---|---|---|
| Text-only adapter | New text | Send one request | Final answer or failure |
| Remote framework | New input for a bound thread | Manage remote history, delegation and tool execution | Streamed output and optional progress |
| Built-in agent | New multimodal input | Persist the turn, construct model context, execute tools and continue inference | Committed text, media, tool progress and completion |

Move history mutation and tool continuation out of `IAgentBackend` and `Session`. The session keeps a read-only presentation snapshot for the current view. A backend may separately offer paged transcript reads with stable message IDs. Reopening the chat merges saved rows and live events by ID without submitting input or repeating a tool. A backend without a history reader can still participate in a live session.

A tool update carries a run ID, call ID, display name, status and optional display details or attachment references. Calls can finish in any order while text and speech continue. Only the backend associates the result with the model request and resumes inference. The UI updates one row per call. Provider reasoning and raw continuation data stay private to the backend.

## Built-in tools

Package tool definitions, argument handling, execution, cancellation and platform implementations in `libagent`. Live2Desktop displays tool events and attachments through the same path it uses for a remote agent. Another host can use the built-in tools without linking Live2Desktop or Cubism.

| Tool | Default | Implementation inside libagent |
|---|---|---|
| `history_search` | Enabled | Search the current conversation or fetch a bounded range by message ID. Read the original records even after context compaction. |
| `screenshot` | Disabled | Capture through a platform implementation and return an image attachment. Include image data in model input only when the selected model accepts it. |
| `shell` | Disabled | Run a command through a platform implementation with cancellation, a timeout and bounded output. Return exit status and captured output. |

Register only enabled tools with available implementations. Apply the same rule to discovery and direct invocation. A skill can request a tool but cannot enable it. Keep operating-system dependencies private to the relevant source files. A headless build can supply test implementations or omit unsupported tools.

## Configuration and context

The host accepts one `agent` object with a `backend` identifier and a `config` value. An inline object and a path to a JSON object supply the same backend-specific options. Resolve the file path relative to the host settings file. Pass the containing directory of the resolved document to the backend for relative prompt and skill paths. Each backend validates its own options. Speech, appearance and event logging remain host settings.

The built-in agent keeps original messages, tool records and media references separate from model context. At a token threshold it summarizes older completed turns into a checkpoint and retains recent turns verbatim. Keep that prefix stable between checkpoints. Preserve an active tool exchange and any provider-required continuation fields together. On compaction failure retain the previous checkpoint and original history. Load external prompt files in order, advertise skill metadata and load full instructions and tool schemas on demand.
