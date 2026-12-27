#include "ui/i18n.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <mutex>
#include <set>
#include <string>

namespace wx {

namespace {

std::atomic<uint8_t> gLanguage{static_cast<uint8_t>(Language::English)};

// Curated EN / FR UI string table (printable ASCII 32..126 to match src/render/font_data.h).
constexpr std::array<TranslationEntry, 89> kTranslations = {{
    // Title Menu & Pause Menu
    {"menu.play", "Play", "Jouer"},
    {"menu.continue", "Continue", "Continuer"},
    {"menu.find_earth", "Find Earth (Lost)", "Trouver la Terre (Perdue)"},
    {"menu.new_universe", "New Universe", "Nouvel Univers"},
    {"menu.new_galaxy", "New galaxy from a seed", "Nouvelle galaxie (graine)"},
    {"menu.multiplayer", "Multiplayer", "Multijoueur"},
    {"menu.bookmarks", "Bookmarks", "Signets"},
    {"menu.tutorial", "Tutorial", "Tutoriel"},
    {"menu.settings", "Settings", "Parametres"},
    {"menu.audio", "Audio", "Audio"},
    {"menu.controls", "Controls", "Controles"},
    {"menu.key_bindings", "Key bindings", "Raccourcis clavier"},
    {"menu.language", "Language", "Langue"},
    {"menu.resume", "Resume", "Reprendre"},
    {"menu.save", "Save", "Sauvegarder"},
    {"menu.save_position", "Save the position", "Sauvegarder la position"},
    {"menu.load_position", "Load the position", "Charger la position"},
    {"menu.load_saved", "Load the saved position", "Charger la sauvegarde"},
    {"menu.quit", "Quit", "Quitter"},
    {"menu.ship_design", "Ship Design", "Modele de vaisseau"},
    {"menu.ship", "Ship", "Vaisseau"},
    {"menu.ship_livery", "Ship Livery", "Livree du vaisseau"},
    {"menu.livery", "Livery", "Livree"},
    {"menu.outpost_style", "Outpost Style", "Style d'avant-poste"},
    {"menu.back", "Back", "Retour"},
    {"menu.connect", "Connect", "Connexion"},
    {"menu.reconnect", "Reconnect", "Reconnexion"},
    {"menu.disconnect", "Disconnect", "Deconnexion"},
    {"menu.server_addr", "Server (address:port)", "Serveur (adresse:port)"},
    {"menu.your_name", "Your name", "Votre nom"},
    {"menu.master_volume", "Master volume", "Volume general"},
    {"menu.music", "Music", "Musique"},
    {"menu.effects", "Effects", "Effets"},
    {"menu.onboard_radio", "Onboard radio", "Radio de bord"},
    {"menu.radio_auto", "Automatic", "Automatique"},
    {"menu.radio_off", "Off", "Arret"},
    {"menu.restore_keys", "Restore the default keys", "Reinitialiser les touches"},
    {"menu.press_key", "press a key...", "appuyez sur une touche..."},
    {"menu.bookmark_here", "Bookmark this place", "Marquer ce lieu"},
    {"menu.leave_tutorial", "Leave the tutorial", "Quitter le tutoriel"},
    {"menu.the_guide", "The guide", "Le guide"},
    {"menu.next_page", "Next page", "Page suivante"},
    {"menu.prev_page", "Previous page", "Page precedente"},
    {"menu.seed", "Seed", "Graine"},
    {"menu.random_seed", "Pick a seed at random", "Graine aleatoire"},
    {"menu.start_galaxy", "Start in this galaxy", "Demarrer cette galaxie"},

    // Menu Page Titles
    {"title.paused", "RELAYS OF DAWN  -  PAUSED", "RELAYS OF DAWN  -  PAUSE"},
    {"title.audio", "AUDIO", "AUDIO"},
    {"title.keys", "KEY BINDINGS", "RACCOURCIS CLAVIER"},
    {"title.new_galaxy", "NEW GALAXY", "NOUVELLE GALAXIE"},
    {"title.multiplayer", "MULTIPLAYER", "MULTIJOUEUR"},
    {"title.tutorial", "TUTORIAL", "TUTORIEL"},
    {"title.bookmarks", "BOOKMARKS", "SIGNETS"},
    {"title.guide", "THE GUIDE", "LE GUIDE"},

    // Galactic Directory tabs & headers
    {"dir.tab.all", "All", "Tous"},
    {"dir.tab.active_relays", "Active Relays", "Relais actifs"},
    {"dir.tab.dormant", "Dormant", "En veille"},
    {"dir.tab.outposts", "Outposts", "Avant-postes"},
    {"dir.tab.discoverers", "Discoverers", "Decouvreurs"},
    {"dir.tab.online", "Online", "En ligne"},
    {"dir.tab.codex", "Codex", "Codex"},
    {"dir.codex_header", "EXPLORER'S CODEX", "CODEX D'EXPLORATEUR"},
    {"dir.personal_records", "PERSONAL GALACTIC RECORDS", "RECORDS GALACTIQUES"},
    {"dir.systems_visited", "Systems Visited", "Systemes visites"},
    {"dir.planets_landed", "Planets Landed", "Planetes visitees"},
    {"dir.total_distance", "Total Distance", "Distance totale"},

    // Contracts / Market / Upgrades / Crafting tabs & headers
    {"market.tab.contracts", "Contracts", "Contrats"},
    {"market.tab.contracts_upgrades", "Contracts & Upgrades", "Contrats & Ameliorations"},
    {"market.tab.market", "Market", "Marche"},
    {"market.tab.trade_market", "Trade Market", "Marche commercial"},
    {"market.tab.upgrades", "Upgrades", "Ameliorations"},
    {"market.tab.crafting", "Crafting", "Artisanat"},
    {"market.header.contracts", "Courier Contracts & Ship Systems", "Contrats & Systemes du vaisseau"},
    {"market.header.crafting", "Field Fabricator & Blueprint Crafting", "Fabricateur & Plans d'artisanat"},
    {"market.header.trade", "Galactic Commodities Market", "Marche galactique des ressources"},
    {"market.header.trade_online", "Galactic Commodities Market   [ONLINE SHARED MARKET]", "Marche galactique   [MARCHE PARTAGE EN LIGNE]"},
    {"market.ship_telemetry", "SHIP TELEMETRY", "TELEMETRIE VAISSEAU"},
    {"market.active_contract_none", "Active Contract: None", "Contrat actif : Aucun"},
    {"market.rare_pouch", "Rare Resource Pouch:", "Poche de ressources rares :"},
    {"market.craftable_blueprints", "Craftable Blueprints:", "Plans fabricables :"},

    // Key HUD labels
    {"hud.fuel", "FUEL", "CARBURANT"},
    {"hud.cargo", "CARGO", "SOUTE"},
    {"hud.credits", "CREDITS", "CREDITS"},
    {"hud.weather", "WEATHER", "METEO"},
    {"hud.suit_shield", "SUIT SHIELD", "BOUCLIER"},
    {"hud.sheltered", "SHELTERED", "A L'ABRI"},
    {"hud.nav_route", "NAV ROUTE", "ROUTE NAV"},
    {"hud.outpost_ops", "OUTPOST OPS", "OPS AVANT-POSTE"},
    {"hud.galactic_event", "GALACTIC EVENT", "EVENEMENT GALACTIQUE"},
}};

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

const char* internUnknownKey(std::string_view key) {
    if (key.empty()) return "";
    static std::mutex mu;
    static std::set<std::string, std::less<>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(key);
    if (it != cache.end()) return it->c_str();
    auto [inserted, _] = cache.emplace(key);
    return inserted->c_str();
}

}  // namespace

void setLanguage(Language lang) {
    gLanguage.store(static_cast<uint8_t>(lang), std::memory_order_relaxed);
}

Language currentLanguage() {
    const uint8_t raw = gLanguage.load(std::memory_order_relaxed);
    return raw == static_cast<uint8_t>(Language::French) ? Language::French : Language::English;
}

const char* languageName(Language lang) {
    return lang == Language::French ? "Francais" : "English";
}

const char* languageCode(Language lang) {
    return lang == Language::French ? "fr" : "en";
}

std::optional<Language> parseLanguage(std::string_view s) {
    const std::string low = toLowerAscii(s);
    if (low == "en" || low == "english") return Language::English;
    if (low == "fr" || low == "french" || low == "francais") return Language::French;
    return std::nullopt;
}

const char* tr(std::string_view key) {
    const Language lang = currentLanguage();
    for (const TranslationEntry& entry : kTranslations) {
        if (key == entry.key) {
            return lang == Language::French ? entry.fr : entry.en;
        }
    }
    return internUnknownKey(key);
}

std::span<const TranslationEntry> allTranslations() {
    return kTranslations;
}

}  // namespace wx
