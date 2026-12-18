#include "platform.h"
#include <glib-unix.h>
#include <gio/gio.h>
#include <algorithm>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <png.h>
#include <condition_variable>
#include <thread>

namespace agent {
namespace {
using namespace std::chrono_literals;
constexpr auto service = "org.freedesktop.portal.Desktop";
constexpr auto object = "/org/freedesktop/portal/desktop";
constexpr auto screencast = "org.freedesktop.portal.ScreenCast";
constexpr auto requestInterface = "org.freedesktop.portal.Request";
constexpr auto sessionInterface = "org.freedesktop.portal.Session";

std::string encode(const spa_video_info_raw& format, const spa_data& plane) {
    const auto w = format.size.width, h = format.size.height;
    if (!w || !h || uint64_t(w) * h > 33554432 || !plane.data || !plane.chunk)
        return {};
    const auto& chunk = *plane.chunk;
    if (chunk.stride < int64_t(w) * 4 || chunk.offset > plane.maxsize ||
        chunk.size > plane.maxsize - chunk.offset || uint64_t(chunk.stride) * (h - 1) + w * 4 > chunk.size ||
        (chunk.flags & SPA_CHUNK_FLAG_CORRUPTED))
        return {};
    const bool bgr = format.format == SPA_VIDEO_FORMAT_BGRx || format.format == SPA_VIDEO_FORMAT_BGRA;
    if (!bgr && format.format != SPA_VIDEO_FORMAT_RGBx && format.format != SPA_VIDEO_FORMAT_RGBA)
        return {};
    // Ignore padding and the unused alpha byte in RGBx/BGRx frames.
    std::vector<uint8_t> rgb(w * h * 3);
    auto out = rgb.data();
    for (uint32_t row = 0; row < h; ++row) {
        auto src = static_cast<uint8_t*>(plane.data) + chunk.offset + row * chunk.stride;
        for (uint32_t i = 0; i < w; ++i, src += 4) {
            *out++ = src[bgr ? 2 : 0];
            *out++ = src[1];
            *out++ = src[bgr ? 0 : 2];
        }
    }
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    image.width = w;
    image.height = h;
    image.format = PNG_FORMAT_RGB;
    image.flags = PNG_IMAGE_FLAG_FAST;
    png_alloc_size_t size = std::min<size_t>(screenshotLimit, PNG_IMAGE_PNG_SIZE_MAX(image));
    std::string bytes(size, 0);
    if (!png_image_write_to_memory(&image, bytes.data(), &size, 0, rgb.data(), 0, nullptr))
        return {};
    bytes.resize(size);
    return bytes;
}

class PortalCapture final : public ScreenCapture {
    const std::string display;
    GMainContext* context = g_main_context_new();
    GCancellable* cancel = g_cancellable_new();
    std::atomic<bool> ready{false};
    std::mutex mutex;
    std::condition_variable changed;
    bool requested = false;
    std::string png;

    // All portal and PipeWire objects belong to this worker's private event loop.
    bool closed = false;
    pw_stream* stream = nullptr;
    spa_video_info_raw format{};
    std::thread worker;

    void receive() {
        auto buffer = pw_stream_dequeue_buffer(stream);
        if (!buffer)
            return;
        {
            std::lock_guard lock(mutex);
            if (requested && buffer->buffer->n_datas) {
                const auto& plane = buffer->buffer->datas[0];
                if (plane.chunk && plane.chunk->size) {
                    try {
                        png = encode(format, plane);
                    } catch (...) {
                        png.clear();
                    }
                    requested = false;
                    changed.notify_all();
                }
            }
        }
        pw_stream_queue_buffer(stream, buffer);
    }
    void readStream(pw_loop* loop, pw_core* core, uint32_t node, uint64_t serial) {
        auto props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", nullptr);
        if (serial)
            pw_properties_set(props, PW_KEY_TARGET_OBJECT, std::to_string(serial).c_str());
        stream = pw_stream_new(core, "libagent screenshot", props);
        if (!stream)
            return;
        spa_hook listener{};
        pw_stream_events events{};
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = [](void* data, pw_stream_state, pw_stream_state state, const char*) {
            auto& self = *static_cast<PortalCapture*>(data);
            if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
                self.closed = true;
            if (state == PW_STREAM_STATE_PAUSED || state == PW_STREAM_STATE_STREAMING)
                self.ready = true;
        };
        events.param_changed = [](void* data, uint32_t id, const spa_pod* param) {
            if (id == SPA_PARAM_Format && param)
                spa_format_video_raw_parse(param, &static_cast<PortalCapture*>(data)->format);
        };
        events.process = [](void* data) { static_cast<PortalCapture*>(data)->receive(); };
        pw_stream_add_listener(stream, &listener, &events, this);
        uint8_t storage[1024];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
        const spa_pod* params[] = {static_cast<spa_pod*>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat, SPA_FORMAT_mediaType,
            SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format,
            SPA_POD_CHOICE_ENUM_Id(5, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_RGBx,
                                   SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBA)))};
        auto flags = pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                     PW_STREAM_FLAG_INACTIVE | PW_STREAM_FLAG_DONT_RECONNECT);
        if (pw_stream_connect(stream, PW_DIRECTION_INPUT, serial ? PW_ID_ANY : node, flags, params, 1) < 0)
            closed = true;
        auto source = g_unix_fd_source_new(pw_loop_get_fd(loop), G_IO_IN);
        GUnixFDSourceFunc dispatch = [](int, GIOCondition, gpointer data) -> gboolean {
            pw_loop_iterate(static_cast<pw_loop*>(data), 0);
            return G_SOURCE_CONTINUE;
        };
        g_source_set_callback(source, G_SOURCE_FUNC(dispatch), loop, nullptr);
        g_source_attach(source, context);
        bool active = false;
        while (!closed && !g_cancellable_is_cancelled(cancel)) {
            g_main_context_iteration(context, TRUE);
            if (closed)
                break;
            std::lock_guard lock(mutex);
            if (active != requested) {
                active = requested;
                if (pw_stream_set_active(stream, active) < 0)
                    break;
            }
        }
        ready = false;
        changed.notify_all();
        g_source_destroy(source);
        g_source_unref(source);
        pw_stream_destroy(stream);
    }
    void connectStream(GDBusConnection* bus, const char* session, GVariant* result) {
        g_autoptr(GVariant) streams = g_variant_lookup_value(result, "streams", G_VARIANT_TYPE("a(ua{sv})"));
        if (!streams || g_variant_n_children(streams) != 1)
            return;
        uint32_t node;
        guint64 serial = 0;
        g_autoptr(GVariant) props = nullptr;
        g_variant_get_child(streams, 0, "(u@a{sv})", &node, &props);
        g_variant_lookup(props, "pipewire-serial", "t", &serial);
        if (!serial && node == PW_ID_ANY)
            return;
        g_autoptr(GUnixFDList) fds = nullptr;
        g_autoptr(GVariant) reply = g_dbus_connection_call_with_unix_fd_list_sync(
            bus, service, object, screencast, "OpenPipeWireRemote",
            g_variant_new("(oa{sv})", session, nullptr), G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 3000,
            nullptr, &fds, cancel, nullptr);
        if (!reply || !fds)
            return;
        int handle;
        g_variant_get(reply, "(h)", &handle);
        pw_init(nullptr, nullptr);
        if (auto loop = pw_loop_new(nullptr)) {
            pw_loop_enter(loop);
            if (auto ctx = pw_context_new(loop, nullptr, 0)) {
                int fd = g_unix_fd_list_get(fds, handle, nullptr);
                if (fd >= 0) {
                    if (auto core = pw_context_connect_fd(ctx, fd, nullptr, 0)) {
                        readStream(loop, core, node, serial);
                        pw_core_disconnect(core);
                    }
                }
                pw_context_destroy(ctx);
            }
            pw_loop_leave(loop);
            pw_loop_destroy(loop);
        }
        pw_deinit();
    }
    void close(GDBusConnection* bus, const char* path, const char* interface) {
        g_dbus_connection_call(bus, service, path, interface, "Close", nullptr, nullptr,
                               G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, nullptr, nullptr, nullptr);
    }

    GVariant* request(GDBusConnection* bus, const char* method, const char* session = nullptr) {
        auto token = "agent" + std::to_string(g_random_int());
        std::string sender = g_dbus_connection_get_unique_name(bus) + 1;
        std::replace(sender.begin(), sender.end(), '.', '_');
        auto path = std::string(object) + "/request/" + sender + "/" + token;
        // Subscribe before calling the portal so even an immediate denial is observed.
        g_autoptr(GVariant) response = nullptr;
        auto received = [](GDBusConnection*, const char*, const char*, const char*, const char*,
                           GVariant* params,
                           gpointer data) { *static_cast<GVariant**>(data) = g_variant_ref(params); };
        auto id = g_dbus_connection_signal_subscribe(bus, service, requestInterface, "Response", path.c_str(),
                                                     nullptr, G_DBUS_SIGNAL_FLAGS_NONE, received, &response,
                                                     nullptr);
        GVariant* args;
        if (!session)
            args = g_variant_new_parsed("({'handle_token': <%s>, 'session_handle_token': <%s>},)",
                                        token.c_str(), token.c_str());
        else if (std::string_view(method) == "SelectSources")
            args =
                g_variant_new_parsed("(%o, {'handle_token': <%s>, 'types': <uint32 1>, 'multiple': <false>, "
                                     "'persist_mode': <uint32 1>})",
                                     session, token.c_str());
        else
            args = g_variant_new_parsed("(%o, '', {'handle_token': <%s>})", session, token.c_str());
        g_autoptr(GVariant) reply =
            g_dbus_connection_call_sync(bus, service, object, screencast, method, args, G_VARIANT_TYPE("(o)"),
                                        G_DBUS_CALL_FLAGS_NONE, 3000, cancel, nullptr);
        if (reply) {
            const char* actual;
            g_variant_get(reply, "(&o)", &actual);
            while (path == actual && !response && !closed && !g_cancellable_is_cancelled(cancel))
                g_main_context_iteration(context, TRUE);
            if (!response)
                close(bus, actual, requestInterface);
        }
        g_dbus_connection_signal_unsubscribe(bus, id);
        if (!response || closed || g_cancellable_is_cancelled(cancel) ||
            !g_variant_is_of_type(response, G_VARIANT_TYPE("(ua{sv})")))
            return nullptr;
        uint32_t status;
        g_variant_get_child(response, 0, "u", &status);
        return status == 0 ? g_variant_get_child_value(response, 1) : nullptr;
    }
    void authorize() {
        g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, cancel, nullptr);
        if (!bus)
            return;
        g_autoptr(GVariant) created = request(bus, "CreateSession");
        const char* session;
        if (!created || !g_variant_lookup(created, "session_handle", "&s", &session) ||
            !g_variant_is_object_path(session))
            return;
        auto revoked = [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant*,
                          gpointer data) {
            auto& self = *static_cast<PortalCapture*>(data);
            self.ready = false;
            self.closed = true;
            self.changed.notify_all();
        };
        auto id =
            g_dbus_connection_signal_subscribe(bus, service, sessionInterface, "Closed", session, nullptr,
                                               G_DBUS_SIGNAL_FLAGS_NONE, revoked, this, nullptr);
        g_autoptr(GVariant) selected = request(bus, "SelectSources", session);
        if (selected) {
            g_autoptr(GVariant) started = request(bus, "Start", session);
            if (started)
                connectStream(bus, session, started);
        }
        g_dbus_connection_signal_unsubscribe(bus, id);
        close(bus, session, sessionInterface);
    }

  public:
    explicit PortalCapture(std::string target)
        : display(std::move(target)), worker([this] {
              g_main_context_push_thread_default(context);
              authorize();
              g_main_context_pop_thread_default(context);
          }) {}
    ~PortalCapture() override {
        g_cancellable_cancel(cancel);
        g_main_context_wakeup(context);
        worker.join();
        g_object_unref(cancel);
        g_main_context_unref(context);
    }
    bool available() const override { return ready && display == captureDisplay(); }
    ToolResult take(const std::atomic<bool>& stop) override {
        std::unique_lock lock(mutex);
        if (!ready || requested || !png.empty())
            return {"Capture unavailable or busy", {}, true};
        requested = true;
        g_main_context_wakeup(context);
        auto deadline = std::chrono::steady_clock::now() + 10s;
        while (requested && ready && !stop && std::chrono::steady_clock::now() < deadline)
            changed.wait_for(lock, 25ms);
        requested = false;
        g_main_context_wakeup(context);
        std::string bytes;
        bytes.swap(png);
        if (stop || !available() || bytes.empty())
            return {"Screen capture failed", {}, true};
        return {"Image returned", {{Modality::Image, std::move(bytes), 0, 0, "image/png"}}};
    }
};
} // namespace

std::shared_ptr<ScreenCapture> openPortal(const std::string& display) {
    return std::make_shared<PortalCapture>(display);
}
} // namespace agent
