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
| `model.endpoint`, `model.name` | Complete request URL including the path, and the service's model identifier |
| `model.stream`, `model.images` | Request streaming output and allow supported image inputs independently |
| `model.extra_body` | Additional provider parameters such as `{"reasoning_effort": "low"}` where supported. The provider merges these fields into the request, reserving `model`, `messages`, `stream`, `tools` and `api_key`. |
| `prompt.files`, `prompt.text` | Read the files in order and append inline instructions. |
| `context.max_tokens`, `context.reserved_output_tokens` | Total model budget and the portion reserved for a response |
| `context.compact` | Set `threshold` and `target` as fractions of the remaining input budget. Keep `preserve_recent_turns` complete turns where space permits. |
| `history.enabled` | Persist original messages, media references and checkpoints. Keep model context separate from display history. |
| `logging.event_level` | Filter [diagnostic events](interaction.md#event-logging) with `off`, `error`, `warn`, `info` or `debug`. |

Reserve less than the total token budget and require a positive compaction target below the threshold. For example, a 32,768-token model budget with 4,096 reserved leaves 28,672 input tokens. With a threshold of 0.8 and a target of 0.4, compaction starts around 22,938 input tokens and aims for roughly 11,469.

### Skills and tools

- `skills.directories` lists roots containing skill directories. Read the metadata in each `SKILL.md` at discovery. Load instructions and referenced resources during [skill activation](libagent.md#skill-lifecycle).
- `tools.history_search.enabled` controls retrieval of original records in the current conversation. History retrieval is the only built-in tool enabled by default.
- `tools.screenshot.enabled` and `tools.shell.enabled` require both explicit opt-in and an available platform implementation. Commands run with the host account’s privileges. A skill cannot override these choices.
- `mcp.enabled` enables the configured MCP clients. Each entry in `mcp.servers` specifies a trusted `command` and optional `args`, `env`, `enabled` and `exclude_tools`. Apply exclusions before discovery and invocation.

| Platform | Command interpreter | Screen capture |
|---|---|---|
| Linux on Wayland | `/bin/bash` | `tools.screenshot.wayland` defaults to `"portal"`. Select a monitor at startup through the ScreenCast portal. |
| Linux on X11 | `/bin/bash` | ImageMagick’s `/usr/bin/import` captures the root window of the local display. |
| Windows | Windows PowerShell (`powershell.exe`) | GDI and GDI+ capture the virtual desktop in an interactive session. |

Wayland takes precedence when both display variables are set. The default backend needs a working ScreenCast portal, PipeWire and a [portal-enabled build](architecture.md#standalone-build). The picker opens once when Live2Desktop starts with screenshots enabled. The rest of the app can start while you decide. Cancelling or revoking access leaves the tool unavailable until the next launch.

On Hyprland and other compositors supporting direct screencopy, set `tools.screenshot.wayland` to `"grim"` to use `/usr/bin/grim` for full desktop capture without the portal picker. This requires an explicit configuration choice. Portal failures never trigger direct capture.

A headless build excludes screenshots even when settings request them. Missing displays, helpers and interpreters disable the affected tool independently. Unavailable tools are omitted from [discovery](libagent.md#tool-registry). Enable image input for a vision model to receive captured pixels.

### Speech and listening

The two directions are independent. Each service supplies its own `endpoint`, `model`, optional `credential_env` and timeout.

| Field | Behavior |
|---|---|
| `physical.speech.enabled` | Allow manual playback and enable the speech service. |
| `physical.speech.auto_speak` | When speech is enabled, speak committed answer text automatically. Set to `false` for manual speech only. |
| `physical.speech.tts` | Set `voice` and choose `wav`, `stream_wav` or `pcm` according to the service response. |
| `physical.hearing.enabled` | Allow the record button, hotkey or host command to start listening. |
| `physical.hearing.stt` | Choose `recording`, `sse` or `realtime`. Set an optional `language`. Use `server_vad` only for live capture. |

See [speech routing](speech.md) for user-triggered recording, native audio, device ownership and interruption.

## Load, edit and apply

1. Start with an editable offline template when settings are absent. Resolve the inline object or file before validating agent options. Opening the editor starts no service, listener or process.
2. Validate using the same path at startup and on save. Report the document and field path on error. Preserve the last valid file and active session.
3. Use the complete service URL and positive timeouts. Allow local loopback HTTP for development. Use protected transport for remote endpoints and a WebSocket endpoint for live transcription.
4. Resolve only enabled services' credentials. Each `credential_env` names an environment variable. Leave it empty for an unauthenticated local service. The desktop disables a route with a missing credential. Standalone `Agent::open` reports a configuration error. Keep resolved secrets out of configuration, snapshots and logs.
5. Save changes atomically in the document being edited. Keep an external file reference intact. Use one settings snapshot per running session. Apply saved service changes on restart.

## Current desktop build

Open **Service settings** in the tray. The editor displays the per-user path under `QStandardPaths::AppConfigLocation`. **Load template** inserts the [shipped settings](../../config/settings.json) into the editor and supports Undo. Save and restart to apply changes.

Under `agent`, enable `model`, `physical.hearing` or `physical.speech`. Enter the corresponding service endpoints, model names and voice. Use `model.extra_body` for provider parameters, `prompt.files` and `prompt.text` for system instructions, and `logging.event_level` for diagnostics. The desktop keeps history under `QStandardPaths::AppDataLocation`. Use `/compact` to update the checkpoint or `/clear` to erase this conversation.

## Appearance

The desktop stores theme choices, imported themes and chat geometry in `appearance.ini` beside the user settings file. They apply independently of agent and speech settings. The initial theme is Dark. Open **Appearance** from the tray or the chat menu to switch themes, import JSON or export the current theme.

An exported file contains a `name` of up to 48 characters, `radius` from 0 to 24, `fontSize` from 12 to 22 and a `colors` object. Specify every color in `#RRGGBB` form. The color keys are `background`, `surface`, `text`, `secondaryText`, `accent`, `userBubble`, `assistantBubble`, `border` and `error`. Choose a distinct name when editing a built-in theme. Light and Dark are reserved. Importing an existing custom name updates that theme. A malformed file leaves the current theme in place.
