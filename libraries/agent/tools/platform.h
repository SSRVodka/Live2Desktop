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

std::string captureDisplay();
const char* shellDescription();
bool platformAvailable(const std::string& name);
ToolResult platformTool(const std::string& name, const std::string& args, const std::atomic<bool>& stop);
ToolResult commandResult(int code, const std::string& output);
#ifdef _WIN32
ToolResult capturePng(HDC source, RECT area);
ToolResult runWindowsTool(bool capture, const std::string& command, int timeout,
                          const std::atomic<bool>& stop);
#endif
} // namespace agent
