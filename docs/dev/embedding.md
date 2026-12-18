# Embed libagent in a C++ application

First [build and install the standalone library](building.md#standalone-build). This example uses a text-only host and the built-in Chat Completions client. The same library also supports tools, media, session events and [workflow hooks](libagent.md#public-api-and-hooks).

## Link the library

Create a directory named `example` next to the `install` directory. Save the following as `example/CMakeLists.txt`.

```cmake
cmake_minimum_required(VERSION 3.16)
project(AgentExample LANGUAGES CXX)
find_package(agent CONFIG REQUIRED)
add_executable(chat main.cpp)
target_link_libraries(chat PRIVATE agent)
```

## Run a turn

Save the following as `example/main.cpp`. The host owns the polling loop. In a GUI, call `poll()` from a timer on the session’s owning thread so the window can keep processing input.

```cpp
#include <agent/runtime.h>
#include <chrono>
#include <iostream>
#include <thread>

int main() try {
    auto client = agent::Agent::open("agent.json");
    auto session = client.openSession("main");
    session->subscribe([](const agent::Event& event) {
        if (event.kind == agent::Kind::RunFailed)
            std::cerr << event.payload << '\n';
    });
    if (!session->submit("Say hello in one sentence."))
        return 1;
    while (!session->state().ready()) {
        session->poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto& messages = session->state().history;
    if (messages.empty() || messages.back().role != "assistant")
        return 1;
    std::cout << messages.back().text << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
```

Save the following as `agent.json` in the working directory. Substitute a full endpoint, model ID and any required [credentials](configuration.md#service-credentials). This example assumes a local service without authentication.

```json
{
  "model": {
    "enabled": true,
    "endpoint": "http://127.0.0.1:8888/v1/chat/completions",
    "model": "your-chat-model",
    "stream": false
  },
  "tools": { "history_search": { "enabled": false } }
}
```

Run the following from the directory containing `agent.json`, `example/` and `install/`. By default, `Agent::open` stores conversations in `data/` beside the configuration file. Pass a second path argument to choose another location.

```sh
cmake -S example -B example/build -DCMAKE_PREFIX_PATH="$PWD/install"
cmake --build example/build --config Release
./example/build/chat
```

With Visual Studio, run `.\example\build\Release\chat.exe` and make the installed DLLs available to the executable.

## Extend the host

- The [C++ runtime example](../../libraries/agent/test/runtime.cpp) demonstrates session callbacks, streaming, media and cancellation. The [integration tests](../../libraries/agent/test/integration.cpp) exercise persisted conversations and tools.
- The [C consumer](../../libraries/agent/test/consumer.c) checks the ABI version and demonstrates callback and buffer ownership. Release copied answers with `ia_free` and call `ia_close` outside callbacks after detaching producers.
- See [sessions and events](interaction.md) for ordering, cancellation, and access control, or return to the [developer guide](README.md).
