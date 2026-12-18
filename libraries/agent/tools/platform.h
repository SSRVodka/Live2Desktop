#pragma once
#include "agent/session.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace agent {
inline constexpr size_t commandLimit = 64 * 1024;
inline constexpr size_t screenshotLimit = 16 * 1024 * 1024;

class ScreenCapture {
  public:
    virtual ~ScreenCapture() = default;
    virtual bool available() const = 0;
    virtual ToolResult take(const std::atomic<bool>& stop) = 0;
};
std::shared_ptr<ScreenCapture> openCapture(const std::string& wayland);
#ifdef AGENT_PORTAL
std::shared_ptr<ScreenCapture> openPortal(const std::string& display);
#endif
std::string captureDisplay();
const char* shellDescription();
bool shellAvailable();
ToolResult runShell(const std::string& args, const std::atomic<bool>& stop);
ToolResult commandResult(int code, const std::string& output);
#ifdef _WIN32
ToolResult capturePng(HDC source, RECT area);
ToolResult runPowerShell(const std::string& command, int timeout, const std::atomic<bool>& stop);
#endif
} // namespace agent
