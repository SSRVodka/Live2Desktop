#include "core/runtime.h"
#include "agent/openai.h"
#include <curl/curl.h>
namespace agent {
namespace {
class Transfer final : public Http {
    Session& session;
    Operation id;
    openai::ChatResponse response;
    CURLM* multi = curl_multi_init();
    CURL* easy = curl_easy_init();
    curl_slist* headers = nullptr;
    std::string body;
    Clock::time_point next = Clock::now() + std::chrono::milliseconds(650);
    bool done = false;
    static size_t write(char* bytes, size_t size, size_t count, void* user) {
        auto& t = *static_cast<Transfer*>(user);
        long code = 0;
        curl_easy_getinfo(t.easy, CURLINFO_RESPONSE_CODE, &code);
        try {
            if (code == 200)
                t.response.feed({bytes, size * count}, false);
        } catch (...) {
            return 0;
        }
        return size * count;
    }

  public:
    Transfer(Session& s, Operation op, const LLMConfig& opts, std::string data, bool tools)
        : session(s), id(op), response(s, id, opts.stream, tools), body(std::move(data)) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        if (opts.stream)
            headers = curl_slist_append(headers, "Accept: text/event-stream");
        if (!opts.api_key.empty())
            headers = curl_slist_append(headers, ("Authorization: Bearer " + opts.api_key).c_str());
        curl_easy_setopt(easy, CURLOPT_URL, opts.endpoint.c_str());
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, long(opts.timeoutMs));
        curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &write);
        curl_easy_setopt(easy, CURLOPT_WRITEDATA, this);
        curl_multi_add_handle(multi, easy);
    }
    ~Transfer() override {
        curl_multi_remove_handle(multi, easy);
        curl_easy_cleanup(easy);
        curl_multi_cleanup(multi);
        curl_slist_free_all(headers);
    }
    void poll() override {
        if (done)
            return;
        int active = 0;
        auto result = curl_multi_perform(multi, &active);
        if (active && result == CURLM_OK) {
            if (Clock::now() >= next) {
                session.flushPhrase(id);
                next = Clock::now() + std::chrono::milliseconds(650);
            }
            return;
        }
        done = true;
        long code = 0;
        curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &code);
        int remaining;
        auto* msg = curl_multi_info_read(multi, &remaining);
        if (!msg || msg->data.result != CURLE_OK || code != 200)
            session.fail(id, msg && msg->data.result == CURLE_OPERATION_TIMEDOUT ? "Request timed out"
                                                                                 : "Chat request failed");
        else
            response.feed({}, true);
    }
};
} // namespace
std::unique_ptr<Http> Http::start(Session& s, Operation id, const LLMConfig& opt, std::string data,
                                  bool tools) {
    return std::make_unique<Transfer>(s, id, opt, std::move(data), tools);
}
} // namespace agent
