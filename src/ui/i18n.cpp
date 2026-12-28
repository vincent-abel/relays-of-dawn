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
constexpr std::array<TranslationEntry, 121> kTranslations = {{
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
    {"menu.account", "Account", "Compte"},
    {"menu.no_account", "none", "aucun"},
    {"menu.trust_server", "Trust the new key of this server", "Accepter la nouvelle cle du serveur"},
    {"menu.login", "Login", "Identifiant"},
    {"menu.password", "Password", "Mot de passe"},
    {"menu.password_again", "Again (new account)", "Encore (nouveau compte)"},
    {"menu.new_password", "New password", "Nouveau mot de passe"},
    {"menu.new_password_again", "New password again", "Nouveau, encore une fois"},
    {"menu.sign_in", "Sign in", "Se connecter au compte"},
    {"menu.create_account", "Create an account", "Creer un compte"},
    {"menu.change_password", "Change the password", "Changer le mot de passe"},
    {"menu.sign_out", "Sign out", "Se deconnecter du compte"},
    {"title.account", "ACCOUNT", "COMPTE"},
    {"account.why", "With an account, your pilot can be found again from any machine    Esc: back",
     "Avec un compte, votre pilote se retrouve depuis n'importe quelle machine    Esc: retour"},
    {"account.signed_in", "This pilot has an account on this server    Esc: back",
     "Ce pilote a un compte sur ce serveur    Esc: retour"},
    {"account.offline", "Connect to a server first    Esc: back", "Connectez-vous d'abord a un serveur    Esc: retour"},
    {"account.bad_login", "A login has 3 to 24 letters without accents, digits, - or _",
     "Un identifiant a 3 a 24 lettres sans accent, chiffres, - ou _"},
    {"account.short_password", "A password has at least 8 characters", "Un mot de passe a au moins 8 caracteres"},
    {"account.not_the_same", "The two passwords are not the same", "Les deux mots de passe sont differents"},
    {"account.wrong", "Wrong login or password",
     "Identifiant ou mot de passe incorrect"},
    {"account.taken", "This login is taken",
     "Cet identifiant est deja pris"},
    {"account.wait", "Too many tries, or the server is busy: wait a few minutes",
     "Trop d'essais, ou serveur occupe : attendez quelques minutes"},
    {"account.unfit", "This login or password cannot be used. A password cannot be the login",
     "Identifiant ou mot de passe refuse. Le mot de passe ne peut pas etre l'identifiant"},
    {"account.sure", "Choose it again to sign out: you will need the password to come back",
     "Validez encore pour quitter le compte : il faudra le mot de passe pour revenir"},
    {"account.unverified", "No account here: the game could not check the key of this server",
     "Pas de compte ici : le jeu n'a pas pu verifier la cle du serveur"},
    {"account.asking", "Asking the server...", "Demande au serveur..."},
    {"account.created", "Account created: sign in with it on your other machines",
     "Compte cree : utilisez-le sur vos autres machines"},
    {"account.changed", "Password changed: your other machines have to sign in again",
     "Mot de passe change : reconnectez vos autres machines"},
    {"account.in", "Signed in", "Connecte au compte"},
    {"account.out", "Signed out: this machine is now a new pilot", "Compte quitte : cette machine est un nouveau pilote"},
    {"account.would_lose", "The pilot playing now has no account and would be lost for good. Sign in again to go on",
     "Le pilote actuel n'a pas de compte et serait perdu pour de bon. Validez encore pour continuer"},
    {"account.server_changed", "This server is not the one you knew: its key has changed. See the Multiplayer page",
     "Ce serveur n'est plus celui que vous connaissiez : sa cle a change. Voir la page Multijoueur"},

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
