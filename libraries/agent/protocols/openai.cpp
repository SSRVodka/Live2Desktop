#include "agent/openai.h"
#include <nlohmann/json.hpp>
#include <stdexcept>
namespace agent::openai {
using Json = nlohmann::json;
namespace {
std::string base64(const std::string& input) {
    constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((input.size() + 2) / 3 * 4);
    unsigned bits = 0, count = 0;
    for (unsigned char c : input) {
        bits = (bits << 8) | c;
        count += 8;
        while (count >= 6) {
            count -= 6;
            out += digits[(bits >> count) & 63];
        }
    }
    if (count)
        out += digits[(bits << (6 - count)) & 63];
    while (out.size() % 4)
        out += '=';
    return out;
}
Json encode(const Message& m) {
    Json j = {{"role", m.role}, {"content", m.text}};
    if (!m.toolId.empty())
        j["tool_call_id"] = m.toolId;
    for (const auto& call : m.calls)
        j["tool_calls"].push_back({{"type", "function"},
                                   {"id", call.id},
                                   {"function", {{"name", call.name}, {"arguments", call.arguments}}}});
    if (m.role == "user" && !m.attachments.empty()) {
        auto& parts = j["content"];
        parts = Json::array();
        if (!m.text.empty())
            parts.push_back({{"type", "text"}, {"text", m.text}});
        for (auto& part : m.attachments) {
            if (part.kind != Modality::Image)
                throw std::invalid_argument("Unsupported attachment");
            auto url = "data:" + part.format + ";base64," + base64(part.bytes);
            parts.push_back({{"type", "image_url"}, {"image_url", {{"url", std::move(url)}}}});
        }
    }
    return j;
}
} // namespace
std::string chatRequest(const std::vector<Message>& messages, const std::string& model,
                        const std::string& prompt, bool stream, const std::string& toolsJson,
                        const std::string& extraBodyJson,
                        const std::map<uint64_t, std::string>& continuation) {
    auto j = Json::parse(extraBodyJson);
    if (!j.is_object())
        throw std::invalid_argument("Expected a JSON object for extra_body");
    for (auto key : reservedChatFields)
        if (j.contains(key))
            throw std::invalid_argument("Reserved field in extra_body");
    Json list = Json::array();
    if (!prompt.empty())
        list.push_back({{"role", "system"}, {"content", prompt}});
    // Tool responses have to stay adjacent to the calling assistant message.
    // Attach each image to its call ID immediately after that batch.
    Json images = Json::array();
    auto flushImages = [&] {
        if (images.empty())
            return;
        list.push_back({{"role", "user"}, {"content", std::move(images)}});
        images = Json::array();
    };
    for (const auto& message : messages) {
        if (message.role != "tool")
            flushImages();
        else if (!message.attachments.empty()) {
            auto media =
                encode({"user", "Images from tool call " + message.toolId, {}, {}, message.attachments});
            for (auto& part : media.at("content"))
                images.push_back(std::move(part));
        }
        auto row = encode(message);
        if (!toolsJson.empty() && message.role == "assistant") {
            auto it = continuation.find(message.id);
            if (it != continuation.end() && !it->second.empty())
                row["reasoning_content"] = it->second;
        }
        list.push_back(std::move(row));
    }
    flushImages();
    j["model"] = model;
    j["messages"] = std::move(list);
    if (stream)
        j["stream"] = true;
    if (!toolsJson.empty())
        j["tools"] = Json::parse(toolsJson);
    return j.dump();
}
void ChatResponse::parse(std::string_view line) {
    auto obj = Json::parse(line);
    if (obj.contains("error"))
        throw std::invalid_argument("Chat request failed");
    if (obj.contains("usage") && obj["choices"].empty())
        return;
    auto& choice = obj.at("choices").at(0);
    auto& item = choice.at(stream ? "delta" : "message");
    if (item["reasoning_content"].is_string())
        reasoning += item.at("reasoning_content").get<std::string>();
    if (item["content"].is_string()) {
        auto value = item["content"].get<std::string>();
        if (stream) {
            if (!value.empty())
                session.chunk(operation, std::move(value), allowSpeech);
        } else
            text = std::move(value);
    }
    unsigned position = 0;
    for (auto& entry : item["tool_calls"]) {
        if (entry.value("type", "function") != "function")
            throw std::invalid_argument("Unknown tool type");
        auto& call = calls[entry.value("index", position++)];
        auto& fn = entry.at("function");
        call.id += entry.value("id", fn.value("id", ""));
        call.name += fn.value("name", "");
        auto& args = fn[fn.contains("arguments") ? "arguments" : "args"];
        if (args.is_string())
            call.arguments += args.get<std::string>();
        else if (args.is_object())
            call.arguments += args.dump();
        else if (!args.is_null())
            throw std::invalid_argument("Invalid tool arguments");
    }
}
void ChatResponse::feed(std::string_view bytes, bool final) {
    if (failed)
        return;
    try {
        received += bytes.size();
        if (received > 16 * 1024 * 1024)
            throw std::length_error("Response too large");
        buffer += bytes;
        if (buffer.size() > 8 * 1024 * 1024)
            throw std::length_error("Response too large");
        if (stream) {
            size_t start = 0;
            while (start < buffer.size()) {
                auto end = buffer.find('\n', start);
                if (end == buffer.npos && !final)
                    break;
                if (end == buffer.npos)
                    end = buffer.size();
                std::string_view line(buffer.data() + start, end - start);
                if (line.substr(0, 5) == "data:") {
                    line.remove_prefix(5);
                    while (!line.empty() && line.front() == ' ')
                        line.remove_prefix(1);
                    if (!line.empty() && line.back() == '\r')
                        line.remove_suffix(1);
                    if (!line.empty() && line != "[DONE]")
                        parse(line);
                }
                start = end + 1;
            }
            buffer.erase(0, start);
        } else if (final)
            parse(buffer);
        if (!final)
            return;
        std::vector<ToolCall> batch;
        for (auto& [index, call] : calls) {
            if (call.name.empty())
                throw std::invalid_argument("Unnamed tool");
            if (call.id.empty())
                call.id = std::to_string(operation) + "-" + std::to_string(index);
            if (call.arguments.empty())
                call.arguments = "{}";
            batch.push_back(std::move(call));
        }
        session.setReasoning(operation, std::move(reasoning));
        session.reply(operation, std::move(text), std::move(batch));
    } catch (const std::exception&) {
        failed = true;
        session.fail(operation, "Invalid chat response");
    }
}
std::string synthesize(const std::string& text, const std::string& model, const std::string& voice,
                       bool pcm) {
    return Json{{"input", text}, {"model", model}, {"voice", voice}, {"response_format", pcm ? "pcm" : "wav"}}
        .dump();
}
std::string realtime(const std::string& model, const std::string& language, bool serverVad) {
    Json input = {{"format", {{"type", "audio/pcm"}, {"rate", 24000}}},
                  {"transcription", {{"model", model}}},
                  {"turn_detection", nullptr}};
    if (!language.empty())
        input["transcription"]["language"] = language;
    if (serverVad)
        input["turn_detection"] = {{"type", "server_vad"}};
    Json config = {{"type", "transcription"}, {"audio", {{"input", std::move(input)}}}};
    return Json{{"type", "session.update"}, {"session", std::move(config)}}.dump();
}
} // namespace agent::openai
