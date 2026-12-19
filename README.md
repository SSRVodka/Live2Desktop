# Live2Desktop

<img src="figures/demo.png" alt="Live2Desktop">

[简体中文](README_zh_CN.md) | [Download a release](https://github.com/SSRVodka/Live2Desktop/releases)

Live2Desktop brings an animated Live2D character to your Windows or Linux desktop. We wanted a companion that could help with the work in front of you. The character works offline. Connect a local or hosted model to chat, then add voice services if you’d like to talk out loud.

- **Built-in tools** include conversation search, DeepSeek web search and page fetch. Screen capture and shell commands are optional. DeepSeek Search is built in by default. If you want to use it, please enter your DeepSeek API key in the settings.
- Besides the built-in tools, you can set up your own MCP Tools;
- **Skills** let you teach the agent how you like a task done. Install a skill or write your own in Markdown to translate with a preferred glossary, review a draft or turn notes into a checklist.

Live2Desktop runs on **`libagent`**, a native C++ library we built for multimodal agents. It brings text, images, voice and tools together in one conversation.

## First launch

The Linux environment needs to install GUI-related dependencies. X11 screenshots require ImageMagick. Wayland screenshots and global shortcuts need an available desktop portal and PipeWire:

```bash
# Debian/Ubuntu
sudo apt install libx11-6 libxcb1 libx11-xcb1 libxkbcommon0 libwayland-client0 libegl1 libgl1 pipewire pipewire-pulse xdg-desktop-portal xdg-desktop-portal-gtk

# ArchLinux
sudo pacman -S --needed libx11 libxcb libxkbcommon wayland mesa pipewire pipewire-pulse xdg-desktop-portal xdg-desktop-portal-gtk
```

The bundle includes Qt and the application libraries.

1. Extract the entire release package. Keep the folders together. Run `bin/Live2Desktop.exe` on Windows or `bin/Live2Desktop` on Linux.
2. Open the system tray menu. Choose **Switch** to pick a character or **Geometry Edit** to move and resize it. Press Enter to finish positioning.
3. Open **Service settings** to connect your services. The app creates a personal `settings.json` on first launch and shows its location above the editor. The default location is [here](#where-your-files-are-stored). Chat, microphone input and spoken replies are off by default.

## Configuration Example

For the configuration template, see `config/settings.json` in this repository.

Here is a more detailed configuration example, covering most services and built-in tools, for your reference:

<details>
<summary>JSON Configuration Example</summary>

```json
{
  "schema_version": 1,
  "agent": {
    "logging": {
      "event_level": "info"
    },
    "model": {
      "enabled": true,
      "endpoint": "https://api.deepseek.com/chat/completions",
      "model": "deepseek-flash",
      "api_key": "sk-xxxx",
      "api_key_env": "",
      "stream": true,
      "images": true,
      "extra_body": {
        "thinking": {"type": "enabled"},
	    "reasoning_effort": "low"
      },
      "timeout_ms": 30000
    },
    "prompt": {
      "files": [],
      "text": "You are a helpful assistant and today is {{current_date}}."
    },
    "context": {
      "max_tokens": 32768,
      "reserved_output_tokens": 4096,
      "compact": {
        "threshold": 0.8,
        "target": 0.4,
        "preserve_recent_turns": 4
      }
    },
    "skills": {
      "directories": [
        "skills"
      ]
    },
    "tools": {
      "history_search": {
        "enabled": true
      },
      "screenshot": {
        "enabled": true
      },
      "shell": {
        "enabled": true
      },
      "deepseek_search": {
        "enabled": true,
        "endpoint": "https://api.deepseek.com",
        "api_key": "sk-xxxx",
        "api_key_env": "",
        "count": 10,
        "timeout_ms": 30000
      }
    },
    "mcp": {
      "enabled": false,
      "servers": {},
      "pinned_tools": []
    },
    "physical": {
      "speech": {
        "enabled": true,
        "auto_speak": true,
        "tts": {
          "endpoint": "http://127.0.0.1:8880/v1/audio/speech",
          "model": "kokoro",
	      "voice": "af_jessica",
	      "mode": "stream_wav",
	      "timeout_ms": 30000
        }
      },
      "hearing": {
        "enabled": true,
        "stt": {
          "endpoint": "http://127.0.0.1:8080/v1/audio/transcriptions",
	      "model": "rapidspeech-asr",
	      "mode": "recording",
          "server_vad": false,
	      "timeout_ms": 30000
        }
      }
    }
  }
}
```

</details>

## Get your first reply

Choose a service that supports **OpenAI-compatible Chat Completions**. You’ll need its full request URL, model ID and any required API key.

In **Service settings**, find `model` inside `agent`. Set `enabled` to `true`, enter the full `endpoint` and put your provider’s model ID in the inner `model` field. This example shows **only the `agent.model` section**.

```json
{
    "enabled": true,
    "endpoint": "https://api.deepseek.com/chat/completions",
    "model": "deepseek-flash",
    "api_key": "",
    "api_key_env": "",
    "stream": true,
    "images": true,
    "extra_body": {
        "thinking": {"type": "enabled"},
        "reasoning_effort": "low"
    },
    "timeout_ms": 30000
}
```

Replace the sample address and model ID. Use `https://` for remote services or `wss://` for remote live transcription. Unencrypted connections work only on this computer.

For each service, fill in **one** credential field. Use `api_key_env` for the name of an environment variable available to the app, or `api_key` for the key itself. Direct keys are saved as plain text. Leave both empty if your service needs no key.

After changing service settings, click **Save**, choose **Exit** from the tray and relaunch. Open **Chat**, type a message and press Enter. Shift+Enter adds a new line.

## Add voice and images

Each feature is optional. You can use different providers for chat, transcription and speech. Enter each service’s credentials in its own section, then save and restart.

| To enable | What to change in **Service settings** | How to try it |
|---|---|---|
| Image input | Choose a model that accepts images and set `agent.model.images` to `true`. | Press Ctrl+O to attach a PNG or JPEG, then ask about it. |
| Microphone | Set `agent.physical.hearing.enabled` to `true`. Under `stt`, set `endpoint` (usually ending in `/v1/audio/transcriptions`) and `model`. Start with `mode` set to `recording`. | Allow microphone access. Click **Record**, speak, then click **Stop recording**. With chat enabled, the transcript is sent as your message. |
| Spoken replies | Set `agent.physical.speech.enabled` to `true`. Under `tts`, set `endpoint` (usually ending in `/v1/audio/speech`), `model` and `voice`. Start with `mode` set to `wav`. | Send `/say Hello` to test playback. Set `auto_speak` under `speech` to `false` for manual playback only. |

**Prefer to run speech locally?** You can host speech-to-text (STT) and text-to-speech (TTS) on your own computer with [RapidSpeech.cpp](https://github.com/RapidAI/RapidSpeech.cpp/blob/main/examples/server/README.md) or  [audio.cpp](https://github.com/0xShug0/audio.cpp) or [kokoro-tts](https://github.com/remsky/Kokoro-FastAPI) or others solutions. For a server listening on port 8080, use `http://127.0.0.1:8080/v1/audio/transcriptions` for `stt.endpoint` and `http://127.0.0.1:8080/v1/audio/speech` for `tts.endpoint`. Choose the models and voice you loaded on the server.

<details>
<summary>Streaming and voice options</summary>

- For live transcription, set `stt.mode` to `realtime` and use your provider’s WebSocket transcription endpoint. Enable `server_vad` only if that service can detect when you finish speaking. The `sse` mode streams transcription results after you finish recording.
- Set `tts.mode` to match your service’s response. Options are `wav`, `stream_wav` and `pcm` (24 kHz mono, signed 16-bit little-endian).
- With tools available, speech can wait for the final answer. For phrase-by-phrase speech, enable `stream` and `auto_speak`, disable `agent.tools.history_search.enabled` and leave other tools, skills and MCP off. Your saved conversations remain available.

</details>

## Add your own Live2D character

1. Exit Live2Desktop. In the extracted package, open `bin/Resources` on Windows or `share/Live2Desktop/Resources` on Linux.
2. Copy the entire exported model folder into `Resources`, keeping its textures, motions and other files together. The folder name must match the part before `.model3.json`, as in `Resources/Luna/Luna.model3.json`.
3. In `Resources/config.json`, append the folder name (for example, `"Luna"`) to the `model` array. Keep the existing entries. Save, relaunch and select **Switch → Luna** in the tray.

## Make it yours

- **Conversations** opens your saved chats. Press Ctrl+N for a new one. You can switch, rename or delete chats. An unnamed chat uses one extra model request for its title after the first reply. Only the selected chat speaks.
- **Keyboard shortcuts** in the tray lets you change the keys for new chats, images, recording and sending. The default recording shortcut is Ctrl+Shift+R. On Wayland, the desktop assigns the key. [Hyprland needs a binding](docs/dev/hyprland.md#global-recording-shortcut).
- **Appearance** in the tray or chat menu offers Dark and Light. To customize one, export it, change the name and colors in the JSON file, then import it.
- **Character instructions** go in `agent.prompt.text`. For longer instructions, list files in `agent.prompt.files`, such as `["prompts/character.md"]`. Paths are relative to the settings file.

<details>
<summary>Skills, tools and privacy</summary>

To install a skill, put its folder under `skills/` beside `settings.json`. For example, a skill named `translator` goes in `skills/translator/SKILL.md`. Restart and type `/translator` followed by your request.

Screen capture and shell commands are off by default. Enable their settings under `agent.tools`.
- **Web search** uses DeepSeek Search and Fetch. Enable `agent.tools.deepseek_search`, then set `api_key` or `api_key_env`.
- **MCP tools** can stay in every request through `agent.mcp.pinned_tools`.

- **Screenshots** require image input for the model to see them. On Wayland, select a monitor at startup. X11 requires ImageMagick’s `import`. Windows uses built-in capture.
- **Commands** use Bash on Linux and Windows PowerShell on Windows.

</details>

>  [!IMPORTANT]
>
> Currently, the CLI lacks a sandbox environment. When enabling the CLI, you must personally ensure the safety of model-driven CLI execution; this application is not liable for any damages resulting from the execution of malicious or erroneous commands by the large language model.

## If something goes wrong

- **Chat is offline.** Check `agent.model.enabled`, the full endpoint, the model ID and the key. If the provider rejects streaming, try `"stream": false`. If it rejects tools, turn off history search and other tools.
- **Settings are missing or broken.** **Load template** puts the full example in the editor. You can undo or cancel before saving. Back up personal settings before replacing them.

## Where your files are stored

| Files | Windows | Linux defaults |
|---|---|---|
| Settings, themes and shortcuts | `%APPDATA%\Live2Desktop` | `~/.config/Live2Desktop` |
| Conversations and attachments | `%LOCALAPPDATA%\Live2Desktop` | `~/.local/share/Live2Desktop` |

Linux uses `XDG_CONFIG_HOME` and `XDG_DATA_HOME` when set. Your chosen services receive the content they process, including chat messages, images or voice recordings. Remove API keys before sharing your settings.

[Apache 2.0 license](LICENSE.txt). Live2D retains copyright in its SDK.

[Technical documentation and build instructions](docs/dev/)
