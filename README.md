# Live2Desktop

<img src="logo.png" width="220" alt="Live2Desktop">

[简体中文](README_zh_CN.md)

Talk to a Live2D character by voice or text. Switch characters without losing your conversation.

[Build the desktop app today](#run-the-current-app). The standalone interaction library is in development.

## After the refactor

### Desktop app

In [`settings.json`](docs/dev/configuration.md#proposed-schema), set `active_agent` to the name of an agent profile. Open **Chat** from the tray. Add speech services only for voice features your agent lacks. With voice output and a drawing tool enabled, try asking "Explain a solar eclipse and draw it." The avatar can speak while the tool draws and the agent writes the next sentence.

### Interaction library

1. Link the C++17 library or use its C interface from another language. Your app can run without Qt or Live2D.
2. Open a session with the built-in agent or your own. Subscribe to events and send text, audio or images.
3. Display text and images as they arrive, play audio and cancel the turn when the user interrupts.

## Run the current app

Install Git, CMake 3.16+, a C++17 compiler and Qt 5.15 with Multimedia. Linux also needs X11 and OpenGL development files. On Windows, use MSVC and add `-DBUILD_SHARED_LIBS=OFF` to the configure command.

```sh
git clone --recurse-submodules https://github.com/SSRVodka/Live2Desktop.git
cd Live2Desktop
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
```

Open `build/bin` (`build/bin/Release` with Visual Studio). Edit `config/module_config.json` there before launching `Live2Desktop`.

1. Set `mcp.enable` to `false` for a first run without external tools.
2. For chat, set `llm.model` and `llm.base_url` to your model and server address, omitting `/v1/chat/completions`. To use `LLM_API_KEY` from the environment, remove `llm.api_key`.
3. Launch the app and open **Chat** from the tray. Use **Switch** to change characters and **Geometry Edit** to move or resize the avatar.

For voice input on Linux, run `./get_model.sh` from the repository root. Press `Ctrl+Shift+R` to record and again to send. For spoken replies, install FFmpeg and set `tts.server_url` to the full speech endpoint, then set `tts.model` and `tts.voice`. Restart the app after editing settings.

### Try the C++ core without Qt

Run the [session test](test/test_session.cpp) and audio test from the repository root.

```sh
cmake -S . -B build-core -DCORE_ONLY=ON
cmake --build build-core --config Release
cd build-core
ctest -C Release --output-on-failure
```

[Apache 2.0 license](LICENSE.txt). Live2D retains copyright in its SDK. The app uses [nlohmann/json](https://github.com/nlohmann/json), [cpp-httplib](https://github.com/yhirose/cpp-httplib), [ggml](https://github.com/ggml-org/ggml) and [cpp-mcp](https://github.com/hkr04/cpp-mcp).

[Technical documentation](docs/dev/architecture.md)
