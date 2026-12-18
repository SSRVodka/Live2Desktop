#include "core/runtime.h"
#include <nlohmann/json.hpp>
#if defined(__linux__)
#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#endif
namespace agent {
std::string captureDisplay() {
    if (auto wayland = std::getenv("WAYLAND_DISPLAY"); wayland && *wayland) {
        auto root = std::getenv("XDG_RUNTIME_DIR");
        return std::string("wayland:") + (root ? root : "") + "/" + wayland;
    }
    if (auto x = std::getenv("DISPLAY"); x && *x)
        return std::string("x11:") + x;
    return {};
}
bool platformAvailable(const std::string& name) {
#ifdef __linux__
    if (name == "shell")
        return access("/bin/sh", X_OK) == 0;
    auto display = captureDisplay();
    return !display.empty() &&
           access(display.rfind("wayland:", 0) == 0 ? "/usr/bin/grim" : "/usr/bin/import", X_OK) == 0;
#else
    return false;
#endif
}
ToolResult platformTool(const std::string& name, const std::string& args, const std::atomic<bool>& stop) {
    ToolResult failure{"Tool unavailable", {}, true};
#ifdef __linux__
    if (!platformAvailable(name) || stop)
        return failure;
    auto j = nlohmann::json::parse(args);
    bool capture = name == "screenshot", wayland = captureDisplay().rfind("wayland:", 0) == 0;
    auto command = j.value("command", "");
    auto timeout = std::clamp(j.value("timeout_ms", 10000), 10, 30000);
    if (!capture && (command.empty() || command.find(char(0)) != command.npos))
        return failure;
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
        close(pipefd[0]);
        close(pipefd[1]);
        if (!capture)
            execl("/bin/sh", "sh", "-c", command.c_str(), (char*)nullptr);
        else if (wayland)
            execl("/usr/bin/grim", "grim", "-", (char*)nullptr);
        else
            execl("/usr/bin/import", "import", "-window", "root", "png:-", (char*)nullptr);
        _exit(127);
    }
    close(pipefd[1]);
    if (pid < 0) {
        close(pipefd[0]);
        return failure;
    }
    setpgid(pid, pid);
    fcntl(pipefd[0], F_SETFL, O_NONBLOCK);
    auto end = Clock::now() + std::chrono::milliseconds(timeout);
    std::string output;
    int status = 0;
    bool finished = false;
    pollfd descriptor{pipefd[0], POLLIN, 0};
    char buffer[8192];
    while (!stop && Clock::now() < end && output.size() <= (capture ? 16777216 : 65536)) {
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
        return {nlohmann::json{{"exit_code", code}, {"output", output}}.dump(
                    -1, ' ', false, nlohmann::json::error_handler_t::replace),
                {},
                code != 0};
    if (code == 0 && !output.empty())
        return {"Image returned", {{Modality::Image, std::move(output), 0, 0, "image/png"}}};
#endif
    return failure;
}
} // namespace agent
