# Configuration for multimodal sessions

> This page describes the current implementation. See the [Stage 10 proposal](libagent.md#configuration) for the planned libagent settings format.

The [desktop](architecture.md#live2desktop-integration) configures the agent, transcription and synthesis independently. A text-only agent needs only its own profile. An application with its own agent can use either speech service on its own.

## Ownership

| Owner | Persistent data | What crosses the boundary |
|---|---|---|
| Desktop composition | Versioned user settings, selected agent, speech routes and credential references | Typed options for the selected backend and each enabled service |
| Agent backend | Conversation history, tools in progress and any checkpoints | Conversation IDs, snapshots and [events](interaction.md) |
| Desktop and renderer | Catalog, selected character, asset metadata and [window placement](hyprland.md) | Supported actions, playback progress and presentation state |
| Inference service | Model files, runtime parameters and hardware choices | Service endpoint, model identifier and supported protocol features |

The library accepts C++ values or their C ABI equivalents. It never locates desktop files, reads environment variables or depends on Qt settings. The desktop uses nlohmann/json for document edits, validates values in Qt-free code and supplies credentials only to the relevant adapter. Other hosts can construct sessions entirely in memory.

## Settings schema

Open **Service settings** in the tray menu. On first launch the editor shows the [starter configuration](../../config/settings.json) embedded in the desktop. It includes loopback endpoints and example model names. All services start disabled. **Load template** replaces the text in the editor and supports Undo. Save writes the per-user `settings.json` at the displayed path under `QStandardPaths::AppConfigLocation`. Restart to apply changes.

Set `enabled` to `true` in the desired sections under `agents.local.chat`, `speech.stt` and `speech.tts`. Change the endpoint, model and synthesis voice to match your provider. The parser skips disabled services and their credential lookups. An omitted service is inactive. A supplied chat or speech section without an `enabled` field is active.

- **Agent selection.** Omit `active_agent` to use the avatar or speech services alone. The desktop supports `backend: "builtin"`. It reads the active profile and preserves inactive profiles in the editor. Other hosts provide their own backends in code.
- **Chat.** Set `chat.images` to `true` to accept image attachments. The `stream` flag defaults to `true`. Optional `system_prompt` supplies initial instructions. Use the complete endpoint including the request path. Leave `credential_env` empty for services without authentication.
- **Provider options.** Add optional fields to `chat.extra_body`, for example `{"reasoning_effort": "low"}` if supported by your endpoint. These fields go directly into the request body. Leave it as `{}` for provider defaults. The client reserves `model`, `messages`, `stream`, `tools` and `api_key`.
- **Tools.** With chat enabled, setting `mcp.enabled` to `true` starts a listener on `127.0.0.1:8889` by default. Each entry in `mcp.servers` has a `command` and optional `args`, `env`, `enabled` and `exclude_tools`. Only configure trusted commands. Keep secrets out of arguments and settings.
- **Transcription.** Use `recording` for multipart WAV and JSON, `sse` for a streamed transcript of the same recording, or `realtime` with a WebSocket endpoint and Qt 5 WebSockets. Optional `language` specifies the language. Set `server_vad` to `true` only in live mode for automatic utterance boundaries.
- **Synthesis.** Choose `wav` for a WAV response, `stream_wav` for a service that sends WAV incrementally or `pcm` for raw 24 kHz mono signed 16-bit samples. The decoder accepts incremental bytes in both WAV modes. See [speech](speech.md#optional-capabilities).
- **Routing.** Omit either speech service to disable that direction. The built-in agent uses text and optional images. Hosts with native audio backends can exchange audio frames directly. Keep typed input available after voice failures.
- **Event logging.** Set `logging.event_level` to `off`, `error`, `warn`, `info` (desktop default) or `debug`. The desktop writes [interaction events](interaction.md#event-logging) to standard output. This setting applies only to session events.

## Load, edit and apply

```mermaid
flowchart TB
    User["User settings"] --> Parse["Read version and validate candidate"]
    Defaults["Defaults when settings.json is absent"] --> Parse
    Editor["Desktop editor"] --> Parse
    Parse -->|Invalid| Error["Report field path and retain last valid settings"]
    Parse -->|Explicit save| Save["Atomically replace user document"]
    Parse -->|Valid load| Values["Typed settings"]
    Save -->|Next startup| Parse
    Values --> Select["Resolve selected options and credentials"]
    Select --> Session["New session"]
```

1. Read only `settings.json`. If it is absent, start with services disabled. Reject malformed documents and unsupported schema versions without rewriting them. Keep any active session running and let the user correct the document in the editor.
2. Check selected references, required fields, URL schemes, positive timeouts, port ranges and mutually exclusive speech modes. Allow loopback HTTP for local services. Require explicit secure endpoints for remote traffic. Report the field path and reason without echoing secrets. Check live capabilities separately when connecting.
3. Have the editor use the same validation path as startup. Commit validated edits atomically with `QSaveFile`. Closing unchanged writes nothing. A failed save leaves the previous file and active settings intact.
4. Bind one immutable settings snapshot per session. Apply edits at the next application start. Changing an avatar or moving a window never reconnects a backend.

## Credentials and packaging

Each service can name an environment variable in `credential_env`. Resolve it when opening a session. If the variable is missing, report the affected service and leave it disabled. Keep resolved values out of files, logs and session snapshots.

Package the default settings from source. Builds and upgrades leave the per-user document untouched.

## Appearance

The desktop stores theme choices, imported themes and chat geometry in `appearance.ini` beside the user settings file. They apply independently of agent and speech settings. The initial theme is Dark. Open **Appearance** from the tray or the chat menu to switch themes, import JSON or export the current theme.

An exported file contains a `name` of up to 48 characters, `radius` from 0 to 24, `fontSize` from 12 to 22 and a `colors` object. Specify every color in `#RRGGBB` form. The color keys are `background`, `surface`, `text`, `secondaryText`, `accent`, `userBubble`, `assistantBubble`, `border` and `error`. Choose a distinct name when editing a built-in theme. Light and Dark are reserved. Importing an existing custom name updates that theme. A malformed file leaves the current theme in place.

## Delivery checks

- Start with no settings file and verify that the avatar and editor work without starting any service.
- Exercise text-only, speech-only, native audio and mixed sessions. Verify exactly one route per direction.
- Check invalid profile names, unsupported versions, missing credentials and failed writes. Save an edit during playback and verify that only the next session uses it.
- Verify that rebuilding preserves user edits and that packages contain only the default settings.
