// Unit tests for EN / FR localization (src/ui/i18n.h), settings persistence, and live menu toggle.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <string_view>

#include "core/paths.h"
#include "game/menu.h"
#include "game/settings.h"
#include "test_dirs.h"
#include "ui/i18n.h"

using namespace wx;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

namespace {

bool isPrintableAscii(const char* s) {
    if (!s) return false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != '\0'; ++p) {
        if (*p < 32 || *p > 126) return false;
    }
    return true;
}

void testLanguageStateAndNames() {
    CHECK(currentLanguage() == Language::English);
    CHECK(std::string(languageName(Language::English)) == "English");
    CHECK(std::string(languageName(Language::French)) == "Francais");
    CHECK(std::string(languageCode(Language::English)) == "en");
    CHECK(std::string(languageCode(Language::French)) == "fr");
    CHECK(isPrintableAscii(languageName(Language::English)));
    CHECK(isPrintableAscii(languageName(Language::French)));

    setLanguage(Language::French);
    CHECK(currentLanguage() == Language::French);
    setLanguage(Language::English);
    CHECK(currentLanguage() == Language::English);
}

void testParseLanguage() {
    CHECK(parseLanguage("en") == Language::English);
    CHECK(parseLanguage("EN") == Language::English);
    CHECK(parseLanguage("english") == Language::English);
    CHECK(parseLanguage("English") == Language::English);

    CHECK(parseLanguage("fr") == Language::French);
    CHECK(parseLanguage("FR") == Language::French);
    CHECK(parseLanguage("french") == Language::French);
    CHECK(parseLanguage("French") == Language::French);
    CHECK(parseLanguage("francais") == Language::French);
    CHECK(parseLanguage("Francais") == Language::French);

    CHECK(!parseLanguage("").has_value());
    CHECK(!parseLanguage("de").has_value());
    CHECK(!parseLanguage("spanish").has_value());
    CHECK(!parseLanguage("en-US").has_value());
}

void testCuratedTableAndTr() {
    const auto table = allTranslations();
    CHECK(table.size() >= 60);

    std::set<std::string> seenKeys;
    for (const TranslationEntry& e : table) {
        CHECK(e.key != nullptr && e.key[0] != '\0');
        CHECK(e.en != nullptr && e.en[0] != '\0');
        CHECK(e.fr != nullptr && e.fr[0] != '\0');
        CHECK(isPrintableAscii(e.en));
        CHECK(isPrintableAscii(e.fr));
        CHECK(seenKeys.insert(e.key).second);

        setLanguage(Language::English);
        CHECK(std::string(tr(e.key)) == e.en);
        setLanguage(Language::French);
        CHECK(std::string(tr(e.key)) == e.fr);
    }

    // Spot-check key UI areas
    setLanguage(Language::English);
    CHECK(std::string(tr("menu.play")) == "Play");
    CHECK(std::string(tr("dir.tab.active_relays")) == "Active Relays");
    CHECK(std::string(tr("market.tab.crafting")) == "Crafting");
    CHECK(std::string(tr("hud.fuel")) == "FUEL");

    setLanguage(Language::French);
    CHECK(std::string(tr("menu.play")) == "Jouer");
    CHECK(std::string(tr("dir.tab.active_relays")) == "Relais actifs");
    CHECK(std::string(tr("market.tab.crafting")) == "Artisanat");
    CHECK(std::string(tr("hud.fuel")) == "CARBURANT");

    setLanguage(Language::English);
}

void testUnknownKeyFallback() {
    const char* unknown = tr("unregistered.custom.key");
    CHECK(unknown != nullptr && std::string(unknown) == "unregistered.custom.key");

    // Non-null-terminated substring view must still return a safely null-terminated C string.
    const std::string backing = "prefix_missing.key_suffix";
    const std::string_view sub(backing.data() + 7, 11);
    const char* subRes = tr(sub);
    CHECK(subRes != nullptr && std::string(subRes) == "missing.key");

    const char* emptyRes = tr("");
    CHECK(emptyRes != nullptr && emptyRes[0] == '\0');
}

void testSettingsRoundTrip() {
    const std::filesystem::path dir = testDirectory("relays-of-dawn-test-i18n");
    std::filesystem::remove_all(dir);
    const std::string path = utf8Path(dir / "settings.txt");
    std::string error;

    // Default is English
    Settings d;
    CHECK(d.language == Language::English);

    // Round-trip French
    Settings out;
    out.language = Language::French;
    CHECK(writeSettings(path, out, error));
    Settings back;
    CHECK(readSettings(path, back, error));
    CHECK(back.language == Language::French);

    // Round-trip English
    out.language = Language::English;
    CHECK(writeSettings(path, out, error));
    back.language = Language::French;
    CHECK(readSettings(path, back, error));
    CHECK(back.language == Language::English);

    // Backwards compatibility: old settings file without `language` line keeps default English
    std::ofstream(fsPath(path), std::ios::trunc) << "relays-of-dawn settings 2\nvolume_master 0.8\n";
    Settings legacy;
    CHECK(readSettings(path, legacy, error));
    CHECK(legacy.language == Language::English);

    // Unknown language value leaves existing setting untouched
    std::ofstream(fsPath(path), std::ios::trunc) << "relays-of-dawn settings 2\nlanguage klingon\n";
    Settings preserved;
    preserved.language = Language::French;
    CHECK(readSettings(path, preserved, error));
    CHECK(preserved.language == Language::French);

    // Live toggle in Menu persists and translates rows immediately
    setLanguage(Language::English);
    Settings ms;
    Menu menu(ms);
    menu.keepSettingsIn(path);
    MenuSituation title;
    menu.open(MenuPage::Main, title);

    // Find the Language row and activate it
    const auto enRows = menu.rows(title);
    int langIdx = -1;
    for (int i = 0; i < int(enRows.size()); ++i) {
        if (enRows[size_t(i)].label == "Language") {
            langIdx = i;
            break;
        }
    }
    CHECK(langIdx >= 0);
    if (langIdx >= 0) {
        CHECK(enRows[size_t(langIdx)].value == "English");
        menu.click(langIdx, 0.0, title);
        CHECK(currentLanguage() == Language::French);
        CHECK(ms.language == Language::French);
        const auto frRows = menu.rows(title);
        CHECK(frRows[0].label == "Jouer");
        CHECK(frRows[size_t(langIdx)].label == "Langue");
        CHECK(frRows[size_t(langIdx)].value == "Francais");

        Settings persisted;
        CHECK(readSettings(path, persisted, error) && persisted.language == Language::French);

        // Toggle back to English
        menu.click(langIdx, 0.0, title);
        CHECK(currentLanguage() == Language::English);
        CHECK(ms.language == Language::English);
        CHECK(menu.rows(title)[0].label == "Play");
    }

    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    testLanguageStateAndNames();
    testParseLanguage();
    testCuratedTableAndTr();
    testUnknownKeyFallback();
    testSettingsRoundTrip();
    setLanguage(Language::English);
    if (failures == 0) std::printf("i18n: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
