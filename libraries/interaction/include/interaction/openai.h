#pragma once
#include "session.h"
#include <map>
#include <string_view>

namespace interaction::openai {
// The host owns transport and credentials. These codecs accept and return UTF-8 bodies.
inline constexpr const char* reservedChatFields[] = {"model", "messages", "stream", "tools", "api_key"};
std::string chatRequest(const std::vector<Message>& messages, const std::string& model,
                        const std::string& prompt, bool stream, const std::string& toolsJson,
                        const std::string& extraBodyJson = "{}");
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
    std::string buffer, text;
};
std::string synthesize(const std::string& text, const std::string& model, const std::string& voice, bool pcm);
std::string realtime(const std::string& model, const std::string& language, bool serverVad);
} // namespace interaction::openai
