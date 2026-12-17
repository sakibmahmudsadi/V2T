// Text post-processing rules.
//
// Pure functions, no OS calls: the same code runs in the controller and the
// worker, and it is what the Linux port will reuse unchanged.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace pt {

// The filler list this app ships with: Handy's universal set plus its
// English set. The model is English-only, so no language gating is applied.
std::vector<std::string> default_filler_words();

// Removes whole-word filler tokens (case-insensitive). A trailing comma or
// period that belongs to the removed token goes with it. Other punctuation
// and the original word order are preserved.
std::string remove_filler_words(const std::string& text,
                                const std::vector<std::string>& fillers);

// Collapses runs of whitespace into single spaces and trims the ends.
std::string tidy_whitespace(const std::string& text);

// One user word fix: when the model writes `heard`, type `typed` instead.
using WordFix = std::pair<std::string, std::string>;

// Applies the word fixes: whole words or phrases, case-insensitive; the
// longest match wins where two overlap. `typed` may be empty (drop the word).
std::string apply_word_fixes(const std::string& text, const std::vector<WordFix>& fixes);

// Ends the take's last sentence when the model left it without punctuation
// (it usually punctuates every sentence but the last). A sentence that reads
// as a question gets "?" when `questions` is on; any other gets "." when
// `full_stop` is on. Text that already ends in . ? ! : ; or ... is unchanged.
//
// A question is a sentence with a part (between commas) that starts, after
// openers like hello / okay / so / and / but, with
//   - why / what / how / where / who / whom / whose / which (not "what a ..."),
//     or when followed by a helping verb ("when is", "when do"), or
//   - a helping verb (is, can, should, does, ...) followed by its subject:
//     "can you", "should we", "does it", "is there", "is the ..."
//     (so "Do one thing ..." stays a statement).
std::string punctuate_ending(const std::string& text, bool questions, bool full_stop);

// True when `sentence` starts the way punctuate_ending() treats as a question.
bool looks_like_question(const std::string& sentence);

// Appends a single trailing space unless the text is empty or already ends
// with whitespace.
std::string append_trailing_space(const std::string& text);

}  // namespace pt
