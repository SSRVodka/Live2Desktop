# Agent and desktop configuration

The [agent configuration](libagent.md#configuration) fits in one JSON document. Embed it in `settings.json` or reference a separate file. See [desktop setup](#current-desktop-build).

## Ownership

| Owner | Settings and data |
|---|---|
| Live2Desktop | Agent document or path, application data location, device selection, character, [window placement](hyprland.md) and [appearance](#appearance) |
| libagent | Model, prompt files, context budget, history, skills, tools, MCP, speech, listening and event verbosity |
| Host integration | Resolve credential references, provide device adapters and select the event log destination |
| History repository | Conversations, attachment files, call records and context checkpoints under the chosen data directory |

## Settings schema

An inline document suits a single installation. For a reusable configuration, set the desktop's `agent` field to a relative path.

```json
{
  "agent": "agents/assistant/agent.json"
}
```

The referenced file holds the [agent object itself](libagent.md#example-agentjson). A standalone application can open that same file directly. Resolve its path from the directory containing `settings.json`. Resolve prompt and skill paths from the directory containing the agent object. For example, `prompts/system.md` in the referenced file resolves to `agents/assistant/prompts/system.md` relative to the desktop settings directory.

### Model and memory

| Field in the agent document | Meaning |
|---|---|
| `model.enabled` | Enable generation. Manual speech and transcription can operate independently. |
| `model.endpoint`, `model.model` | Complete request URL including the path, and the service's model identifier |
| `model.stream`, `model.images` | Request streaming output and allow supported image inputs independently |
| `model.extra_body` | Additional provider parameters such as `{"reasoning_effort": "low"}` where supported. The provider merges these fields into the request, reserving `model`, `messages`, `stream`, `tools`, `api_key` and `api_key_env`. |
| `prompt.files`, `prompt.text` | Read the files in order and append inline instructions. |
| `context.max_tokens`, `context.reserved_output_tokens` | Total model budget and the portion reserved for a response |
| `context.compact` | Set `threshold` and `target` as fractions of the remaining input budget. Keep `preserve_recent_turns` complete turns where space permits. |
| `logging.event_level` | Filter [diagnostic events](interaction.md#event-logging) with `off`, `error`, `warn`, `info` or `debug`. |

Reserve less than the total token budget and require a positive compaction target below the threshold. For example, a 32,768-token model budget with 4,096 reserved leaves 28,672 input tokens. With a threshold of 0.8 and a target of 0.4, compaction starts around 22,938 input tokens and aims for roughly 11,469.

### Skills and tools

- `skills.directories` lists roots containing skill directories. Read the metadata in each `SKILL.md` at discovery. Load instructions and referenced resources during [skill activation](libagent.md#skill-lifecycle).
- `tools.history_search.enabled` controls retrieval of original records in the current conversation. Disabling retrieval leaves stored history and compaction intact.
- `tools.screenshot.enabled` and `tools.shell.enabled` require both explicit opt-in and an available platform implementation. Commands run with the host account’s privileges. A skill cannot override these choices.
- `mcp.enabled` enables the configured MCP clients. Each entry in `mcp.servers` specifies a trusted `command` and optional `args`, `env`, `enabled` and `exclude_tools`. Apply exclusions before discovery and invocation.

| Platform | Command interpreter | Screen capture |
|---|---|---|
| Linux on Wayland | `/bin/bash` | Select a monitor once at startup through the ScreenCast portal. |
| Linux on X11 | `/bin/bash` | ImageMagick’s `/usr/bin/import` captures the root window of the local display. |
| Windows | Windows PowerShell (`powershell.exe`) | GDI and GDI+ capture the virtual desktop in an interactive session. |

Wayland takes precedence when both display variables are set. Wayland capture requires the ScreenCast portal, PipeWire and a [portal-enabled build](architecture.md#standalone-build). The picker opens once when Live2Desktop starts with screenshots enabled. The rest of the app can start while you decide. Cancelling or revoking access leaves the tool unavailable until the next launch.

A headless build excludes screenshots even when settings request them. Missing displays, helpers and interpreters disable the affected tool independently. Every request advertises enabled, available built-ins with their full schemas. [Tool discovery](libagent.md#tool-registry) covers host and MCP tools. Enable image input for a vision model to receive captured pixels.

### Speech and listening

The two directions are independent. Each service supplies its own `endpoint`, `model`, credentials and timeout.

| Field | Behavior |
|---|---|
| `physical.speech.enabled` | Allow manual playback and enable the speech service. |
| `physical.speech.auto_speak` | When speech is enabled, speak committed answer text automatically. Set to `false` for manual speech only. |
| `physical.speech.tts` | Set `voice` and choose `wav`, `stream_wav` or `pcm` according to the service response. |
| `physical.hearing.enabled` | Allow the record button, hotkey or host command to start listening. |
| `physical.hearing.stt` | Choose `recording`, `sse` or `realtime`. Set an optional `language`. Use `server_vad` only for live capture. |

See [speech routing](speech.md) for user-triggered recording, native audio, device ownership and interruption.

## Service credentials

Chat (`model`), transcription (`physical.hearing.stt`) and synthesis (`physical.speech.tts`) use the same fields. Set `api_key_env` to an environment variable name or set `api_key` to the key itself. Leave both empty for an unauthenticated service. Supplying both values is an error.

Direct keys are stored in plain text. Use the personal file shown in **Service settings**. Keep the tracked template free of secrets because it is embedded in the application. The client sends credentials in the authorization header.

## Load, edit and apply

1. Start with an editable offline template when settings are absent. Resolve the inline object or file before validating agent options. Opening the editor starts no service, listener or process.
2. Validate using the same path at startup and on save. Report the document and field path on error. Preserve the last valid file and active session.
3. Use the complete service URL and positive timeouts. Allow local loopback HTTP for development. Use protected transport for remote endpoints and a WebSocket endpoint for live transcription.
4. Resolve environment variables only for enabled services. If a named variable is missing, the desktop disables that service and standalone `Agent::open` reports a configuration error. Keep resolved secrets out of snapshots and logs.
5. Save changes atomically in the document being edited. Keep an external file reference intact. Use one settings snapshot per running session. Apply saved service changes on restart.

## Current desktop build

Open **Service settings** in the tray. The editor displays the personal settings path. At startup, the desktop creates a missing `settings.json` from the [embedded template](../../config/settings.json). Existing files are left untouched. **Load template** restores the example in the editor and supports Undo. Save and restart to apply changes.

Under `agent`, enable `model`, `physical.hearing` or `physical.speech`. Enter the corresponding service endpoints, model names and voice. Use `model.extra_body` for provider parameters, `prompt.files` and `prompt.text` for system instructions, and `logging.event_level` for diagnostics. Use `/compact` to update the checkpoint or `/clear` to erase this conversation.

## Per-user storage

Each directory below contains a `Live2Desktop` subdirectory. The desktop follows the [XDG base directory specification](https://specifications.freedesktop.org/basedir/latest/) on Linux and uses [Windows known folders](https://learn.microsoft.com/en-us/windows/win32/shell/knownfolderid) through Qt. Empty or relative XDG values use the defaults.

| Contents | Linux base and default | Windows base |
|---|---|---|
| `settings.json`, `appearance.ini`, `shortcuts.ini` | `$XDG_CONFIG_HOME` or `~/.config` | `%APPDATA%` |
| `state.ini` | `$XDG_STATE_HOME` or `~/.local/state` | `%LOCALAPPDATA%` |
| `history.db`, `attachments/`, `models/` | `$XDG_DATA_HOME` or `~/.local/share` | `%LOCALAPPDATA%` |
| `app.lock` while running | `$XDG_RUNTIME_DIR` or Qt's private runtime directory, with the state directory as a fallback | `%LOCALAPPDATA%` |

The tray's **Keyboard shortcuts** editor saves personal bindings in `shortcuts.ini` and applies them immediately. Clear an optional shortcut to disable it. Global recording requires hearing. Windows and X11 register the selected key directly. On Wayland, Live2Desktop suggests that key to the [GlobalShortcuts portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.GlobalShortcuts.html). The desktop controls the final binding. [Hyprland needs a compositor binding](hyprland.md#global-recording-shortcut). Chat and its Record button remain available if the portal declines the request.

The desktop records the last character, selected conversation ID, chat and avatar geometry, and [Hyprland monitor and placement](hyprland.md) in `state.ini`. When the saved character is missing from the installed catalog, the first entry is selected.

The installation can be read-only. Both the editor and renderer prefer `models/<name>.model3.json` in the data directory when present. The first edit creates this override. Assets referenced by the file still resolve from the installed model directory. Remove the override with the app closed to restore the bundled metadata. Standalone libagent uses the data directory chosen by its host.

### Changing installations

Existing files stay in place. On Windows, close the app before copying existing `settings.json` and `appearance.ini` from the local folder to the roaming folder. Keep any relative agent files with them. To retain existing conversations, copy `history.db` and `attachments/` together from the roaming folder to the local folder. Back up any destination files first. Previously saved desktop messages appear in the Default conversation. On both platforms, select the character and position the windows once to save new restart state.

## Appearance

The desktop stores theme choices and imported themes in `appearance.ini` beside the user settings file. They apply independently of agent and speech settings. The initial theme is Dark. Open **Appearance** from the tray or the chat menu to switch themes, import JSON or export the current theme.

An exported file contains a `name` of up to 48 characters, `radius` from 0 to 24, `fontSize` from 12 to 22 and a `colors` object. Specify every color in `#RRGGBB` form. The color keys are `background`, `surface`, `text`, `secondaryText`, `accent`, `userBubble`, `assistantBubble`, `border` and `error`. Choose a distinct name when editing a built-in theme. Light and Dark are reserved. Importing an existing custom name updates that theme. A malformed file leaves the current theme in place.
