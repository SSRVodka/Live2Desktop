# Build from source

Use these instructions for development or packaging. The [user guide](../../README.md) covers the compiled desktop application. To use the agent in another application, go straight to the [standalone build](#standalone-build).

## Get the source

Install Git, CMake 3.16 or newer, and a toolchain with a C compiler and C++17 support. Run the commands below from the repository root after cloning.

```sh
git clone --recurse-submodules https://github.com/SSRVodka/Live2Desktop.git
cd Live2Desktop
```

For an existing checkout, run `git submodule update --init --recursive`. The submodules supply [stb](https://github.com/nothings/stb) and [mcp.cpp](https://github.com/SSRVodka/mcp.cpp). The repository includes [nlohmann/json](https://github.com/nlohmann/json), the Cubism Native 5-r.5 framework and platform-specific Cubism Core binaries.

## Dependencies

Use matching architectures for the compiler, Qt and native libraries. Supply development headers and link libraries for each dependency. If CMake cannot find a dependency, add its installation prefix to `CMAKE_PREFIX_PATH`.

| Target or feature | Requirements |
|---|---|
| All builds | SQLite 3, libcurl, libyaml (the C library) and threads |
| Desktop | Qt 5.15 Core, Gui, Widgets, Concurrent, Network, Multimedia and OpenGL. Add Qt Test when building tests. |
| Linux desktop | Qt 5 D-Bus, X11 and OpenGL development files. The desktop links X11 even on Wayland. |
| Windows desktop | MSVC and a matching Qt 5.15 MSVC distribution. Use an x64 developer shell for x64 binaries. |
| Live transcription | Qt 5 WebSockets. Recorded transcription works without it. |
| Wayland screenshots | pkg-config, GIO Unix 2.58+, PipeWire 0.3.50+ and libpng 1.6+. CMake omits portal capture if these are missing. Global shortcuts use Qt D-Bus independently. |

## Desktop build

### Linux

```sh
cmake -S . -B build -DBUILD_TESTING=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
./build/bin/Live2Desktop
```

### Windows

In a Visual Studio developer shell with the dependency prefixes available to CMake, use the static project libraries. With a Visual Studio generator, the executable is in the configuration subdirectory.

```powershell
cmake -S . -B build -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF
cmake --build build --config Release --target Live2Desktop --parallel 4
.\build\bin\Release\Live2Desktop.exe
```

With a single-configuration generator such as Ninja, run `.\build\bin\Live2Desktop.exe`. Make the Qt runtime and any other required DLLs available to the process.

The build stages the model catalog, assets and shaders. Set `-DRES_PATH=/path/to/Resources` at configure time to use another catalog. The directory must contain `config.json` and the model and icon files it references. Service settings come from the embedded [template](../../config/settings.json) on first launch. See [per-user storage](configuration.md#per-user-storage).

## Desktop tests

Use the same build directory and toolchain as above. Reconfigure with tests enabled, build all targets and run CTest.

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build --config Release --parallel 4
cmake -E chdir build ctest -C Release --output-on-failure
```

The rendering test needs a graphical session with OpenGL. The Linux shortcut portal test uses `dbus-run-session` to isolate its D-Bus traffic. To test the core logic without Qt, Cubism or display capture, configure a separate top-level build directory with `-DCORE_ONLY=ON`.

## Desktop packaging

```sh
cmake --install build --config Release --component Desktop --prefix pack/usr
```

Use an empty staging prefix. The Desktop component installs the application and its assets. Include the runtime dependencies required by the target system when preparing release archives.

- **Linux** places the executable in `bin`, project shared libraries in `lib`, and `Resources`, `FrameworkShaders` and `ProjectShaders` under `share/Live2Desktop`. The executable searches `$ORIGIN/../lib` and project libraries search `$ORIGIN`. The launcher and icon go under `share/applications` and `share/pixmaps`.
- **Windows** places the three asset directories alongside `Live2Desktop.exe` in `bin`. Deploy the matching Qt DLLs and plugins alongside the executable, for example with `windeployqt` from the selected Qt installation. Check the remaining third-party DLLs on a clean system.

Keep the directory structure intact. Test a first launch from a different working directory with a fresh user profile. Verify that the avatar renders and the settings editor points to the user configuration directory.

## Standalone build

Build [libagent](../../libraries/agent) independently of Qt and Live2D. These commands build a shared library, run the library tests and install the headers, libraries and CMake package under `install`.

```sh
cmake -S libraries/agent -B build-lib -DBUILD_SHARED_LIBS=ON
cmake --build build-lib --config Release --parallel 4
cmake -E chdir build-lib ctest -C Release --output-on-failure
cmake --install build-lib --config Release --prefix ./install
```

| Option | Effect |
|---|---|
| `-DBUILD_SHARED_LIBS=OFF` | Build static libraries. |
| `-DAGENT_HEADLESS=ON` | Exclude screen capture, its dependencies and capture tests. Shell support still depends on a suitable runtime interpreter. |
| `-DAGENT_AUDIO=OFF` | Omit PCM and WAV helpers. The desktop requires these helpers. |

On Linux, the optional ScreenCast test uses a private bus, Python 3 with PyGObject, the ScreenCast interface XML, PipeWire, WirePlumber and GStreamer’s PipeWire plugin. The X11 capture test uses `xvfb-run`, Xvfb, xauth and ImageMagick’s `import`. The Windows capture test encodes a private bitmap as PNG. Capturing a real screen requires an interactive desktop.

Continue with [embedding libagent](embedding.md) or return to the [developer guide](README.md).
