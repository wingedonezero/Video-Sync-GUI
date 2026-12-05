// The spell checker: enchant, the host's library the Python app uses through
// pyenchant. enchant itself checks nothing; it finds the checkers the
// machine has (hunspell, aspell and others) and their dictionaries, and
// hands a language's dictionary out. So which languages there are, and what
// a dictionary knows, is the machine's.
//
// Port of the calls the Python app makes on pyenchant: enchant.Dict(tag),
// its check, add_to_session and suggest, and enchant.dict_exists(tag).

#ifndef VSG_OCR_SPELL_H
#define VSG_OCR_SPELL_H

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::ocr {

class SpellChecker {
  public:
    // enchant.Dict(language): the dictionary of a language ("en_US"), or
    // null when the machine has none for it.
    static std::unique_ptr<SpellChecker> open(const std::string &language);
    // enchant.dict_exists(language)
    static bool exists(const std::string &language);

    ~SpellChecker();
    SpellChecker(const SpellChecker &) = delete;
    SpellChecker &operator=(const SpellChecker &) = delete;

    // Whether the dictionary knows the word (or it was added for this
    // session). False for an empty word, where pyenchant raises.
    bool check(std::string_view word) const;
    // The word counts as known from now on, for as long as this object lives.
    void add_to_session(std::string_view word);
    // What the checker would write in the word's place, best first.
    std::vector<std::string> suggest(std::string_view word) const;
    // The checker behind the dictionary: "hunspell", "aspell", ...
    const std::string &provider() const { return provider_; }

  private:
    struct Broker;
    SpellChecker() = default;
    std::shared_ptr<Broker> broker_;
    void *dict_ = nullptr; // an EnchantDict
    std::string provider_;
};

} // namespace vsg::ocr

#endif
