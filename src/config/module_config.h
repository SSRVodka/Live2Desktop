#pragma once
#include "interaction/logging.h"
#include <map>
#include <string>
#include <vector>

struct Endpoint {
    std::string endpoint, model, credentialEnv, api_key;
    int timeoutMs = 30000;
    explicit operator bool() const { return !endpoint.empty(); }
};
struct LLMConfig : Endpoint {
    std::string system_prompt;
    bool stream = true, enable_thinking = false, images = false;
};
struct SpeechConfig : Endpoint {
    std::string mode, voice, language;
    bool automatic = false;
};
struct ServerConfig {
    std::string command;
    std::vector<std::string> args;
    std::map<std::string, std::string> env;
    std::vector<std::string> exclude_tools;
};
struct ModuleConfig {
    interaction::EventLevel eventLevel = interaction::EventLevel::Info;
    LLMConfig llm;
    SpeechConfig stt, tts;
    bool enableMcp = false;
    std::string host = "127.0.0.1";
    int port = 8889;
    std::map<std::string, ServerConfig> servers;
    // Parse an immutable candidate. Only the host resolves credentials at session creation.
    static ModuleConfig parse(const std::string& json);
    std::vector<std::string> resolveCredentials();
};
