#include "platform.h"
#include <wincrypt.h>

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
    std::wstring script =
        L"$ProgressPreference = 'SilentlyContinue'\n"
        L"[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)\n";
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
} // namespace
ToolResult runPowerShell(const std::string& command, int timeout, const std::atomic<bool>& stop) {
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
const char* shellDescription() { return "Run a Windows PowerShell command"; }
bool shellAvailable() {
    auto attributes = GetFileAttributesW(powershell().c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
} // namespace agent
