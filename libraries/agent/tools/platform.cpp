#include "platform.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#if defined(__linux__)
#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#endif
namespace agent {
#ifndef _WIN32
const char* shellDescription() { return "Run a Bash command on Linux"; }
bool shellAvailable() {
#ifdef __linux__
    struct stat info{};
    return stat("/bin/bash", &info) == 0 && S_ISREG(info.st_mode) && access("/bin/bash", X_OK) == 0;
#else
    return false;
#endif
}
#endif
ToolResult commandResult(int code, const std::string& output) {
    return {nlohmann::json{{"exit_code", code}, {"output", output}}.dump(
                -1, ' ', false, nlohmann::json::error_handler_t::replace),
            {},
            code != 0};
}
#if defined(__linux__)
namespace {
ToolResult process(const char* const argv[], int timeout, const std::atomic<bool>& stop,
                   bool capture = false) {
    ToolResult failure{"Tool unavailable", {}, true};
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) != 0)
        return failure;
    auto pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        int null = open("/dev/null", O_RDWR);
        dup2(null, STDIN_FILENO);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(capture ? null : pipefd[1], STDERR_FILENO);
        close(null);
        close(pipefd[0]);
        close(pipefd[1]);
        execv(argv[0], const_cast<char* const*>(argv));
        _exit(127);
    }
    close(pipefd[1]);
    if (pid < 0) {
        close(pipefd[0]);
        return failure;
    }
    setpgid(pid, pid);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
    std::string output;
    int status = 0;
    bool finished = false;
    pollfd descriptor{pipefd[0], POLLIN, 0};
    char buffer[8192];
    while (!stop && std::chrono::steady_clock::now() < end &&
           output.size() <= (capture ? screenshotLimit : commandLimit)) {
        poll(&descriptor, 1, 20);
        auto n = read(pipefd[0], buffer, sizeof(buffer));
        if (n > 0)
            output.append(buffer, n);
        if (n == 0) {
            if (waitpid(pid, &status, WNOHANG) == pid) {
                finished = true;
                break;
            }
            poll(nullptr, 0, 5);
        }
    }
    close(pipefd[0]);
    if (!finished) {
        kill(-pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        return {"Cancelled, timed out or output limit exceeded", {}, true};
    }
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (!capture)
        return commandResult(code, output);
#ifdef AGENT_SCREENSHOT
    if (code == 0 && output.size() >= 24 && output.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0)
        return {"Image returned", {{Modality::Image, std::move(output), 0, 0, "image/png"}}};
#endif
    return failure;
}
} // namespace
#endif
ToolResult runShell(const std::string& args, const std::atomic<bool>& stop) {
    auto j = nlohmann::json::parse(args);
    auto command = j.value("command", "");
    auto timeout = std::clamp(j.value("timeout_ms", 10000), 10, 30000);
    if (stop || !shellAvailable() || command.empty() || command.find(char(0)) != command.npos)
        return {"Shell unavailable", {}, true};
#ifdef _WIN32
    return runPowerShell(command, timeout, stop);
#elif defined(__linux__)
    const char* argv[]{"/bin/bash", "--noprofile", "--norc", "-c", command.c_str(), nullptr};
    return process(argv, timeout, stop);
#else
    return {"Shell unavailable", {}, true};
#endif
}

#if defined(__linux__) && defined(AGENT_SCREENSHOT)
std::string captureDisplay() {
    std::string socket, target;
    if (auto wayland = std::getenv("WAYLAND_DISPLAY"); wayland && *wayland) {
        socket = wayland;
        if (socket.front() != '/') {
            auto root = std::getenv("XDG_RUNTIME_DIR");
            if (!root || !*root)
                return {};
            socket = std::string(root) + "/" + socket;
        }
        target = "wayland:" + socket;
    } else if (auto x = std::getenv("DISPLAY"); x && *x) {
        std::string display(x);
        if (display.rfind("unix:", 0) == 0)
            display.erase(0, 4);
        if (display.front() != ':')
            return {};
        auto number = display.substr(1, display.find('.') - 1);
        if (number.empty() || number.find_first_not_of("0123456789") != number.npos)
            return {};
        socket = "/tmp/.X11-unix/X" + number;
        target = "x11:" + display;
    } else
        return {};
    struct stat info{};
    if (stat(socket.c_str(), &info) || !S_ISSOCK(info.st_mode))
        return {};
    return target + ":" + std::to_string(info.st_ino);
}
namespace {
class DirectCapture final : public ScreenCapture {
    std::string target;
    bool wayland;

  public:
    explicit DirectCapture(std::string display)
        : target(std::move(display)), wayland(target.rfind("wayland:", 0) == 0) {}
    bool available() const override {
        return target == captureDisplay() && access(wayland ? "/usr/bin/grim" : "/usr/bin/import", X_OK) == 0;
    }
    ToolResult take(const std::atomic<bool>& stop) override {
        const char* grim[]{"/usr/bin/grim", "-", nullptr};
        const char* import[]{"/usr/bin/import", "-window", "root", "png:-", nullptr};
        return process(wayland ? grim : import, 10000, stop, true);
    }
};
} // namespace
std::shared_ptr<ScreenCapture> openCapture(const std::string& wayland) {
    auto display = captureDisplay();
    if (display.empty())
        return {};
    if (display.rfind("wayland:", 0) == 0 && wayland != "grim") {
#ifdef AGENT_PORTAL
        return openPortal(display);
#else
        return {};
#endif
    }
    auto source = std::make_shared<DirectCapture>(display);
    return source->available() ? source : nullptr;
}
#endif
} // namespace agent
