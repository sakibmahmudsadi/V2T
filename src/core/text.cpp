#include "core/text.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace pt {
namespace {

bool is_word_char(char c) {
  unsigned char u = static_cast<unsigned char>(c);
  return std::isalnum(u) != 0 || c == '_';
}

char lower(char c) {
  unsigned char u = static_cast<unsigned char>(c);
  if (u < 128) return static_cast<char>(std::tolower(u));
  return c;
}

// Case-insensitive comparison of text[pos, pos+len) with an ASCII needle.
bool region_iequals(const std::string& text, size_t pos, const std::string& needle) {
  if (pos + needle.size() > text.size()) return false;
  for (size_t i = 0; i < needle.size(); ++i) {
    if (lower(text[pos + i]) != lower(needle[i])) return false;
  }
  return true;
}

bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

bool in_list(const std::string& word, const char* const* list) {
  for (; *list != nullptr; ++list) {
    if (word == *list) return true;
  }
  return false;
}

// The first `count` words of `sentence`, lower-cased, without the quotes or
// brackets around them.
std::vector<std::string> first_words(const std::string& sentence, size_t count) {
  std::vector<std::string> words;
  std::string word;
  for (size_t i = 0; i <= sentence.size() && words.size() < count; ++i) {
    const char c = i < sentence.size() ? sentence[i] : ' ';
    if (is_word_char(c) || c == '\'') {
      word.push_back(lower(c));
    } else if (is_space(c) || c == ',' || c == ';' || c == ':') {
      if (!word.empty()) words.push_back(word);
      word.clear();
    }
    // Anything else (quotes, brackets) is skipped.
  }
  return words;
}

// Question words. "when" is not here: "When I get home, ..." is not a question.
const char* const kQuestionWords[] = {
    "why",   "what",  "how",   "where", "who",    "whom",    "whose",   "which",
    "why's", "what's", "how's", "where's", "who's", nullptr};

// Helping verbs that open a yes/no question.
const char* const kHelpingVerbs[] = {
    "is",     "are",    "was",     "were",    "am",      "can",      "could",
    "would",  "should", "shall",   "will",    "may",     "might",    "must",
    "do",     "does",   "did",     "have",    "has",     "had",      "isn't",
    "aren't", "wasn't", "weren't", "can't",   "couldn't", "wouldn't", "shouldn't",
    "won't",  "don't",  "doesn't", "didn't",  "haven't", "hasn't",   "hadn't",
    nullptr};

// Who the question is about, right after the helping verb.
const char* const kSubjects[] = {
    "i",       "you",      "we",       "they",      "he",        "she",       "it",
    "there",   "this",     "that",     "these",     "those",     "anyone",    "anybody",
    "someone", "somebody", "everyone", "everybody", "anything",  "something", "everything",
    "u",       "y'all",    nullptr};

// "Is the build ready", "Can my app ..." — but not "Do the dishes": articles
// and possessives count as a subject only after be-verbs and modals.
const char* const kDeterminers[] = {"the", "a", "an", "my", "your", "our", "their",
                                    "his", "her", "its", nullptr};
const char* const kDoHave[] = {"do", "does", "did", "don't", "doesn't", "didn't",
                               "have", "has", "had", "haven't", "hasn't", "hadn't", nullptr};

}  // namespace

namespace {

// Words people start a sentence with before the actual question:
// "Hello, what is my name", "Okay so can you check it".
const char* const kOpeners[] = {
    "hello", "hi",     "hey",     "okay",     "ok",       "so",     "and",   "but",
    "well",  "also",   "then",    "now",      "please",   "yeah",   "yes",   "no",
    "oh",    "right",  "alright", "sorry",    "actually", "anyway", "look",  "listen",
    "guys",  "bro",    "sir",     "dear",     "wait",     "hmm",    "or",    "plus",
    nullptr};

// Is one clause (no commas in it) a question? Skips the openers first.
bool clause_is_question(const std::string& clause) {
  const std::vector<std::string> all = first_words(clause, 8);
  size_t i = 0;
  while (i < all.size() && in_list(all[i], kOpeners)) ++i;
  if (i >= all.size()) return false;
  const std::string& first = all[i];
  const std::string second = i + 1 < all.size() ? all[i + 1] : std::string();

  if (in_list(first, kQuestionWords)) {
    // "What a day" is an exclamation.
    return !(first == "what" && (second == "a" || second == "an"));
  }
  if (first == "when") return in_list(second, kHelpingVerbs);
  if (in_list(first, kHelpingVerbs)) {
    if (in_list(second, kSubjects)) return true;
    return !in_list(first, kDoHave) && in_list(second, kDeterminers);
  }
  return false;
}

}  // namespace

bool looks_like_question(const std::string& sentence) {
  // Any clause can carry the question: "Hello, what is my name",
  // "I read the draft, can you check it".
  size_t start = 0;
  for (size_t i = 0; i <= sentence.size(); ++i) {
    if (i == sentence.size() || sentence[i] == ',' || sentence[i] == ';' || sentence[i] == ':') {
      if (clause_is_question(sentence.substr(start, i - start))) return true;
      start = i + 1;
    }
  }
  return false;
}

std::string punctuate_ending(const std::string& text, bool questions, bool full_stop) {
  if (!questions && !full_stop) return text;

  size_t end = text.size();
  while (end > 0 && is_space(text[end - 1])) --end;
  if (end == 0) return text;

  const char last = text[end - 1];
  if (std::strchr(".?!:;", last) != nullptr) return text;
  // UTF-8 ellipsis (U+2026).
  if (end >= 3 && text.compare(end - 3, 3, "\xE2\x80\xA6") == 0) return text;

  // A dangling comma or dash is replaced by the end mark.
  size_t body = end;
  while (body > 0 && (text[body - 1] == ',' || text[body - 1] == '-' || is_space(text[body - 1]))) {
    --body;
  }
  if (body == 0) return text;

  // The last sentence starts after the last ". ", "? " or "! ".
  size_t start = 0;
  for (size_t i = body; i-- > 1;) {
    if (is_space(text[i]) && std::strchr(".?!", text[i - 1]) != nullptr) {
      start = i + 1;
      break;
    }
  }

  const char* mark = nullptr;
  if (questions && looks_like_question(text.substr(start, body - start))) {
    mark = "?";
  } else if (full_stop) {
    mark = ".";
  }
  if (mark == nullptr) return text;
  return text.substr(0, body) + mark + text.substr(end);
}

std::string apply_word_fixes(const std::string& text, const std::vector<WordFix>& fixes) {
  if (text.empty() || fixes.empty()) return text;

  // Longest first, so "google collab" wins over "google".
  std::vector<const WordFix*> order;
  for (const WordFix& fix : fixes) {
    if (!fix.first.empty()) order.push_back(&fix);
  }
  std::stable_sort(order.begin(), order.end(), [](const WordFix* a, const WordFix* b) {
    return a->first.size() > b->first.size();
  });

  std::string out;
  out.reserve(text.size());
  size_t i = 0;
  while (i < text.size()) {
    const WordFix* hit = nullptr;
    if (i == 0 || !is_word_char(text[i - 1])) {
      for (const WordFix* fix : order) {
        const std::string& heard = fix->first;
        if (!region_iequals(text, i, heard)) continue;
        const size_t after = i + heard.size();
        if (after < text.size() && is_word_char(text[after]) && is_word_char(heard.back())) {
          continue;  // "cloud" must not fix the start of "cloudflare"
        }
        hit = fix;
        break;
      }
    }
    if (hit != nullptr) {
      out += hit->second;
      i += hit->first.size();
    } else {
      out.push_back(text[i]);
      ++i;
    }
  }
  return out;
}

std::vector<std::string> default_filler_words() {
  return {
      "uh",  "uhm", "umm", "uhh", "uhhh", "ehh", "ehm",
      "ahm", "hmm", "hm",  "mmm", "um",  "ah",  "eh",
  };
}

std::string remove_filler_words(const std::string& text,
                                const std::vector<std::string>& fillers) {
  if (text.empty() || fillers.empty()) return text;

  std::string out;
  out.reserve(text.size());

  size_t last_copy = 0;
  size_t i = 0;
  while (i < text.size()) {
    bool matched = false;

    for (const std::string& filler : fillers) {
      if (filler.empty()) continue;
      if (i + filler.size() > text.size()) continue;
      if (lower(text[i]) != lower(filler[0])) continue;
      if (!region_iequals(text, i, filler)) continue;

      // Whole-word match only: the characters around the hit must not be
      // word characters.
      const bool left_ok = (i == 0) || !is_word_char(text[i - 1]);
      const size_t end = i + filler.size();
      const bool right_ok = (end >= text.size()) || !is_word_char(text[end]);
      if (!left_ok || !right_ok) continue;

      // The punctuation that belonged to the removed word goes with it,
      // exactly like the `\bword\b[,.]?` rule this replaces.
      size_t skip = end;
      if (skip < text.size() && (text[skip] == ',' || text[skip] == '.')) ++skip;

      out.append(text, last_copy, i - last_copy);
      last_copy = skip;
      i = skip;
      matched = true;
      break;
    }

    if (!matched) ++i;
  }

  out.append(text, last_copy, text.size() - last_copy);
  return out;
}

std::string tidy_whitespace(const std::string& text) {
  std::string out;
  out.reserve(text.size());

  bool pending_space = false;
  for (char c : text) {
    const bool space = (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v');
    if (space) {
      if (!out.empty()) pending_space = true;
      continue;
    }
    if (pending_space) {
      out.push_back(' ');
      pending_space = false;
    }
    out.push_back(c);
  }
  return out;
}

std::string append_trailing_space(const std::string& text) {
  if (text.empty()) return text;
  const char last = text.back();
  if (last == ' ' || last == '\t' || last == '\n' || last == '\r') return text;
  return text + " ";
}

}  // namespace pt
