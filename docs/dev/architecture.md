# Live2Desktop and libagent

[libagent](libagent.md) runs the conversation. Live2Desktop connects it to Qt 5, Live2D and audio devices. See [build instructions](building.md), [embedding examples](embedding.md) and [desktop settings](configuration.md#current-desktop-build).

## Background and purpose

Imagine asking a desktop character to explain a solar eclipse and draw it. The character can start speaking while a tool draws the illustration, show the image as soon as it arrives and continue explaining. If the user interrupts, the microphone can take over without waiting for the drawing to finish.

A sequential loop makes the user wait for each step. The [libagent design](libagent.md) lets generation, tool execution, playback and physical actions progress independently. Live2Desktop is the first host. A second host can use the same agent without a GUI, avatar or audio device.

## System architecture

```mermaid
flowchart TB
    Desktop["Live2Desktop"] <--> API
    Other["Other applications"] <--> API
    subgraph Agent["libagent"]
        API["Agent, Session, public hooks and extensions"]
        API <--> Runtime["Session and run state"]
        Runtime <--> Context["Prompts, skills and context compaction"]
        Context <--> History["History and media"]
        Runtime <--> Provider["Model provider"]
        Runtime <--> Tools["Tool registry"]
        Runtime <--> Events["Ordered events and streams"]
        Events <--> Physical["Physical coordinator"]
        Tools -->|Physical actions| Physical
        API <--> Events
    end
    Provider <--> Model["Model service"]
    Tools <--> MCP["MCP servers"]
    Physical <--> Voice["Speech services and host devices"]
```

| Boundary | Responsibility | Extension point |
|---|---|---|
| Application | Configure the agent, present the conversation, own devices and supply the application data directory | Public commands, snapshots, [hooks](interaction.md) and device adapters |
| libagent | Run conversations, manage context and tools, deliver media and coordinate physical actions | Model providers, registered tools and physical capabilities |
| External services | Perform inference or execute requested operations | Provider protocols, [speech endpoints](speech.md) and MCP |

The host opens an agent from [inline settings or an agent file](configuration.md). It opens or resumes a conversation and submits new input. The library owns model requests, retries, tool continuation and persistence. Applications can use the same interfaces through a versioned C ABI or typed C++ wrappers.

### What the library owns

- **Session.** Serialize changes to a conversation. Assign a run ID to each accepted turn. Track recording, generation, playback and actions independently.
- **Context.** Build the model request from ordered prompts, a stable checkpoint, recent turns, selected skills and tool definitions. Keep the [original history](libagent.md#history-and-context-compaction) available for retrieval.
- **Tools and skills.** Load [Agent Skills](libagent.md#skill-lifecycle) on demand. Execute built-in tools, MCP calls and host extensions through one registry. The library includes the platform implementations for screenshots and command execution.
- **Physical coordinator.** Handle [automatic and manual speech](speech.md), user-triggered listening and the lifecycle of physical actions requested through tools.
- **Events and streams.** Publish state changes in session order. Carry media in bounded streams and expose playback progress to the host. Slow observers can recover from a snapshot.

### Routing a turn

| Input | Route |
|---|---|
| Text with an image | Check model capabilities before accepting the turn. Store the original image and include it in model input when supported. |
| User starts recording | Check availability before interrupting playback. For text input, transcribe once and submit a nonempty final transcript. With the model disabled, display the transcript. |
| Model accepts or returns audio | Choose each direction independently. Skip the corresponding speech service and treat transcripts accompanying output audio as captions. |
| Committed answer text | Show the answer. If automatic speech is enabled, synthesize each new speakable span once, including a complete non-streamed answer. |
| Explicit speech request | Speak the supplied text without invoking the model. Manual playback remains available with automatic speech off. |
| Tool requests an asynchronous action | Return the accepted action ID to the model. Report the actual outcome separately, even when it arrives after generation ends. |

## Live2Desktop integration

```mermaid
flowchart TB
    Input["Chat, hotkeys and microphone"] -->|Commands and PCM| Session["Public libagent API"]
    Session -->|Snapshots and events| UI["Chat view"]
    Session -->|Playback frames| Device["Qt audio output"]
    Device -->|Playback position| Session
    Session -->|Activity and amplitude| Character["Character controller"]
    Character --> Engine["AvatarEngine"]
    Engine --> Cubism["Live2D Cubism"] --> Widget["Qt OpenGL window"]
    Widget <--> Placement["Window placement"]
    Placement <--> Native["Qt geometry on Windows and X11"]
    Placement <--> Hypr["Hyprland Unix sockets"]
```

Live2Desktop uses the public API for every agent operation. Qt owns the microphone, speaker, windows and graphics context. The host reports device formats and playback position. The library converts audio and computes amplitude for the frames actually played. The character controller maps activity and amplitude to supported expressions and mouth movements.

The character, conversation and run have separate identities. Changing characters preserves the conversation, tool calls and playback position. Window placement belongs to the [desktop adapter](hyprland.md) and survives independently of the session.

### Chat presentation

The Qt 5 Widgets chat window starts at 420 by 720 logical pixels where space permits. The header shows the conversation title, character and activity. Open **Conversations** to create, rename, switch or delete chats. The picker marks the current chat and busy conversations. Each chat keeps its own unsent text and image in memory. Only the selected conversation ID survives a restart alongside the saved history.

The [desktop adapter](../../src/modules/sessionAdapter.cpp) polls the selected session and any background sessions still generating replies. Switching detaches the previous session from the shared audio devices, stops recording and playback, and connects the selected session to the avatar and chat. Late audio callbacks carry unique operation IDs. Inactive sessions close when their turns finish. The adapter retains background errors for the corresponding conversation. Character switches leave the selected conversation unchanged.

[Live2Desktop](../../src/modules/conversationTitles.cpp) requests a title once after the first successful exchange in a new chat. A separate in-memory session uses the same model and credentials with a dedicated prompt and short excerpts of the user message and final answer. It has no devices, advertised tools, skills, attachments or persistent history. The desktop applies the result by conversation ID, even if the user switches away. A manual name takes priority. Clearing or deleting a chat discards an outstanding title request. A failed title request leaves the existing name and chat intact.

Deletion requires confirmation. Stop a busy turn or wait for it to finish first. Deleting the last conversation opens a new empty chat. The `/clear` command keeps the current title and ID.

On opening, chat renders the newest 100 records and any active reply. Scrolling to the top requests earlier messages through `Session::page(beforeId, limit)`. The first visible message anchors the scroll position as older rows are inserted. Streaming replies and tool rows update in place. A tool row shows the call, status, result and attachments. If an asynchronous tool starts a gesture, the row can distinguish acceptance from the final action outcome. Restoring a view never repeats tool execution.

### Rendering

`AnimeWidget` owns frame timing, pixel dimensions, pointer input and the current graphics context. It creates one [AvatarEngine](../../src/core/avatar.h) and releases it with the context current. The Cubism implementation owns model resources, animation and drawing. A future renderer can implement the same interface.

Prepare a replacement model before committing the selection. Keep the previous model on failure. A present speech amplitude, including silence, takes precedence over motion audio. Playback drain or interruption clears the override. A host that needs an explicit motion such as `point_at` can register it as a tool backed by its own renderer.

## Distribution and reuse

Live2Desktop uses the same public interfaces as other hosts. The [build guide](building.md) covers desktop packaging and standalone builds. The [embedding guide](embedding.md) shows how to use libagent in another application.
