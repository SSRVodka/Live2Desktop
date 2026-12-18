# Live2Desktop on Hyprland

## Global recording shortcut

Enable hearing in **Service settings** and restart Live2Desktop. With `xdg-desktop-portal-hyprland` running, add this [global binding](https://wiki.hypr.land/configuring/core/binds/globals/) to your Hyprland Lua configuration.

```lua
hl.bind("CTRL + SHIFT + R", hl.dsp.global("Live2Desktop:toggle-recording"))
```

Change the key combination in Hyprland to remap it. Clear the recording shortcut in **Keyboard shortcuts** to stop listening. Live2Desktop never edits compositor settings.

The [desktop shortcut handler](../../src/modules/hotkey/portal_shortcut.cpp) registers a named action over Qt D-Bus for both native Wayland and XWayland. Only the matching portal session and action can toggle recording. The installed desktop entry identifies the app to the portal. When running without an installed entry, Live2Desktop creates a temporary hidden entry in the user applications directory and removes it when the shortcut session ends.

## Window placement

The [desktop placement adapter](../../src/utils/platformWindowManager.cpp) saves the avatar rectangle independently of the [agent configuration](configuration.md). On Hyprland it uses native Unix sockets without launching a subprocess or installing a compositor extension.

## Why placement needs a platform adapter

The relevant distinction is who controls global placement. The [Wayland xdg-shell protocol](https://wayland.app/protocols/xdg-shell) defines surface-local window geometry and compositor-managed interactive moves. A normal top-level client cannot set arbitrary global coordinates through that interface. Floating windows on a stacking Wayland compositor face the same constraint. Use native Unix socket IPC on Hyprland.

For **Windows and stacking window managers on X11**, keep the existing [Qt Widgets geometry path](https://doc.qt.io/qt-5/restoring-geometry.html). Save the normal avatar geometry with `saveGeometry()` and restore it with `restoreGeometry()` before showing the window. Check the return value and fall back to a visible position if restoration fails. On X11, decorations can shift a managed window. Test returning from framed geometry editing to the frameless avatar before saving. On both platforms test changes in monitor layout and scaling. XWayland under Hyprland remains subject to compositor policy.

## Integration options

| Approach | Use and trade-off |
|---|---|
| Native IPC adapter in Live2Desktop | Selected for Hyprland. Supports discovery, placement and readback without launching `hyprctl`. Isolate version-specific request syntax in one module. |
| Optional [Lua window rules](https://wiki.hypr.land/0.57.0/configuring/core/rules/window-rules/) | Use for compositor preferences such as floating, pinning and initial focus. Preserve user rules. Avoid a second writer for saved position and size. |
| Compiled [Hyprland plugin](https://wiki.hypr.land/hyprland-plugins/development/getting-started/) | Feasible when placement before the first visible frame or an unavailable compositor hook becomes essential. It runs inside the compositor and requires version matching, packaging and testing across upgrades. Keep it optional. |

## Native IPC lifecycle

Use an asynchronous Qt adapter behind a small placement interface. Keep socket names, Lua syntax, monitors and window addresses inside the desktop placement adapter. Under `$XDG_RUNTIME_DIR/hypr/$HYPRLAND_INSTANCE_SIGNATURE/`, the [Hyprland IPC protocol](https://wiki.hypr.land/ipc/) exposes two sockets.

- `.socket.sock` handles individual requests such as `j/clients` and `j/monitors`. Direct IPC still uses the compositor's command grammar. Use the [window dispatchers](https://wiki.hypr.land/0.57.0/configuring/core/dispatchers/) for float, resize and move, with explicit targets and absolute coordinates.
- `.socket2.sock` carries lifecycle events. Subscribe when attaching the widget and request a fresh snapshot after connection. The `movewindow` event reports a workspace change. Pixel movement needs a separate geometry readback.

```mermaid
sequenceDiagram
    participant W as Avatar window
    participant A as Placement adapter
    participant H as Hyprland
    participant S as Settings
    W->>A: Window shown
    A->>H: Subscribe and query mapped clients
    H-->>A: Match window and output
    A->>S: Read last confirmed geometry
    opt Valid saved rectangle
        A->>H: Ensure floating, resize, then move
        A->>H: Query settled rectangle
        H-->>A: Actual position and size
    end
    W->>A: Geometry edit confirmed
    A->>H: Query current rectangle
    H-->>A: Valid mapped window
    A->>S: Persist confirmed geometry
```

1. **Resolve the window.** Match the process ID, application class and a stable role or distinct initial title for the avatar. Reject ambiguous matches, including chat and settings dialogs. Resolve the address on every readback. When moving between outputs, prefer the monitor containing the window center because the reported monitor ID can lag behind the move.
2. **Restore once.** Store a stable output identifier, logical position relative to its work area and logical size. Reconstruct the target from the current layout and clamp it to a visible work area. Avoid applying monitor scale twice. If the output disappeared, preserve its saved rectangle while using a visible fallback.
3. **Verify before saving.** Suppress writes during restoration. Check each reply and read back settled geometry with a bounded asynchronous retry. On a timeout or unsupported dispatcher, leave the window usable and retain the last good record. If the record is absent or invalid, keep the compositor’s initial placement.
4. **Capture user changes.** Read back on edit confirmation and after debounced resize events. For compositor-driven moves, sample at a low rate while editing and take a final snapshot before unmapping. Preserve the last valid sample if the surface has disappeared. Keep separate records per role for any dialogs that opt in.

## Verification

Move and resize the avatar, confirm the edit and restart the application. Compare the restored rectangle with the saved one using compositor readback. Repeat with a dialog open, differently scaled outputs, a disconnected output and an unavailable socket. Verify that no other window moves and that the UI remains responsive.
