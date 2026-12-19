# Live2Desktop

<img src="figures/demo.png" alt="Live2Desktop">

[English](README.md) | [下载发行版](https://github.com/SSRVodka/Live2Desktop/releases)

Live2Desktop 让 Live2D 角色住在你的 Windows 或 Linux 桌面上。我们希望它既能陪你聊天，也能帮你处理手头的工作。角色可以离线运行。接入本地或云端模型后就能开始聊天，再接入语音服务就可以直接开口交谈。

- **内置工具**可以帮你从当前对话中找回之前做过的决定。你还可以启用截图工具，让角色帮你看懂屏幕上的报错，或启用命令行工具，查询某个程序的安装版本。截图和命令行工具默认关闭。默认内置了 DeepSeek Search，如需使用请在设置中填写 DeepSeek API key；
- 除了内置工具，你可以配置自己的 MCP Tools；
- **技能（Skills）**让角色按你习惯的方式完成任务。你可以安装现有技能，也可以用 Markdown 编写自己的技能，让角色按照指定的术语表翻译、审阅文稿，或把笔记整理成待办清单。

Live2Desktop 的核心是 **`libagent`**。这是我们为多模态智能体开发的原生 C++ 库，让文字、图片、语音和工具调用可以在同一段对话中配合使用。

## 首次启动


Linux 环境需要安装图形界面相关依赖。X11 截图需要 ImageMagick。Wayland 截图和全局快捷键需要可用的桌面门户与 PipeWire：

```bash
# Debian/Ubuntu
sudo apt install libx11-6 libxcb1 libx11-xcb1 libxkbcommon0 libwayland-client0 libegl1 libgl1 pipewire pipewire-pulse xdg-desktop-portal xdg-desktop-portal-gtk

# ArchLinux
sudo pacman -S --needed libx11 libxcb libxkbcommon wayland mesa pipewire pipewire-pulse xdg-desktop-portal xdg-desktop-portal-gtk
```

发行包已经包含 Qt 和应用程序库。

1. 完整解压发行包并保留目录结构。Windows 运行 `bin/Live2Desktop.exe`，Linux 运行 `bin/Live2Desktop`。
2. 打开系统托盘菜单。选择 **Switch** 切换角色，或选择 **Geometry Edit** 移动角色、调整窗口大小。调整好后按 Enter。
3. 打开 **Service settings**。首次启动时，应用会生成个人配置文件 `settings.json`，默认存放位置参见 [下文](#%E6%96%87%E4%BB%B6%E4%BF%9D%E5%AD%98%E4%BD%8D%E7%BD%AE)，编辑器上方会显示文件路径。聊天、语音输入和朗读工具默认关闭。


## 配置示例

配置模板参见本仓库下的 `config/settings.json`。

下面是一个比较详细的配置示例，包含了大多数服务和内置工具，可供参考：

<details>
<summary>示例 JSON 配置</summary>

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

## 开始聊天

准备一个兼容 **OpenAI Chat Completions** 接口的服务，可以使用云端服务，也可以在本机运行。发行包提供桌面角色，聊天模型由你选择的服务提供。

在 **Service settings** 中找到 `agent` 下的 `model`，将 `enabled` 改为 `true`。在 `endpoint` 中填写完整的请求地址，在内层的 `model` 中填写服务商提供的模型 ID。以下示例**仅展示 `agent.model` 这一段**。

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

远程服务请使用 `https://`，远程实时转写请使用 `wss://`。只有连接本机服务时才能使用 `http://` 或 `ws://`。

每项服务的密钥字段**二选一**。可以在 `api_key_env` 中填写应用能够读取的环境变量名，也可以在 `api_key` 中直接填写密钥。直接填写的密钥会以明文保存。服务无需密钥时，两项都留空。

修改服务设置后，点击 **Save**，在托盘菜单选择 **Exit**，再重新启动应用。打开 **Chat**，输入消息后按 Enter 发送，按 Shift+Enter 换行。

## 启用图片和语音

以下功能均可按需开启。聊天、语音转写和语音合成可以使用不同的服务。请在各项服务的配置中分别填写所需的密钥，保存后重启应用。

| 功能 | 在 **Service settings** 中修改 | 如何试用 |
|---|---|---|
| 图片输入 | 选择支持图片的模型，将 `agent.model.images` 设为 `true`。 | 按 Ctrl+O 添加 PNG 或 JPEG 图片，然后提问。 |
| 语音输入 | 将 `agent.physical.hearing.enabled` 设为 `true`。在 `stt` 下填写 `endpoint`（通常以 `/v1/audio/transcriptions` 结尾）和 `model`。初次使用建议将 `mode` 设为 `recording`。 | 允许应用访问麦克风。点击 **Record** 开始说话，再点击 **Stop recording**。如果已启用聊天，转写结果会自动发送。 |
| 语音朗读 | 将 `agent.physical.speech.enabled` 设为 `true`。在 `tts` 下填写 `endpoint`（通常以 `/v1/audio/speech` 结尾）、`model` 和音色 `voice`。初次使用建议将 `mode` 设为 `wav`。 | 发送 `/say 你好` 试听。只想手动朗读时，将 `speech` 下的 `auto_speak` 设为 `false`。 |

**想在本机处理语音？** 你可以自行部署 [RapidSpeech.cpp](https://github.com/RapidAI/RapidSpeech.cpp/blob/main/examples/server/README.md) 或者 [audio.cpp](https://github.com/0xShug0/audio.cpp) 或者 [kokoro-tts](https://github.com/remsky/Kokoro-FastAPI) 或者其他类似解决方案，在本机运行语音转写（STT）和语音合成（TTS）服务。如果服务监听 8080 端口，将 `stt.endpoint` 设为 `http://127.0.0.1:8080/v1/audio/transcriptions`，将 `tts.endpoint` 设为 `http://127.0.0.1:8080/v1/audio/speech`。模型和音色请按服务端的实际配置填写。

<details>
<summary>流式输出与语音选项</summary>

- 要边说边转写，将 `stt.mode` 设为 `realtime`，填写服务商提供的 WebSocket 转写地址。仅在服务支持自动判断说话结束时启用 `server_vad`。`sse` 模式会在录音结束后逐段返回转写结果。
- 按服务返回的音频格式选择 `tts.mode`，可选 `wav`、`stream_wav` 或 `pcm`（24 kHz、单声道、有符号 16 位小端）。
- 有可用工具时，角色可能会等到最终回复确定后才开始朗读。如果希望边生成边朗读，请启用 `stream` 和 `auto_speak`，将 `agent.tools.history_search.enabled` 设为 `false`，并保持其他工具、技能和 MCP 关闭。已保存的对话仍可查看。

</details>

## 添加自己的 Live2D 角色

1. 退出 Live2Desktop，打开解压目录中的 `bin/Resources`（Windows）或 `share/Live2Desktop/Resources`（Linux）。
2. 将导出的模型文件夹完整复制到 `Resources` 中，保留贴图、动作等文件及其目录结构。文件夹名称要与 `.model3.json` 前的文件名一致，例如 `Resources/Luna/Luna.model3.json`。
3. 打开 `Resources/config.json`，在 `model` 数组末尾追加文件夹名称（例如 `"Luna"`），保留原有条目。保存后重新启动应用，在托盘菜单中选择 **Switch → Luna**。

## 个性化设置

- **管理对话**。在聊天窗口左上角点击 **Conversations**，可以切换、重命名或删除对话。按 Ctrl+N 新建对话。首次回复后，应用会为尚未命名的对话额外请求一次模型来生成标题。只有当前选中的对话会朗读。
- **键盘快捷键**。在托盘菜单的 **Keyboard shortcuts** 中修改新建对话、添加图片、录音和发送消息的快捷键。默认录音快捷键为 Ctrl+Shift+R。Wayland 下的实际按键由桌面环境分配。[Hyprland 需要单独绑定](docs/dev/hyprland.md#global-recording-shortcut)。
- **外观**。在托盘或聊天菜单的 **Appearance** 中选择深色或浅色主题。要自定义主题，可先导出当前主题，修改 JSON 文件中的名称和颜色，再导入。
- **角色设定**。在 `agent.prompt.text` 中填写角色的说话风格和行为偏好。较长的设定可以写在文件中，再将 `agent.prompt.files` 设为 `["prompts/character.md"]`。路径相对于配置文件所在的目录。

<details>
<summary>技能、工具与隐私</summary>

将技能文件夹放进 `settings.json` 同目录下的 `skills/` 中。例如，名为 `translator` 的技能应放在 `skills/translator/SKILL.md`。重启后，输入 `/translator` 并在后面写下你的请求。

截图和命令行工具默认关闭。只有在信任模型和服务商的情况下，才建议开启 `agent.tools.screenshot.enabled` 或 `agent.tools.shell.enabled`。模型可以直接调用这些工具。截图可能包含隐私信息，命令会以你的账户权限执行。

- **截图**需要启用图片输入，模型才能看到画面。Wayland 下请在启动时选择显示器。X11 需要 ImageMagick 的 `import`，Windows 使用系统自带的截图功能。
- **命令行**在 Linux 下使用 Bash，在 Windows 下使用 Windows PowerShell。

</details>

> [!IMPORTANT]
>
> 目前 CLI 没有沙箱环境。你在启用 CLI 时需要自行确保模型调用 CLI 的安全性，本应用不对大模型执行恶意或错误指令造成的损失负责。

## 常见问题

- **无法聊天**。检查 `agent.model.enabled`、完整请求地址、模型 ID 和密钥。若服务不支持流式输出，可尝试 `"stream": false`。若服务不支持工具调用，请关闭历史检索和其他工具。
- **配置缺失或有误**。点击 **Load template** 可在编辑器中载入完整示例。保存前可以撤销或取消，覆盖原配置前建议先备份。

## 文件保存位置

| 文件 | Windows | Linux 默认目录 |
|---|---|---|
| 配置、主题和快捷键 | `%APPDATA%\Live2Desktop` | `~/.config/Live2Desktop` |
| 聊天记录和附件 | `%LOCALAPPDATA%\Live2Desktop` | `~/.local/share/Live2Desktop` |

Linux 下如果设置了 `XDG_CONFIG_HOME` 和 `XDG_DATA_HOME`，应用会使用对应目录。你选择的服务会收到需要处理的内容，包括聊天消息、图片或录音。分享配置前请移除密钥。


项目采用 [Apache 2.0 许可证](LICENSE.txt)。Live2D SDK 的版权归 Live2D 所有。

[技术文档与构建指南（英文）](docs/dev/)
