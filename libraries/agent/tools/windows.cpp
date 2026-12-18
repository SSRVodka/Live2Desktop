#include "platform.h"
#include <gdiplus.h>
#include <wincrypt.h>
#include <wrl/client.h>

namespace agent {

namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
std::wstring powershell() {
    wchar_t system[MAX_PATH];
    auto size = GetSystemDirectoryW(system, MAX_PATH);
    if (!size || size >= MAX_PATH)
        return {};
    return std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
}
std::wstring commandLine(const std::string& command) {
    // Encode the script as UTF-16LE to preserve PowerShell quoting and Unicode.
    int size =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command.data(), int(command.size()), nullptr, 0);
    if (size <= 0 || size > 12000)
        return {};
    std::wstring script = L"[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)\n";
    auto start = script.size();
    script.resize(start + size);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command.data(), int(command.size()),
                        script.data() + start, size);
    auto bytes = reinterpret_cast<const BYTE*>(script.data());
    auto length = DWORD(script.size() * sizeof(wchar_t));
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    DWORD count = 0;
    if (!CryptBinaryToStringW(bytes, length, flags, nullptr, &count))
        return {};
    std::wstring line =
        L"powershell.exe -NoLogo -NoProfile -NonInteractive -OutputFormat Text -EncodedCommand ";
    start = line.size();
    line.resize(start + count);
    if (!CryptBinaryToStringW(bytes, length, flags, line.data() + start, &count))
        return {};
    return line;
}
ToolResult execute(const std::string& command, int timeout, const std::atomic<bool>& stop) {
    ToolResult failure{"Cannot start Windows PowerShell", {}, true};
    auto line = commandLine(command);
    if (line.empty())
        return {"Invalid or oversized PowerShell command", {}, true};
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read, write;
    if (!CreatePipe(&read, &write, &security, 0))
        return failure;
    Handle reader(read, CloseHandle), writer(write, CloseHandle);
    Handle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                             OPEN_EXISTING, 0, nullptr),
                 CloseHandle);
    Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (input.get() == INVALID_HANDLE_VALUE ||
        !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return failure;

    // Only the two redirected handles may cross the process boundary.
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> storage(size);
    auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size))
        return failure;
    std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype(&DeleteProcThreadAttributeList)> guard(
        attributes, DeleteProcThreadAttributeList);
    HANDLE handles[] = {input.get(), write};
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles),
                                   nullptr, nullptr))
        return failure;
    STARTUPINFOEXW info{};
    info.lpAttributeList = attributes;
    info.StartupInfo.cb = sizeof(info);
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = input.get();
    info.StartupInfo.hStdOutput = info.StartupInfo.hStdError = write;
    PROCESS_INFORMATION child{};
    if (stop || !CreateProcessW(powershell().c_str(), line.data(), nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                nullptr, &info.StartupInfo, &child))
        return failure;
    Handle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    writer.reset();
    if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == DWORD(-1)) {
        TerminateProcess(process.get(), 1);
        return failure;
    }
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::string output;
    bool exited = false;
    while (!stop && std::chrono::steady_clock::now() < end && output.size() <= commandLimit) {
        DWORD available = 0;
        if (!PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr) &&
            GetLastError() != ERROR_BROKEN_PIPE)
            return {"Cannot read PowerShell output", {}, true};
        if (available) {
            char buffer[8192];
            DWORD n;
            if (!ReadFile(read, buffer, sizeof(buffer), &n, nullptr))
                return {"Cannot read PowerShell output", {}, true};
            output.append(buffer, n);
        } else if (exited) {
            DWORD code;
            if (!GetExitCodeProcess(process.get(), &code))
                return failure;
            return commandResult(int(code), output);
        } else {
            exited = WaitForSingleObject(process.get(), 10) == WAIT_OBJECT_0;
        }
    }
    return {"Cancelled, timed out or output limit exceeded", {}, true};
}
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

const char* shellDescription() { return "Run a Windows PowerShell command"; }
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
bool platformAvailable(const std::string& name) {
    return name == "shell" ? GetFileAttributesW(powershell().c_str()) != INVALID_FILE_ATTRIBUTES
                           : !captureDisplay().empty();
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
ToolResult runWindowsTool(bool capture, const std::string& command, int timeout,
                          const std::atomic<bool>& stop) {
    if (!capture)
        return execute(command, timeout, stop);
    auto release = [](HDC dc) { ReleaseDC(nullptr, dc); };
    std::unique_ptr<std::remove_pointer_t<HDC>, decltype(release)> source(GetDC(nullptr), release);
    return capturePng(source.get(), desktop());
}
} // namespace agent
