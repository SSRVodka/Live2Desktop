# Live2Desktop and the multimodal agent library

## Background and purpose

The proposed event-driven library lets agents **interact in real time through text, speech and images**. While an avatar speaks, the agent can generate the next part of its answer and run tools. The user can interrupt at any point.

In a sequential agent workflow, the application waits for one step to finish before presenting the next. Live2Desktop currently [waits for the entire reply](speech.md#where-latency-accumulates) before requesting speech. Even if text appears immediately in chat, the avatar stays silent. A slow tool call can make that pause long enough to break the sense of a live conversation.

Suppose a user asks, "Explain a solar eclipse and draw it." The avatar can begin explaining how the Moon moves between Earth and the Sun while a drawing tool prepares the illustration and the agent generates the next sentence. The image can appear as soon as it is ready. If the user interrupts, the avatar can stop speaking immediately.

The library [coordinates these activities](interaction.md#concurrent-output) across agent frameworks. The backend decides which work can proceed independently. The library delivers each output when it is ready and keeps related streams in sync. Live2Desktop is the first host.

## Proposed system architecture

A host opens a session, attaches an agent backend for conversation and supplies input. The library returns typed events and output streams. A text-only application can use the same session API without initializing audio, Qt or a renderer.

The diagram shows the proposed design. The [current implementation](#current-implementation) still uses a static application core. Each host runs its own library instance. The arrows show two-way communication, including calls within one process.

```mermaid
flowchart TB
    subgraph Hosts["Host applications"]
        Desktop["Live2Desktop (Qt)<br/>Chat, devices and Live2D"]
        Other["Other applications<br/>Agent clients and services"]
    end

    subgraph Library["Event-driven multimodal library (C++17)"]
        API["Session API<br/>Commands and typed events<br/>Input and output streams"]
        Control["Interaction controller<br/>Ordering and cancellation<br/>Session and turn state"]
        Media["Stream processing<br/>Text, audio and images<br/>Buffers and timing"]
        Agent["IAgentBackend<br/>Runs, tools and capabilities"]
        Speech["OpenAI Audio client<br/>Optional speech processing"]

        API <--> Control
        API <--> Media
        Control <--> Agent
        Media <--> Agent
        Media <--> Speech
    end

    Local["Built-in agent<br/>Chat API and MCP"]
    Framework["Framework adapter<br/>Local or remote agent"]
    Custom["Custom agent<br/>Provided by host"]
    Audio["Audio service<br/>HTTP and optional Realtime"]

    Desktop <--> Library
    Other <--> Library
    Agent <--> Local
    Agent <--> Framework
    Agent <--> Custom
    Speech <--> Audio

    classDef host fill:#eff6ff,stroke:#3973b7,color:#183552
    classDef core fill:#e1f6ef,stroke:#168270,color:#0d4138
    classDef port fill:#ffffff,stroke:#168270,color:#0d4138
    classDef service fill:#fff5df,stroke:#b37a24,color:#513719
    class Desktop,Other host
    class Control,Media core
    class API,Agent,Speech port
    class Local,Framework,Custom,Audio service
    style Hosts fill:#f8faff,stroke:#a7c2e5,color:#183552
    style Library fill:#f2fcf9,stroke:#168270,stroke-width:2px,color:#0d4138
```

| Layer | Responsibilities | Deployment |
|---|---|---|
| Host application | User input, devices, presentation, settings and window placement | Live2Desktop uses Qt and Live2D. Other hosts supply their own adapters. |
| Multimodal library | Session state, event ordering, streams, cancellation and agent integration | C++17 in the host process, independent of UI, renderer and inference frameworks |
| Agents and inference services | Conversation memory, tools and model execution | Embedded agent logic or local and remote services. Chat, recognition and synthesis can run in different places. |

### What the library owns

- **Session API.** Expose commands, subscriptions, snapshots and stream handles. Build the Qt-free C++17 library as a DLL, a shared object or a static library. For independent binary consumers, use a versioned C ABI with opaque handles and a C++ wrapper. Keep C++ object layouts and framework types private.
- **Interaction controller.** Process [typed events](interaction.md) in order per session. Track turns, active operations and cancellation. The same controller can finish a run while its output is still playing.
- **Streams.** Carry ordered text deltas, audio frames and supported visual content. Link streams to their session and operation IDs. Use bounded buffers for media and keep large payloads off the control queue. Publish stream start, completion, failure and cancellation as events.
- **Audio processing.** The optional [audio module](speech.md#audio-processing) converts PCM and WAV streams in memory, buffers playback and supplies amplitude for lip sync. A text-only host can build the library without audio dependencies.
- **Agent integration.** Select one [`IAgentBackend` implementation](interaction.md#agent-backends) per conversation. It advertises supported inputs and outputs, accepts runs and cancellation, and reports message, tool and completion events. The selected backend owns conversation history, memory, tool execution and retries. A framework adapter maps its own protocol to this contract.

### Routing a turn

| Input and backend | Route through the library |
|---|---|
| Text with an image, vision-capable agent | Send both parts in one turn. Stream the answer to the host. If a required input is unsupported, report it before starting the run. |
| Microphone, text-only agent | Transcribe the utterance once, run the agent and synthesize committed response segments when voice output is enabled. |
| Microphone, agent with native audio input and output | Exchange audio directly with the backend. Play the returned audio once. Treat accompanying transcripts as captions. |
| Existing agent application using only speech | The host can submit audio for transcription or committed text for playback without starting a second agent loop. |

Select input and output routes independently. For example, an agent can accept audio directly and return text for synthesis. Use the [OpenAI Audio contract](speech.md) for optional speech processing. The host resolves [configuration](configuration.md) into typed options for each session. A session requires only the capabilities its chosen route uses.

## Proposed Live2Desktop integration

```mermaid
flowchart TB
    Input["Qt chat and hotkeys<br/>Microphone"] -->|Commands and input| Session["Multimodal session"]
    Session -->|Text and state| UI["Chat view"]
    Session -->|Audio samples| Output["Qt audio output"]
    Output -->|Playback position| Session
    Session -->|Activity, cues and amplitude| Character["Character controller"]
    Character -->|Supported actions| Engine["AvatarEngine"]
    Engine --> Cubism["Live2D Cubism"] --> Widget["Qt OpenGL window"]
    Engine -.-> Future["Future renderer"]
    Widget <--> Placement["Window placement"]
    Placement <--> Native["Qt geometry<br/>Windows and X11"]
    Placement <--> Hypr["Unix sockets<br/>Hyprland"]

    classDef host fill:#eff6ff,stroke:#3973b7,color:#183552
    classDef core fill:#e1f6ef,stroke:#168270,color:#0d4138
    class Input,Output,Character,Widget,UI,Placement,Engine,Cubism,Native,Hypr host
    class Session core
```

Qt owns the microphone, speaker, windows and graphics context. Qt supplies captured PCM, reports the device format and returns actual playback progress to the session. The library converts audio for each destination and computes amplitude at the reported playback position. The character controller maps that value to mouth movement and selects supported actions for activity and emotion. Switching characters preserves the conversation, active run and playback position.

The host chooses the renderer at composition time. A future 3D implementation can supply its own loader, surface and action capabilities. Only Cubism ships in this phase. The session never receives engine-specific parameters.

The [window adapter](hyprland.md) handles placement independently of the session. A host with no avatar can omit this entire presentation layer.

## Distribution and reuse

Start in this repository. Give `libraries/interaction` a standalone CMake build, tests and installable headers. The layout below describes the target boundaries.

```text
Live2Desktop/
  libraries/interaction/
    include/       Public session, event and stream API
    core/          Session transitions and operation lifetimes
    events/        Typed commands, events and subscriptions
    streams/       Text, audio and image buffers and timing
      audio/       Optional PCM conversion, WAV handling and amplitude analysis
    agents/        Backend interfaces and adapters
    protocols/     OpenAI-compatible chat and audio protocols
    bindings/      Versioned C ABI
  src/
    application/   Composition, settings and session wiring
    character/     Activity and expression
    rendering/     AvatarEngine and Cubism
    gui/           Qt widgets and device adapters
    platform/      Window placement and OS integration
  test/
  docs/
```

| Consumer | Build and interface |
|---|---|
| Native C++17 application | C++ API with scoped ownership. Link statically (`.lib` or `.a`) or use the shared library. |
| Independent binary or language binding | Windows DLL or Linux `.so` with a versioned C ABI, opaque handles and explicit status codes. A C++ wrapper can use the same ABI. |
| Headless host | Build and run without Qt, Cubism, a display, audio hardware or a bundled inference engine. Supply a backend or use individual stream operations. |

Expose the ABI version before session creation. Define lengths and encodings on buffers and provide matching release functions for library-owned objects. Callback views last until return unless retained. Translate exceptions into errors at the boundary. Keep STL, JSON, Qt and SDK types out of the C ABI. Support host-provided backends through a versioned callback table.

Serialize event callbacks per session. Hosts dispatch GUI updates on their own thread. Commands from callbacks queue behind the current transition. Stop accepting work on close, cancel operations and drain callbacks before releasing the host context or unloading the library.

## Next phase delivery order

1. Extract the [session, events and streams](interaction.md) and define the [configuration](configuration.md) types alongside the backend contracts. Exercise cancellation and stream ordering in a second, headless host.
2. Move the built-in chat and MCP loop behind the backend interface. Exercise interchangeable native and external adapters. Implement the settings loader and editor against a single schema. Package only clean defaults.
3. Replace both FFmpeg subprocesses with [in-process audio streaming](speech.md#audio-processing). Route speech services, native agent audio and multimodal turns through the same session. Connect Qt devices, chat, character behavior and Cubism. Deliver [window placement](hyprland.md) independently of service integration.
4. Verify the shared and static builds, C consumer, first launch, settings persistence across restarts and end-to-end interruption. Measure speech latency and lip sync. Validate reuse with both hosts before freezing the ABI or moving the library to a separate repository.

### Dependency cleanup

Remove unused dependencies in the same change that replaces their last consumer. Verify the result from a fresh recursive checkout and an empty build directory so cached headers and libraries cannot hide missing dependencies.

| Dependency | Action for this phase |
|---|---|
| `thirdParty/sv.cpp` and its nested GGML build | Replace local recognition with the [speech service](speech.md). Remove `svcore` from **both** STT and TTS, the local STT server and model-dependent test, GGML build flags, model download script and packaging steps. Cover recognition with service fixtures. |
| `thirdParty/httplib.cpp` | Remove the unused standalone submodule. The MCP implementation includes its own `common/httplib.h`. Exercise MCP tool calls after removal. |
| FFmpeg executable | Remove both process invocations and related build options. Verify capture, transcription, synthesis and playback with FFmpeg absent. |
| Remaining third-party code | Check each direct dependency against build, test and packaging consumers. Keep `stb` for textures, nlohmann/json for settings and MCP for tools while those consumers use them. Remove other unused entries and keep required notices. |

Remove obsolete Git submodule entries and tracked submodule paths together. Update build scripts, examples, tests and both READMEs to match the delivered behavior. Check the packaged application for unwanted binaries and speech models.

## Current implementation

`application_core` contains the C++17 session controller and PCM analysis. It depends only on the standard library. `SessionServices` describes the operations the controller can request. `desktop` supplies Qt adapters for network, audio, workers, windows and input. `settings` converts files to C++ values. Keep Qt, Cubism and provider types out of the controller and its public interfaces.

`main` owns the instance lock, catalog, service adapter and main window in that order. The adapter owns one in-memory `Session` for the lifetime of the app. The chat dialog subscribes to changes and rebuilds its view from the session when reopened. Changing the avatar preserves the agent configuration, conversation and outstanding operations.

### Session protocol

All commands and completions enter the session on the GUI thread. Each asynchronous operation gets a new ID. A completion must match both the ID and the current phase. Treat these three state machines independently.

| State | Transitions and ownership |
|---|---|
| Generation | An accepted submission appends one user message and starts a request. Deltas extend the partial reply. A tool batch appends one result per call ID in order and resumes generation once. Cancellation or failure discards the unfinished turn. |
| Capture | The hotkey or chat button that starts recording owns the microphone through transcription. Starting capture stops synthesis or playback. A valid transcript goes through the same submission path as typed text. |
| Playback | A completed speakable reply or local `/say` starts synthesis. The media player's playing signal starts WAV analysis. Stop, error or interruption clears it. Local `/clear` clears history and stops speech. |

The Qt network adapters own pending replies. Recognition runs on a dedicated thread. One worker serializes MCP calls. Cancellation prevents queued calls from starting and discards late results. An already executing tool can still finish and produce external effects. On shutdown the adapter aborts pending network work, stops audio and waits for workers before releasing the listener and stdio clients. Process signal handlers only set a flag for the Qt event loop.

### Rendering

`AnimeWidget` owns frame timing, pixel dimensions, pointer input and the current GL context. It creates one `AvatarEngine` and destroys it with the context current. The Cubism Native 5-r.5 implementation owns SDK initialization, the model, textures and render targets. A future engine can provide its own loader and capabilities through this interface.

Prepare a replacement model while retaining the current one. Run the selection callback only after the new assets load. Swap models only when that callback succeeds. Playback belongs to the host, so switching models continues the same WAV. A present RMS sample, including silence, takes precedence over motion audio. Cubism applies a total gain of 6.4.
