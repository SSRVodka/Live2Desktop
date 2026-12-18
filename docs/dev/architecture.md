# Live2Desktop and the multimodal agent library

> This page describes the current implementation. See the [Stage 10 proposal](libagent.md) for the planned libagent architecture.

## Background and purpose

The event-driven library lets agents **interact in real time through text, speech and images**. While an avatar speaks, the agent can generate the next part of its answer and run tools. The user can interrupt at any point.

In a sequential agent workflow, the application waits for one step to finish before presenting the next. If a voice client waits for the entire answer before requesting speech, the avatar stays silent while text appears in chat. A slow tool call can make that pause long enough to break the sense of a live conversation.

Suppose a user asks, "Explain a solar eclipse and draw it." The avatar can begin explaining how the Moon moves between Earth and the Sun while a drawing tool prepares the illustration and the agent generates the next sentence. The image can appear as soon as it is ready. If the user interrupts, the avatar can stop speaking immediately.

The library [coordinates these activities](interaction.md#concurrent-output) across agent frameworks. The backend decides which work can proceed independently. The library delivers each output when it is ready and keeps related streams in sync. Live2Desktop is the first host.

## System architecture

A host opens a session, attaches an agent backend for conversation and supplies input. The library returns typed events and output streams. A text-only application can use the same session API without initializing audio, Qt or a renderer.

Each host runs its own library instance. The arrows show two-way communication, including calls within one process.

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
        Speech["OpenAI protocol codecs<br/>Optional speech processing"]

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
    Speech <--> Transport[Host transport] <--> Audio

    classDef host fill:#eff6ff,stroke:#3973b7,color:#183552
    classDef core fill:#e1f6ef,stroke:#168270,color:#0d4138
    classDef port fill:#ffffff,stroke:#168270,color:#0d4138
    classDef service fill:#fff5df,stroke:#b37a24,color:#513719
    class Desktop,Other,Transport host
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

- **Session API.** Expose commands, subscriptions, snapshots and stream handles. Build the Qt-free C++17 library as a DLL, a shared object or a static library. For independent binary consumers, use a versioned C ABI with opaque handles and borrowed callback buffers. Use the C++ API with a compatible compiler and runtime.
- **Interaction controller.** Process [typed events](interaction.md) in order per session. Track turns, active operations and cancellation. The same controller can finish a run while its output is still playing.
- **Streams.** Carry ordered text deltas, audio frames and supported visual content. Link streams to their session and operation IDs. Use bounded buffers for media and keep large payloads off the control queue. Report duplicate, full, closed, gap and invalid input through the stream API. Report run and playback transitions through session events.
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

## Live2Desktop integration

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

Qt owns the microphone, speaker, windows and graphics context. Qt supplies captured PCM, reports the device format and returns actual playback progress to the session. The library converts audio for each destination and computes amplitude at the reported playback position. The character controller maps that value to mouth movement and selects supported expressions for activity. Switching characters preserves the conversation, active run and playback position.

The host chooses the renderer at composition time. A future 3D implementation can supply its own loader, surface and action capabilities. Only Cubism ships in this phase. The session never receives engine-specific parameters.

The [window adapter](hyprland.md) handles placement independently of the session. A host with no avatar can omit this entire presentation layer.

## Distribution and reuse

[libraries/interaction](../../libraries/interaction) builds independently with CMake. Its headers define the public API. The host supplies an executor, network transport and device access. The library ships session coordination, backend interfaces, OpenAI protocol codecs and in-memory stream processing.

```sh
cmake -S libraries/interaction -B build-lib -DBUILD_SHARED_LIBS=ON
cmake --build build-lib --config Release
cmake --install build-lib --prefix ./install --config Release
```

Set `INTERACTION_AUDIO=OFF` to omit PCM conversion and `INTERACTION_OPENAI=OFF` to omit the codecs and the nlohmann/json dependency. Consumers can use `find_package(interaction CONFIG REQUIRED)` and link the `interaction` target. Set `CMAKE_PREFIX_PATH` to the install prefix.

| Consumer | Build and interface |
|---|---|
| Native C++17 application | C++ API with scoped ownership. Link statically (`.lib` or `.a`) or use the shared library. |
| Independent binary or language binding | Windows DLL or Linux `.so` with a versioned C ABI, opaque handles and explicit status codes. A C++ wrapper can use the same ABI. |
| Headless host | Build and run without Qt, Cubism, a display, audio hardware or a bundled inference engine. Supply a backend or use individual stream operations. |

The [C API](../../libraries/interaction/include/interaction/interaction.h) supports host callbacks, text, images and native audio frames. Check `ia_version()` against `IA_VERSION`. Callback buffers expire on return. Release a copied answer with `ia_free`. Detach producers and call `ia_close` outside callbacks before unloading the library. The [C consumer](../../libraries/interaction/test/consumer.c) demonstrates ownership. Use the [C++ API](../../libraries/interaction/include/interaction/session.h) for capture, synthesis, tool batches and playback notifications.

### Dependency cleanup

The desktop uses Qt 5.15, Cubism Native 5-r.5, stb for textures, nlohmann/json for settings and protocol codecs, and mcp.cpp for tools. MCP carries its own HTTP header. Speech runs through [service endpoints](speech.md) and in-memory conversion. The desktop bundles no inference model, external converter or separate downloader.

Linux shared desktop builds use the same relative library lookup paths before and after installation. The executable searches `$ORIGIN/../lib` and project libraries search `$ORIGIN`. For a Linux package use `cmake --install build --component Desktop --prefix pack/usr`. The install rules select current targets, resources, shaders and the clean settings template. Test packaging from a recursive checkout with an empty build directory.

## Current implementation

`interaction` owns session and audio processing. `application_core` retains the WAV reader for Cubism motion assets. `SessionServices` describes the operations the controller can request. `desktop` supplies Qt adapters for network, audio, workers, windows and input. `settings` converts files to C++ values. Keep Qt, Cubism and provider types out of the controller and its public interfaces.

`main` owns the instance lock, catalog, service adapter and main window in that order. The adapter owns one in-memory `Session` for the lifetime of the app. The tray opens one non-modal chat window. The chat header uses the character name and activity without capturing the OpenGL surface. Hiding chat preserves the draft and the selected character. Changing the avatar preserves the agent configuration, conversation and outstanding operations.

### Chat presentation

The desktop uses Qt 5 Widgets. [ChatBox](../../src/gui/chatBox.cpp) handles composition and presents activity, speech and service errors separately from the conversation. [ChatModel and BubbleDelegate](../../src/gui/transcript.cpp) present the backend snapshot and the current response. Completed messages retain their timestamps. When a stream ends the model replaces its provisional row in place. Cancellation removes the unfinished suffix. Readers who scroll up stay at their current position.

The chat window starts at 420 by 720 logical pixels where space permits. Qt restores its geometry independently of the avatar, subject to compositor policy. The [theme manager](../../src/gui/theme.cpp) applies a palette and widget styling to application controls. The delegate uses the same [theme values](configuration.md#appearance) for transcript painting. The OpenGL surface retains its transparent background.

### Session protocol

All commands and completions enter the session on the GUI thread. Each asynchronous operation gets a new ID. A completion must match both the ID and the current phase. Treat these three state machines independently.

| State | Transitions and ownership |
|---|---|
| Generation | An accepted submission appends one user message and starts a request. Deltas extend the partial reply. A tool batch appends one result per call ID in order and resumes generation once. Cancellation or failure discards the unfinished turn. |
| Capture | The hotkey or chat button that starts recording owns the microphone through transcription. Starting capture stops synthesis or playback. A final transcript enters chat as user text when a chat backend is enabled. With transcription alone, the chat view displays the transcript. |
| Playback | A committed span or local `/say` starts synthesis. The first device write starts playback. The output clock drives RMS sampling. Stop, error or interruption clears it. Local `/clear` clears history and stops speech. |

The Qt network adapters own pending replies. Recognition runs on a dedicated thread. One worker serializes MCP calls. Cancellation prevents queued calls from starting and discards late results. An already executing tool can still finish and produce external effects. On shutdown the adapter aborts pending network work, stops audio and waits for workers before releasing the listener and stdio clients. Process signal handlers only set a flag for the Qt event loop.

### Rendering

`AnimeWidget` owns frame timing, pixel dimensions, pointer input and the current GL context. It creates one `AvatarEngine` and destroys it with the context current. The Cubism Native 5-r.5 implementation owns SDK initialization, the model, textures and render targets. A future engine can provide its own loader and capabilities through this interface.

Prepare a replacement model while retaining the current one. Run the selection callback only after the new assets load. Swap models only when that callback succeeds. Playback belongs to the host, so switching models continues the same audio stream. A present RMS sample, including silence, takes precedence over motion audio. Cubism applies a total gain of 6.4.
