# Agent and desktop configuration

The [Stage 10 proposal](libagent.md#configuration) uses one agent document. The desktop can embed it in `settings.json` or reference a separate file. To configure the application built from this checkout, use the [current desktop instructions](#current-desktop-build).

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
- `tools.screenshot.enabled` and `tools.shell.enabled` require both explicit opt-in and an available platform implementation. A skill cannot override these choices.
- `mcp.enabled` enables the configured MCP clients. Each entry in `mcp.servers` specifies a trusted `command` and optional `args`, `env`, `enabled` and `exclude_tools`. Apply exclusions before discovery and invocation.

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
4. Resolve only enabled services' credentials. Each `credential_env` names an environment variable. Leave it empty for an unauthenticated local service. A missing credential disables the affected route and leaves other routes available. Keep resolved secrets out of configuration, snapshots and logs.
5. Save changes atomically in the document being edited. Keep an external file reference intact. Use one settings snapshot per running session. Apply saved service changes on restart.

## Current desktop build

Open **Service settings** in the tray. The editor displays the per-user path under `QStandardPaths::AppConfigLocation`. **Load template** inserts the [shipped settings](../../config/settings.json) into the editor and supports Undo. Save and restart to apply changes.

In this build, enable the sections you need under `agents.local.chat`, `speech.stt` and `speech.tts`. Enter each endpoint, model and voice as appropriate. Use `chat.extra_body` for provider parameters. Configure the system prompt in `chat.system_prompt` and event verbosity in `logging.event_level`. Keep the structure of the shipped template when editing this build.

## Appearance

The desktop stores theme choices, imported themes and chat geometry in `appearance.ini` beside the user settings file. They apply independently of agent and speech settings. The initial theme is Dark. Open **Appearance** from the tray or the chat menu to switch themes, import JSON or export the current theme.

An exported file contains a `name` of up to 48 characters, `radius` from 0 to 24, `fontSize` from 12 to 22 and a `colors` object. Specify every color in `#RRGGBB` form. The color keys are `background`, `surface`, `text`, `secondaryText`, `accent`, `userBubble`, `assistantBubble`, `border` and `error`. Choose a distinct name when editing a built-in theme. Light and Dark are reserved. Importing an existing custom name updates that theme. A malformed file leaves the current theme in place.
