#include "ocr/spell.h"

#include <mutex>

#include <enchant.h>

namespace vsg::ocr {

// enchant's broker: what finds the checkers and hands dictionaries out. One
// for the program, as pyenchant keeps one for the Python app; it lives as
// long as any dictionary of it does.
struct SpellChecker::Broker {
    EnchantBroker *broker = enchant_broker_init();
    ~Broker() {
        if (broker) enchant_broker_free(broker);
    }

    static std::shared_ptr<Broker> shared() {
        static std::mutex guard;
        static std::weak_ptr<Broker> kept;
        const std::lock_guard<std::mutex> lock(guard);
        std::shared_ptr<Broker> broker = kept.lock();
        if (!broker) {
            broker = std::make_shared<Broker>();
            kept = broker;
        }
        return broker;
    }
};

std::unique_ptr<SpellChecker> SpellChecker::open(const std::string &language) {
    std::shared_ptr<Broker> broker = Broker::shared();
    if (!broker->broker) return nullptr;
    EnchantDict *dict = enchant_broker_request_dict(broker->broker, language.c_str());
    if (!dict) return nullptr;
    std::unique_ptr<SpellChecker> checker(new SpellChecker());
    checker->broker_ = std::move(broker);
    checker->dict_ = dict;
    enchant_dict_describe(
        dict,
        [](const char *, const char *provider_name, const char *, const char *, void *user) {
            *static_cast<std::string *>(user) = provider_name ? provider_name : "";
        },
        &checker->provider_);
    return checker;
}

bool SpellChecker::exists(const std::string &language) {
    const std::shared_ptr<Broker> broker = Broker::shared();
    return broker->broker && enchant_broker_dict_exists(broker->broker, language.c_str()) != 0;
}

SpellChecker::~SpellChecker() {
    if (dict_) enchant_broker_free_dict(broker_->broker, static_cast<EnchantDict *>(dict_));
}

bool SpellChecker::check(std::string_view word) const {
    if (word.empty()) return false;
    // 0: known; above: not; below: an error
    return enchant_dict_check(static_cast<EnchantDict *>(dict_), word.data(), static_cast<ssize_t>(word.size())) == 0;
}

void SpellChecker::add_to_session(std::string_view word) {
    if (!word.empty())
        enchant_dict_add_to_session(static_cast<EnchantDict *>(dict_), word.data(), static_cast<ssize_t>(word.size()));
}

std::vector<std::string> SpellChecker::suggest(std::string_view word) const {
    std::vector<std::string> out;
    if (word.empty()) return out;
    size_t count = 0;
    char **list =
        enchant_dict_suggest(static_cast<EnchantDict *>(dict_), word.data(), static_cast<ssize_t>(word.size()), &count);
    if (!list) return out;
    for (size_t i = 0; i < count; i++) out.emplace_back(list[i]);
    enchant_dict_free_string_list(static_cast<EnchantDict *>(dict_), list);
    return out;
}

} // namespace vsg::ocr
