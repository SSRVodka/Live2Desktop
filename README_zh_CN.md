# Live2Desktop

<img src="logo.png" width="220" alt="Live2Desktop">

[English](README.md)

在桌面上用文字或语音与 Live2D 角色聊天。切换角色后，可以继续刚才的对话。

现在可以[构建并运行桌面应用](#运行桌面应用)。独立的交互库仍在开发中。

## 重构后的用法

### 桌面应用

在 [`settings.json`](docs/dev/configuration.md#proposed-schema) 中，将 `active_agent` 设为要使用的智能体配置名称，再从托盘菜单打开 **Chat**。如果智能体缺少某项语音能力，可以单独配置相应的服务。启用语音输出和绘图工具后，试着说“解释一下日食是怎么发生的，再画一张示意图”。角色开口讲解时，绘图工具可以同时作图，智能体也能继续生成下一句话。

### 交互库

1. 在 C++17 项目中链接交互库，或通过 C 接口从其他语言调用。应用无需依赖 Qt 或 Live2D。
2. 创建会话，选择内置智能体或接入自己的智能体。订阅事件并发送文字、音频或图片。
3. 收到文字和图片后及时显示，同步播放语音。用户打断时，取消当前轮次。

## 运行桌面应用

安装 Git、CMake 3.16 或更高版本、支持 C++17 的编译器，以及包含 Multimedia 的 Qt 5.15 开发包。Linux 还需要 X11 和 OpenGL 开发包。Windows 请使用 MSVC，并在 CMake 配置命令中加上 `-DBUILD_SHARED_LIBS=OFF`。

```sh
git clone --recurse-submodules https://github.com/SSRVodka/Live2Desktop.git
cd Live2Desktop
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
```

在 `build/bin` 中找到 `Live2Desktop`。使用 Visual Studio 构建时，程序位于 `build/bin/Release`。启动前，打开程序所在目录下的 `config/module_config.json`。

1. 首次使用时，将 `mcp.enable` 设为 `false`，跳过外部工具的启动。
2. 如需聊天，将 `llm.model` 和 `llm.base_url` 分别设为模型名称和服务地址，地址末尾省略 `/v1/chat/completions`。如需从环境变量 `LLM_API_KEY` 读取密钥，请删除 `llm.api_key` 字段。
3. 启动程序，从托盘菜单打开 **Chat** 开始聊天。选择 **Switch** 切换角色，选择 **Geometry Edit** 移动角色或调整大小。

在 Linux 上使用语音输入前，请在仓库根目录运行 `./get_model.sh`。按 `Ctrl+Shift+R` 开始录音，再按一次发送。如需语音回复，请安装 FFmpeg，将 `tts.server_url` 设为完整的语音合成接口地址，并填写 `tts.model` 和 `tts.voice`。修改配置后重启应用。

### 不依赖 Qt 的 C++ 核心测试

在仓库根目录运行[会话测试](test/test_session.cpp)和音频测试。

```sh
cmake -S . -B build-core -DCORE_ONLY=ON
cmake --build build-core --config Release
cd build-core
ctest -C Release --output-on-failure
```

项目采用 [Apache 2.0 许可证](LICENSE.txt)。Live2D 保留其 SDK 的著作权。应用使用了 [nlohmann/json](https://github.com/nlohmann/json)、[cpp-httplib](https://github.com/yhirose/cpp-httplib)、[ggml](https://github.com/ggml-org/ggml) 和 [cpp-mcp](https://github.com/hkr04/cpp-mcp)。

[技术文档](docs/dev/architecture.md)
