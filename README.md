# Live2Desktop

<img src="logo.png" width="220" alt="Live2Desktop">

[简体中文](README_zh_CN.md)

Talk to a Live2D desktop character by text or voice. Switch characters while a conversation is in progress, or use libagent in your own app.

## Run the desktop app

Install Git, CMake 3.16+, a C++17 compiler, SQLite 3, libcurl and libyaml development files, and Qt 5.15 with Multimedia. Add Qt 5 WebSockets for live transcription. Linux needs Qt 5 D-Bus, X11 and OpenGL development files. On Windows, use MSVC and add `-DBUILD_SHARED_LIBS=OFF` to the configure command.

```sh
git clone --recurse-submodules https://github.com/SSRVodka/Live2Desktop.git
cd Live2Desktop
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
```

1. Launch `Live2Desktop` in `build/bin` (`build/bin/Release` with Visual Studio). The avatar works offline. Use the tray menu to **Switch** characters or choose **Geometry Edit** to move and resize the window. For long lists, open **Switch → All characters…** to scroll through the full catalog.
2. Open **Service settings**. Set `enabled` to `true` under `agent.model`, `agent.physical.hearing` (microphone) or `agent.physical.speech` (voice). Replace the sample endpoints, model names and voice with yours. For authentication, set `api_key_env` to an environment variable name or enter `api_key` directly in your personal settings. Direct keys are saved as plain text. Save and restart.
3. Open **Chat**. Type a message or click **Record** and then **Stop**. With image input enabled, press `Ctrl+O` to attach a picture. Use `/say Hello` to try voice output or `/clear` to clear the conversation.

Open **Conversations** at the top left of Chat to switch, rename or delete chats. Press `Ctrl+N` to start a new one. After the first reply, Live2Desktop makes one extra request to your model for a title unless you have already named the chat. Replies continue in the background. Only the selected chat speaks.

Use **Load template** for a full example. **Service settings** shows your [personal settings path](docs/dev/configuration.md#per-user-storage). Set `agent.logging.event_level` to `debug` to trace streaming events in the console.

[Shell and screenshot tools](docs/dev/configuration.md#skills-and-tools) are off by default. Once enabled and available, the model can call them directly. Commands use Bash on Linux and Windows PowerShell on Windows. On Wayland, install GIO, PipeWire and libpng development files before building. When screenshots are enabled, choose a monitor once at startup. X11 uses ImageMagick’s `import`. Windows uses built-in capture.

Open **Keyboard shortcuts** in the tray to change the keys for new chats, images and recording, or switch from Enter to Ctrl+Enter to send. Shift+Enter adds a line. With hearing enabled, the default recording shortcut is Ctrl+Shift+R. On Wayland, your desktop assigns the final shortcut through the portal. [Set up the Hyprland binding](docs/dev/hyprland.md#global-recording-shortcut).

Open **Chat options → Appearance** to switch between Dark and Light. To create a custom theme, export one, change its name and colors in the JSON file, then import it. [Theme fields](docs/dev/configuration.md#appearance)

## Embed libagent

Build the C++17 library without Qt or Live2D. Set `BUILD_SHARED_LIBS=OFF` for a static library. Add `-DAGENT_HEADLESS=ON` to omit screen capture and its dependencies.

```sh
cmake -S libraries/agent -B build-lib -DBUILD_SHARED_LIBS=ON
cmake --build build-lib --config Release
cd build-lib
ctest -C Release --output-on-failure
```

Open an agent with `agent::Agent::open("agent.json")`, call `openSession("main")` and use `submit()` to start a turn. Call `poll()` from your event loop. See how to submit a turn and receive text, images and audio through session callbacks in the [C++ example](libraries/agent/test/runtime.cpp) or [C example](libraries/agent/test/consumer.c).

[Apache 2.0 license](LICENSE.txt). Live2D retains copyright in its SDK. The app also uses [stb](https://github.com/nothings/stb), [nlohmann/json](https://github.com/nlohmann/json) and [mcp.cpp](https://github.com/SSRVodka/mcp.cpp).

[Technical documentation](docs/dev/architecture.md) | [libagent API](docs/dev/libagent.md#public-api-and-hooks)
