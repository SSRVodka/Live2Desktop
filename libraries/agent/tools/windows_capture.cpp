#include "platform.h"
#include <gdiplus.h>
#include <wrl/client.h>

namespace agent {
namespace {
RECT desktop() {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}
struct Imaging {
    ULONG_PTR token = 0;
    Imaging() {
        Gdiplus::GdiplusStartupInput options;
        Gdiplus::GdiplusStartup(&token, &options, nullptr);
    }
    ~Imaging() {
        if (token)
            Gdiplus::GdiplusShutdown(token);
    }
};
} // namespace

std::string captureDisplay() {
    USEROBJECTFLAGS flags{};
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags), nullptr) ||
        !(flags.dwFlags & WSF_VISIBLE))
        return {};
    auto input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input)
        return {};
    char active[256], current[256];
    bool same = GetUserObjectInformationA(input, UOI_NAME, active, sizeof(active), nullptr) &&
                GetUserObjectInformationA(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, current,
                                          sizeof(current), nullptr) &&
                !strcmp(active, current);
    CloseDesktop(input);
    auto r = desktop();
    if (!same || IsRectEmpty(&r))
        return {};
    return std::string(active) + ":" + std::to_string(r.left) + "," + std::to_string(r.top) + "," +
           std::to_string(r.right) + "," + std::to_string(r.bottom);
}
ToolResult capturePng(HDC source, RECT area) {
    ToolResult failure{"Screen capture failed", {}, true};
    int w = area.right - area.left, h = area.bottom - area.top;
    if (!source || w < 1 || h < 1 || int64_t(w) * h > 33554432)
        return failure;
    Imaging imaging;
    if (!imaging.token)
        return failure;
    Gdiplus::Bitmap bitmap(w, h, PixelFormat32bppRGB);
    {
        Gdiplus::Graphics graphics(&bitmap);
        auto target = graphics.GetHDC();
        if (!target)
            return failure;
        auto ok = BitBlt(target, 0, 0, w, h, source, area.left, area.top, SRCCOPY | CAPTUREBLT);
        graphics.ReleaseHDC(target);
        if (!ok)
            return failure;
    }
    // GDI+ PNG encoder CLSID.
    constexpr CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    Microsoft::WRL::ComPtr<IStream> stream;
    STATSTG stat{};
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) ||
        bitmap.Save(stream.Get(), &png) != Gdiplus::Ok || FAILED(stream->Stat(&stat, STATFLAG_NONAME)) ||
        stat.cbSize.QuadPart > screenshotLimit || FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr)))
        return failure;
    std::string bytes(stat.cbSize.LowPart, '\0');
    if (stream->Read(bytes.data(), ULONG(bytes.size()), nullptr) != S_OK)
        return failure;
    return {"Image returned", {{Modality::Image, std::move(bytes), 0, 0, "image/png"}}};
}
namespace {
class WindowsCapture final : public ScreenCapture {
    const std::string target = captureDisplay();

  public:
    bool available() const override { return !target.empty() && target == captureDisplay(); }
    ToolResult take(const std::atomic<bool>&) override {
        auto release = [](HDC dc) { ReleaseDC(nullptr, dc); };
        std::unique_ptr<std::remove_pointer_t<HDC>, decltype(release)> source(GetDC(nullptr), release);
        return capturePng(source.get(), desktop());
    }
};
} // namespace
std::shared_ptr<ScreenCapture> openCapture(const std::string&) {
    auto source = std::make_shared<WindowsCapture>();
    return source->available() ? source : nullptr;
}
} // namespace agent
