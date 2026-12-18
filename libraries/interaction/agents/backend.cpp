#include "interaction/session.h"
namespace interaction {
void IAgentBackend::begin(Message m) {
    turnStart = history.size();
    history.push_back(std::move(m));
}
void IAgentBackend::complete(Message m) { history.push_back(std::move(m)); }
bool IAgentBackend::resolve(const std::vector<std::string>& results, std::vector<Frame> pictures) {
    const auto calls = history.back().calls;
    if (calls.size() != results.size())
        return false;
    for (size_t i = 0; i < calls.size(); ++i)
        history.push_back({"tool", results[i], {}, calls[i].id});
    history.back().attachments = std::move(pictures);
    return true;
}
void IAgentBackend::abandon() { history.resize(turnStart); }
void IAgentBackend::clear() {
    history.clear();
    turnStart = 0;
}

} // namespace interaction
