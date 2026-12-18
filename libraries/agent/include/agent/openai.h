#pragma once
#include "session.h"
#include <map>
#include <string_view>

namespace agent::openai {
// The protocol codecs accept and return UTF-8 bodies.
inline constexpr const char* reservedChatFields[] = {"model", "messages", "stream", "tools", "api_key", "api_key_env"};
std::string chatRequest(const std::vector<Message>& messages, const std::string& model,
                        const std::string& prompt, bool stream, const std::string& toolsJson,
                        const std::string& extraBodyJson = "{}",
                        const std::map<uint64_t, std::string>& continuation = {});
class ChatResponse {
  public:
    ChatResponse(Session& target, Operation id, bool streaming, bool usingTools)
        : session(target), operation(id), stream(streaming), allowSpeech(!usingTools) {}
    void feed(std::string_view bytes, bool final);

  private:
    void parse(std::string_view);
    Session& session;
    Operation operation;
    bool stream, allowSpeech, failed = false;
    std::map<unsigned, ToolCall> calls;
    size_t received = 0;
    std::string buffer, text, reasoning;
};
std::string synthesize(const std::string& text, const std::string& model, const std::string& voice, bool pcm);
std::string realtime(const std::string& model, const std::string& language, bool serverVad);
} // namespace agent::openai
