# Live2Desktop

<img src="logo.png" width="220" alt="Live2Desktop">

[English](README.md)

通过文字或语音与 Live2D 桌面角色交流。对话过程中可以随时切换角色，也可以在自己的应用中单独使用 libagent。

## 运行桌面应用

安装 Git、CMake 3.16 或更高版本、C++17 编译器、SQLite 3、libcurl、libyaml 开发文件和带 Multimedia 模块的 Qt 5.15。实时语音转写还需要 Qt 5 WebSockets。Linux 需要 Qt 5 D-Bus、X11 和 OpenGL 开发文件。Windows 请使用 MSVC，并在 CMake 配置命令中添加 `-DBUILD_SHARED_LIBS=OFF`。

```sh
git clone --recurse-submodules https://github.com/SSRVodka/Live2Desktop.git
cd Live2Desktop
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
```

1. 在 `build/bin` 中启动 `Live2Desktop`。使用 Visual Studio 时，程序位于 `build/bin/Release`。桌面角色可以离线运行。在托盘菜单选择 **Switch** 切换角色，或选择 **Geometry Edit** 调整窗口大小和位置。角色较多时，可通过 **Switch → All characters…** 滚动浏览完整列表。
2. 打开 **Service settings**，将所需服务的 `enabled` 设为 `true`。可分别启用 `agent.model`（聊天）、`agent.physical.hearing`（语音转写）和 `agent.physical.speech`（语音合成）。按需修改服务地址、模型名称和音色。需要密钥时，在 `api_key_env` 中填写环境变量名，或在个人设置的 `api_key` 中直接填写密钥。直接填写的密钥将以明文保存。保存并重启。
3. 打开 **Chat**，输入消息，或点击 **Record** 录音，再点击 **Stop** 发送。启用图片输入后，按 `Ctrl+O` 添加图片。输入 `/say 你好` 试听语音，输入 `/clear` 清空对话。

点击聊天窗口左上角的 **Conversations** 切换、重命名或删除对话。按 `Ctrl+N` 新建对话。收到首次回复后，若尚未手动命名，Live2Desktop 会额外请求一次模型来生成标题。切换后，后台对话会继续生成回复，只有当前对话会朗读。

点击 **Load template** 加载完整示例。可在 **Service settings** 中查看[个人配置文件路径](docs/dev/configuration.md#per-user-storage)。将 `agent.logging.event_level` 设为 `debug`，可在控制台查看流式事件。

[命令行和截图工具](docs/dev/configuration.md#skills-and-tools)默认关闭。启用后，模型可直接调用当前可用的工具。Linux 使用 Bash，Windows 使用 Windows PowerShell。在 Wayland 下使用截图功能，请在编译前安装 GIO、PipeWire 和 libpng 的开发文件。启用截图后，每次启动时选择一次显示器即可。X11 截图需要 ImageMagick 的 `import`。Windows 使用系统自带的截图接口。

在托盘菜单的 **Keyboard shortcuts** 中，可以修改新建对话、添加图片和录音的快捷键，也可以将发送键从 Enter 改为 Ctrl+Enter。按 Shift+Enter 换行。启用语音识别后，默认全局录音快捷键为 Ctrl+Shift+R。在 Wayland 下，桌面环境通过门户分配实际快捷键。[配置 Hyprland 快捷键](docs/dev/hyprland.md#global-recording-shortcut)。

通过 **Chat options → Appearance** 切换深色或浅色主题。要自定义主题，先导出主题，修改 JSON 文件中的名称和颜色，再导入。参阅[主题配置](docs/dev/configuration.md#appearance)。

## 集成 libagent

无图形界面的环境可添加 `-DAGENT_HEADLESS=ON`，编译时排除截图功能及相关依赖。

libagent 使用 C++17，无需 Qt 或 Live2D。构建静态库时，将 `BUILD_SHARED_LIBS` 设为 `OFF`。

```sh
cmake -S libraries/agent -B build-lib -DBUILD_SHARED_LIBS=ON
cmake --build build-lib --config Release
cd build-lib
ctest -C Release --output-on-failure
```

调用 `agent::Agent::open("agent.json")` 加载配置，调用 `openSession("main")` 打开会话。用 `submit()` 发送消息，并在事件循环中调用 `poll()`。示例演示了如何提交请求，并通过会话回调接收文字、图片和音频。参阅 [C++ 示例](libraries/agent/test/runtime.cpp)或 [C 示例](libraries/agent/test/consumer.c)。

项目采用 [Apache 2.0 许可证](LICENSE.txt)。Live2D SDK 的版权归 Live2D 所有。应用还使用了 [stb](https://github.com/nothings/stb)、[nlohmann/json](https://github.com/nlohmann/json) 和 [mcp.cpp](https://github.com/SSRVodka/mcp.cpp)。

[技术文档](docs/dev/architecture.md) | [libagent 接口](docs/dev/libagent.md#public-api-and-hooks)
