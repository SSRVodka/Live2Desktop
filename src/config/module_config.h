#pragma once
#include <map>
#include <string>
#include <vector>
#include "utils/consts.h"

struct LLMConfig {
    std::string model = "gpt-4o";
    std::string system_prompt = "you are a helpful assistant";
    std::string api_key;
    std::string base_url = LLM_BASE_URL_DEFAULT;
    bool stream = false;
    bool enable_thinking = false;
};

struct ServerConfig {
    std::string command;
    std::vector<std::string> args;
    std::map<std::string, std::string> env;
    std::vector<std::string> exclude_tools;
};

struct ModuleConfig {
    std::string model;
    std::string language = "auto";
    TTS::tts_params_t tts;
    LLMConfig llm;
    bool enableMcp = false;
    std::string host = MCP_SERVER_LISTEN_DEFAULT;
    int port = MCP_SERVER_PORT_DEFAULT;
    std::map<std::string, ServerConfig> servers;

    bool load(const std::string& file);
};
