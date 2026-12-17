// Application configuration.
//
// Read from config.json next to the executable. Every value has a default, so
// a missing file or an unknown key is never fatal.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace pt {

// The longest take the engine was tested with (a 20 min take streamed fine;
// beyond it the engine may refuse the whole take).
constexpr int kMaxTakeSeconds = 1200;

struct Config {
  // Absolute path of the Parakeet GGUF model.
  std::string model_path;

  // Folder holding transcribe.dll and the ggml modules (default: <exe>/engine).
  std::string engine_dir;

  // Compute backend: "cpu" (default) or "vulkan".
  std::string backend = "cpu";

  // Hotkey that toggles dictation. Right Ctrl + Right Alt by default.
  std::vector<std::string> hotkey = {"rctrl", "ralt"};
  std::string cancel_key = "esc";

  // Substring of the capture device name ("" = the system default).
  std::string microphone;

  // The worker exits this many seconds after the last transcription.
  int model_unload_seconds = 60;

  // Longest take, in seconds. At the limit the take stops and is typed (and
  // a notification says why). 20 minutes is the most the engine was tested
  // with, so larger values are lowered to it. ~3.8 MB of RAM per minute while
  // recording, given back after the take.
  int max_buffer_seconds = 1200;

  // Strip filler words from the transcript.
  bool filler_removal = true;
  std::vector<std::string> filler_words;

  // End the last sentence when the model left it bare: "?" for a question
  // (question_marks), "." for anything else (full_stop).
  bool question_marks = true;
  bool full_stop = false;

  // Words the model gets wrong, and what to type instead ("Jimini" ->
  // "Gemini"). Whole words or phrases, case-insensitive. In config.json:
  // "word_fixes": {"Jimini": "Gemini"}.
  std::vector<std::pair<std::string, std::string>> word_fixes;

  // Append a space after the typed text.
  bool append_trailing_space = true;

  // Send Enter after the text.
  bool auto_submit = false;

  // Which screen edge the mic button docks to: "right" or "left".
  std::string mic_button_edge = "right";

  // Log file (relative to the executable folder).
  std::string log_path = "logs/v2t.log";
  std::string log_level = "info";

  // Path of the config file this was loaded from.
  std::string source_path;
};

// Loads the configuration. Missing file -> defaults; malformed file -> defaults
// plus a warning in `err` (never a hard failure).
bool load_config(const std::string& path, Config& config, std::string& err);

// Writes a config file with the current values (used to create the first one).
bool save_config(const std::string& path, const Config& config, std::string& err);

// The functions below change one top-level entry of an existing config file
// and leave every other byte as it was (save_config would rewrite the file and
// lose keys it does not know, such as "microphone"). A missing entry is added.
// The result is parsed before it is written: a file the app could not read
// back is never written.
bool set_config_entry(const std::string& path, const std::string& key,
                      const std::string& json_value, std::string& err);

bool set_config_hotkey(const std::string& path, const std::vector<std::string>& keys,
                       std::string& err);
bool set_config_bool(const std::string& path, const std::string& key, bool value,
                     std::string& err);
bool set_config_word_fixes(const std::string& path,
                           const std::vector<std::pair<std::string, std::string>>& fixes,
                           std::string& err);

}  // namespace pt
