#include "../tools/platform.h"

int main() {
    // A private memory DC works even on a non-interactive build machine.
    auto source = CreateCompatibleDC(nullptr);
    auto bitmap = CreateBitmap(96, 64, 1, 32, nullptr);
    auto previous = SelectObject(source, bitmap);
    PatBlt(source, 0, 0, 96, 64, WHITENESS);
    auto result = agent::capturePng(source, {0, 0, 96, 64});
    auto oversized = agent::capturePng(source, {0, 0, 10000, 10000});
    SelectObject(source, previous);
    DeleteObject(bitmap);
    DeleteDC(source);
    if (result.failed || result.images.size() != 1 || !oversized.failed)
        return 1;
    auto& image = result.images.front();
    if (image.format != "image/png" || image.bytes.size() < 24 ||
        image.bytes.substr(0, 8) != std::string("\x89PNG\r\n\x1a\n", 8) ||
        image.bytes.substr(16, 8) != std::string("\0\0\0\x60\0\0\0\x40", 8))
        return 2;
    DWORD session;
    if (ProcessIdToSessionId(GetCurrentProcessId(), &session) && session == 0 &&
        agent::platformAvailable("screenshot"))
        return 3;
}
