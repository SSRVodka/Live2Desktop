# Live2Desktop developer guide

Live2Desktop is the desktop application. It renders the character, presents chat and manages windows, shortcuts and audio devices. The reusable C++ library, libagent, manages conversations, tools and events. Start with the [user guide](../../README.md) if you already have the desktop application.

## Build and integrate

- [Build from source](building.md) covers dependencies, Linux and Windows builds, tests and packaging.
- [Embed libagent](embedding.md) shows how to link the installed library, open a conversation and receive a reply in a C++ application. It also links to the C API example.

## How the application works

| Guide | What it covers |
|---|---|
| [Architecture](architecture.md) | Why the project exists, module boundaries and how a turn reaches the avatar |
| [Configuration](configuration.md) | Service settings, credentials, local data, tools and appearance |
| [Agent design](libagent.md) | Providers, conversations, history, context compaction, skills and tools |
| [Sessions and events](interaction.md) | Hooks, access control, concurrent output, cancellation and logging |
| [Speech and listening](speech.md) | Transcription, synthesis, audio processing, playback and lip sync |
| [Hyprland](hyprland.md) | Global recording shortcuts, avatar placement and compositor communication |

- [MCP transports](mcp.md) covers stdio, legacy SSE and Streamable HTTP configuration.
