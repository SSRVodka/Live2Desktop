#pragma once
#include "agent/logging.h"
#include <filesystem>
#include <map>
#include <string>
#include <vector>
struct Endpoint {
    std::string endpoint, model, api_key_env, api_key;
    int timeoutMs = 30000;
    explicit operator bool() const { return !endpoint.empty(); }
};
struct LLMConfig : Endpoint {
    std::string system_prompt, extraBody = "{}";
    bool stream = true, images = false;
};
struct SpeechConfig : Endpoint {
    std::string mode, voice, language;
    bool automatic = false;
};
struct DeepSeekConfig {
    bool search = false, fetch = false;
    std::string endpoint = "https://api.deepseek.com";
    std::string api_key_env, api_key;
    int timeoutMs = 30000, count = 5, maxContentChars = 12000;
};
struct ServerConfig {
    std::string command, url, transport = "stdio", auth_token_env;
    std::vector<std::string> args;
    std::map<std::string, std::string> env;
    std::vector<std::string> exclude_tools;
};
struct ModuleConfig {
    agent::EventLevel eventLevel = agent::EventLevel::Info;
    LLMConfig llm;
    SpeechConfig stt, tts;
    DeepSeekConfig deepseek;
    bool enableMcp = false;
    bool autoSpeak = true, search = true, screenshot = false, shell = false;
    std::vector<std::string> pinnedTools;
    int maxTokens = 32768, reserve = 4096, keepTurns = 4;
    double threshold = 0.8, target = 0.4;
    std::filesystem::path dataDirectory; // Empty keeps conversation history in memory only.
    std::vector<std::filesystem::path> skillRoots;
    std::map<std::string, ServerConfig> servers;
    // Parse an immutable candidate. Only the host resolves credentials at session creation.
    static ModuleConfig parse(const std::string& json, std::filesystem::path base = ".");
    static ModuleConfig load(const std::filesystem::path& file);
    std::vector<std::string> resolveCredentials();
};
