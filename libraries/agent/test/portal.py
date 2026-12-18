"""Exercise a private ScreenCast service with a synthetic PipeWire video source."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from contextlib import ExitStack

try:
    from gi.repository import Gio, GLib
except ImportError:
    sys.exit(77)

interface = "org.freedesktop.portal.ScreenCast"
xml = Path("/usr/share/dbus-1/interfaces") / (interface + ".xml")
if not xml.exists() or not all(shutil.which(p) for p in ("pipewire", "pw-dump", "wireplumber", "gst-launch-1.0")):
    sys.exit(77)

variant = GLib.Variant
root = "/org/freedesktop/portal/desktop"
starts = 0
remotes = 0


def request(bus, sender, path, iface, method, args, invocation):
    global session, starts, remotes
    if method == "OpenPipeWireRemote":
        remotes += 1
        fds = Gio.UnixFDList.new()
        with socket.socket(socket.AF_UNIX) as remote:
            remote.connect(str(work / "pipewire-0"))
            fds.append(remote.fileno())
        invocation.return_value_with_unix_fd_list(variant("(h)", (0,)), fds)

        def revoke():
            if not (work / "revoke").exists():
                return True
            bus.emit_signal(sender, session, "org.freedesktop.portal.Session", "Closed", variant("(a{sv})", ({},)))
            return False

        GLib.timeout_add(10, revoke)
        return
    options = args.unpack()[-1]
    client = sender[1:].replace(".", "_")
    handle = f"{root}/request/{client}/" + options["handle_token"]
    result = {}
    status = 0
    if method == "CreateSession":
        session = f"{root}/session/{client}/" + options["session_handle_token"]
        result["session_handle"] = variant("s", session)
    if method == "SelectSources":
        assert options["types"] == 1 and not options["multiple"] and options["persist_mode"] == 1
    if method == "Start":
        starts += 1
        (work / str(starts)).touch()
        if starts == 1:
            invocation.return_value(variant("(o)", (handle,)))
            return  # Simulate shutdown while the picker is still open.
        status = int(starts == 2)
        props = {"pipewire-serial": variant("t", node["info"]["props"]["object.serial"])}
        result["streams"] = variant("a(ua{sv})", [(node["id"], props)])
    invocation.return_value(variant("(o)", (handle,)))
    bus.emit_signal(sender, handle, "org.freedesktop.portal.Request", "Response",
                    variant("(ua{sv})", (status, result)))


with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
    work = Path(tmp)
    os.environ.update(XDG_RUNTIME_DIR=tmp, XDG_STATE_HOME=tmp, XDG_CONFIG_HOME=tmp,
                      PIPEWIRE_RUNTIME_DIR=tmp, WAYLAND_DISPLAY="agent-test", GIO_USE_VFS="local")
    for key in ("DISPLAY", "WAYLAND_SOCKET", "PIPEWIRE_REMOTE"):
        os.environ.pop(key, None)
    display = stack.enter_context(socket.socket(socket.AF_UNIX))
    display.bind(str(work / "agent-test"))
    display.listen()

    def launch(*args):
        child = stack.enter_context(subprocess.Popen(args))
        stack.callback(child.terminate)
        return child

    launch("pipewire")
    for _ in range(100):
        if (work / "pipewire-0").exists():
            break
        time.sleep(0.02)
    launch("wireplumber", "-p", "policy")
    video = launch("gst-launch-1.0", "-q", "videotestsrc", "is-live=true", "pattern=red", "!",
                   "video/x-raw,format=BGRx,width=96,height=64,framerate=5/1", "!", "pipewiresink",
                   "mode=provide", "stream-properties=props,node.name=agent-test,media.class=Video/Source")
    for _ in range(50):
        if video.poll() is not None:
            sys.exit(77)
        nodes = json.loads(subprocess.check_output(["pw-dump"]))
        node = next((n for n in nodes if n.get("info", {}).get("props", {}).get("node.name") == "agent-test"), None)
        if node:
            break
        time.sleep(0.05)
    assert node
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    info = Gio.DBusNodeInfo.new_for_xml(xml.read_text()).interfaces[0]
    bus.register_object(root, info, request, None, None)
    name = bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
                         variant("(su)", ("org.freedesktop.portal.Desktop", 0)), None, 0, 1000, None)
    assert name.unpack() == (1,)
    probe = launch(sys.argv[1], "--portal", tmp)
    loop = GLib.MainLoop()
    GLib.timeout_add(20, lambda: True if probe.poll() is None else loop.quit())
    GLib.timeout_add_seconds(18, loop.quit)
    loop.run()
    assert probe.poll() == 0 and starts == 3 and remotes == 1
