// Lightweight EN / FR localization system for Relays of Dawn.
// Pure core module (zero OpenGL / GLFW dependencies) so it compiles into wx_core and is testable headless.
// Note: the built-in Chakra Petch vector font (src/render/font_data.h) covers printable ASCII 32..126,
// so all localized strings use clean printable ASCII.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace wx {

enum class Language : uint8_t {
    English = 0,
    French = 1,
};

struct TranslationEntry {
    const char* key;
    const char* en;
    const char* fr;
};

// Active UI language (thread-safe). Defaults to English.
void setLanguage(Language lang);
Language currentLanguage();

// Display name ("English" / "Francais") and settings/CLI code ("en" / "fr").
const char* languageName(Language lang);
const char* languageCode(Language lang);

// Case-insensitive parser accepting "en"/"english" and "fr"/"french"/"francais".
std::optional<Language> parseLanguage(std::string_view s);

// Translates a curated UI key into the active language.
// Unknown keys safely fall back to returning a null-terminated copy of the key itself (never null).
const char* tr(std::string_view key);

// Full curated translation table (for validation and tests).
std::span<const TranslationEntry> allTranslations();

}  // namespace wx
