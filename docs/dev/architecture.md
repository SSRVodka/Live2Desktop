# Desktop architecture

## Dependencies and ownership

`application_core` contains the C++17 session controller and PCM analysis. It depends only on the standard library. `SessionServices` describes the operations the controller can request. `desktop` supplies Qt adapters for network, audio, workers, windows and input. `settings` converts files to C++ values. Keep Qt, Cubism and provider types out of the controller and its public interfaces.

`main` owns the instance lock, catalog, service adapter and main window in that order. The adapter owns one in-memory `Session` for the lifetime of the app. The chat dialog subscribes to changes and rebuilds its view from the session when reopened. Changing the avatar preserves the agent configuration, conversation and outstanding operations.

## Session protocol

All commands and completions enter the session on the GUI thread. Each asynchronous operation gets a new ID. A completion must match both the ID and the current phase. Treat these three state machines independently.

| State | Transitions and ownership |
|---|---|
| Generation | An accepted submission appends one user message and starts a request. Deltas extend the partial reply. A tool batch appends one result per call ID in order and resumes generation once. Cancellation or failure discards the unfinished turn. |
| Capture | The hotkey or chat button that starts recording owns the microphone through transcription. Starting capture stops synthesis or playback. A valid transcript goes through the same submission path as typed text. |
| Playback | A completed speakable reply or local `/say` starts synthesis. The media player's playing signal starts WAV analysis. Stop, error or interruption clears it. Local `/clear` clears history and stops speech. |

The Qt network adapters own pending replies. Recognition runs on a dedicated thread. One worker serializes MCP calls. Cancellation prevents queued calls from starting and discards late results. An already executing tool can still finish and produce external effects. On shutdown the adapter aborts pending network work, stops audio and waits for workers before releasing the listener and stdio clients. Process signal handlers only set a flag for the Qt event loop.

## Rendering

`AnimeWidget` owns frame timing, pixel dimensions, pointer input and the current GL context. It creates one `AvatarEngine` and destroys it with the context current. The Cubism Native 5-r.5 implementation owns SDK initialization, the model, textures and render targets. A future engine can provide its own loader and capabilities through this interface.

Prepare a replacement model while retaining the current one. Run the selection callback only after the new assets load. Swap models only when that callback succeeds. Playback belongs to the host, so switching models continues the same WAV. A present RMS sample, including silence, takes precedence over motion audio. Cubism applies a total gain of 6.4.

## Persistence and verification

Parse settings into a candidate before replacing the current values. Keep environment credentials in memory. Edit JSON documents with nlohmann/json and commit them with `QSaveFile` to preserve unrelated fields and avoid partial writes. Building seeds missing configuration and metadata. The explicit `make update-config` command overwrites the runtime module configuration.

Build the controller independently with `cmake -S . -B build-core -DCORE_ONLY=ON`, then `cmake --build build-core` and `ctest --test-dir build-core`. The regular desktop build adds settings, local HTTP and desktop tests. The desktop test needs a display with OpenGL and the Hiyori fixture. Linux skips it when no display is available. The separate STT and hotkey executables support hardware-dependent checks.
