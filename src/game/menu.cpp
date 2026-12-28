// The menu on its own: its pages, the keys and clicks it takes, and the settings it stores.
#include "game/menu.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <random>

#include "audio/synth.h"
#include "core/format.h"
#include "core/math.h"
#include "game/training.h"
#include "ui/i18n.h"

namespace wx {

namespace {

// GLFW key codes used here (GLFW/glfw3.h): digits are their ASCII codes.
constexpr int kSpace = 32, kDigit0 = 48, kDigit9 = 57, kEscape = 256, kEnter = 257, kTab = 258, kBackspace = 259,
              kDelete = 261, kRight = 262, kLeft = 263, kDown = 264, kUp = 265, kKeypad0 = 320, kKeypad9 = 329,
              kKeypadEnter = 335;

// The Audio page: the three volume sliders first, then the radio.
constexpr int kVolumeRows = 3, kRadioRow = 3;

}  // namespace

std::vector<GuidePage> guidePages(const Settings& settings) {
    auto k = [&](Action a) { return keyName(settings.key[int(a)]); };
    const std::string move = k(Action::Forward) + " " + k(Action::Left) + " " + k(Action::Back) + " " + k(Action::Right);
    return {
        {"1. Welcome",
         {"Relays of Dawn is a whole universe to fly through: galaxies, stars, planets,",
          "black holes, and on some worlds a city round a ring gate.",
          "",
          "Play puts you aboard your ship, in your home galaxy. The lessons of the tutorial",
          "have you do all of this yourself, away from your own game.",
          "Esc opens the menu at any time and pauses the game.",
          k(Action::Help) + " shows every control on the screen, " + k(Action::Details) + " the flight details.",
          "These pages show your own keys: change them in Key bindings."}},
        {"2. Flying",
         {move + ": ahead, turn left, back, turn right.   " + k(Action::Up) + " / " + k(Action::Down) + ": up, down.",
          k(Action::RollLeft) + " / " + k(Action::RollRight) + ": roll.   Right mouse button held: steer.   Up / Down arrows: nose.",
          "Mouse wheel: throttle.   " + k(Action::Fast) + ": ten times faster.",
          "The speed follows the distance to the nearest thing: fast in deep space,",
          "a few metres per second near the ground. Nothing goes faster than light.",
          "",
          k(Action::View) + ": chase or cockpit view.   Left button held: look round the ship.",
          k(Action::CameraBack) + ": camera back behind the ship.   " + k(Action::MouseLook) + ": the mouse steers without a button."}},
        {"3. Targets and hyperspace",
         {"Hover a star, planet, nebula or galaxy for its details; click it to target it.",
          k(Action::Jump) + ": jump through hyperspace to the target (straight ahead with no target).",
          k(Action::JumpFurther) + " / " + k(Action::JumpNearer) + ": how far a jump straight ahead goes.",
          k(Action::Abort) + ": abort the jump, or clear the target.",
          "",
          "Fly close to a star to enter its system. There, 0 targets the star",
          "and 1 to 9 its planets: then " + k(Action::Jump) + " takes you there.",
          k(Action::TargetCentre) + ": target the black hole at the centre of the galaxy. Keep your distance."}},
        {"4. Landing and walking",
         {"Rocky, desert, ice, ocean and terran worlds can be landed on.",
          "Fly down slowly; " + k(Action::LevelHorizon) + " levels the ship. It is landed once it rests on flat ground.",
          "",
          "Landed, " + k(Action::Interact) + " leaves the ship. Walk with " + move + ", run with " + k(Action::Fast) + ",",
          "look round with the right mouse button or the arrows.",
          k(Action::CallShip) + " calls the ship to you. Next to it, " + k(Action::Interact) + " boards it again."}},
        {"5. Ring gates",
         {"One world in each region has a ring gate, often inside a city. Few of them are lit.",
          "Once found, planets and stars show their gate address in their info bubble.",
          "A jump to such a world ends above its city; the cyan City marker leads you down.",
          "",
          "Walk to the console in front of the ring and press " + k(Action::Interact) + ".",
          "It lists the gates you have found. Dial an address of seven signs by clicking",
          "the signs or typing their keys. Each lock closes in turn; at the seventh",
          "the gate opens. Wait for the pool to settle, then walk through it.",
          "Esc closes the console."}},
        {"6. Fuel, cores and materials",
         {"A jump takes 1 unit of fuel, and 1 more for every 10 light-years. The tank holds 100.",
          "To fill it: land near a living city, land on an ice world, or skim a gas giant slowly.",
          "With too little left to reach any star, " + k(Action::Jump) + " uses the emergency coil, free but slow:",
          "to the planet or the star you target within 10 light-years, else to the nearest star.",
          "Crossing a lit gate costs nothing.",
          "",
          "Most gates are dormant. Energy cores lie on the worlds of their system: scan it",
          "with the probes, land, and pick them up with " + k(Action::Interact) + ". Set three at the console",
          "and the gate wakes for good. A lit gate reaches any other, a dormant one only receives.",
          "Hold " + k(Action::Interact) + " at a deposit to mine the materials that building takes."}},
        {"7. Claiming land and building",
         {"On foot on solid ground, " + k(Action::ClaimParcel) + " claims a parcel round you, away from the gate.",
          "Inside your parcel, " + k(Action::BuildMode) + " starts building: the wheel, 1 to 0 or " + keyName('-') + " and " + keyName('=') + " choose a piece,",
          keyName('Q') + " and " + keyName('R') + " turn it, " + keyName('M') + " changes its material, " + keyName('Y') + " changes the outpost style.",
          "Left click places the piece, right click removes the one you aim at.",
          "",
          k(Action::Chat) + " opens the chat. Near a planet, type /claim and a name to give it that name.",
          "Each piece takes materials; removing it gives half of them back. Bases are kept."}},
        {"8. Playing together",
         {"Multiplayer, in the menu: type the server's address (host, or host:port)",
          "and your name, then Connect. Disconnect lets you go on alone.",
          "",
          k(Action::Chat) + " opens the chat for the players near you; start a line with /g",
          "to speak to everyone. Other players fly and walk where you see them.",
          "On a server, the first to /claim a planet names it, and parcels",
          "and buildings are kept for everyone."}},
        {"9. Scanning with probes",
         {"Until a world is found, its info bubble shows only what a telescope tells: no code,",
          "no civilization, no gate, no city. Going there, a bookmark or the probes find it.",
          k(Action::DScan) + ": the directional scanner lists the raw signatures round the ship:",
          "within 256 light-years between the stars, the worlds of the system inside one.",
          k(Action::Probes) + " launches a formation of probes round the ship, " + k(Action::ProbeScan) + " scans with it.",
          k(Action::ProbeWider) + " widens their radius, " + k(Action::ProbeTighter) + " tightens it.   " + k(Action::ProbeNext) +
              ": centre on the next signature.   " + k(Action::ProbeFormation) + ": 4 or 8 probes.",
          "Centre, tighten, scan again: red, yellow, amber, then green at 100 %.",
          "A locked world is known and targeted: " + k(Action::Jump) + " jumps there, " + k(Action::NameWorld) + " names it."}},
        {"10. Saving and going further",
         {k(Action::Save) + " saves your position, " + k(Action::Load) + " brings you back to it.",
          "Load the saved position, in the title menu, starts from there.",
          "New galaxy from a seed starts again in another universe: the same seed",
          "always gives the same universe, so you can share one with friends.",
          k(Action::Bookmark) + " bookmarks the system or planet you are at. " + k(Action::BookmarksList) + ", or the BOOKMARKS tab",
          "at the top right, lists them: click one, or Enter, to target it again.",
          "",
          "Other galaxies are visible from afar: hover one, click it and jump.",
          "Enjoy the trip."}},
    };
}

bool Menu::keepSettingsIn(const std::string& path) {
    settingsPath_ = path;
    if (path.empty()) return true;
    std::string error;
    return readSettings(path, settings_, error);
}

void Menu::store(MenuResult& result) {
    if (settingsPath_.empty()) return;
    std::string error;
    if (!writeSettings(settingsPath_, settings_, error)) result.notice = "Settings not saved: " + error;
}

// Where Esc and Back lead.
static MenuPage pageBefore(MenuPage page) {
    if (page == MenuPage::Guide) return MenuPage::Tutorial;
    return page == MenuPage::Account ? MenuPage::Multiplayer : MenuPage::Main;
}

void Menu::forgetPasswords() {
    for (std::string& text : account_) text.clear();
    accountNote_.clear();
    leaving_ = false;
    if (page_ == MenuPage::Account) item_ = 0;      // the rows may be others now
}

std::string* Menu::field() {
    if (page_ == MenuPage::Multiplayer && item_ <= 1) return item_ == 0 ? &serverText_ : &nameText_;
    if (page_ == MenuPage::Account && item_ <= 2) return &account_[item_];
    return nullptr;
}

void Menu::open(MenuPage page, const MenuSituation& at) {
    page_ = page;
    forgetPasswords();
    item_ = 0;
    rebind_ = -1;
    if (page == MenuPage::NewGalaxy) seedText_ = std::to_string(at.seed);
    if (page == MenuPage::Multiplayer) {
        serverText_ = settings_.server;
        nameText_ = settings_.playerName;
    }
}

void Menu::close() {
    page_ = MenuPage::Closed;
    forgetPasswords();
    rebind_ = -1;
}

void Menu::setGuidePage(int page) {
    const int pages = int(guidePages(settings_).size());
    guidePage_ = std::clamp(page, 0, pages - 1);
}

std::string Menu::sharedWith(int action) const {
    std::string others;
    for (int i = 0; i < kActionCount; ++i)
        if (i != action && settings_.key[i] == settings_.key[action]) others += (others.empty() ? "" : ", ") + std::string(actionInfo(Action(i)).label);
    return others;
}

std::vector<MenuRow> Menu::rows(const MenuSituation& at) const {
    using Kind = MenuRow::Kind;
    auto percent = [](float v) { return fmt("%3d %%", int(std::lround(v * 100.0f))); };
    switch (page_) {
        case MenuPage::Main:
            if (!at.inWorld)
                return {{tr("menu.play"), "", Kind::Button, 0}, {tr("menu.find_earth"), "", Kind::Button, 0},
                        {tr("menu.multiplayer"), settings_.server, Kind::Button, 0},
                        {tr("menu.load_saved"), "", Kind::Button, 0}, {tr("menu.new_galaxy"), "", Kind::Button, 0},
                        {tr("menu.tutorial"), "", Kind::Button, 0}, {tr("menu.ship"), shipDesignLabel(settings_.ship), Kind::Button, 0},
                        {tr("menu.livery"), liveryInfo(settings_.shipLivery).name, Kind::Button, 0},
                        {tr("menu.language"), languageName(currentLanguage()), Kind::Button, 0},
                        {tr("menu.audio"), "", Kind::Button, 0},
                        {tr("menu.key_bindings"), "", Kind::Button, 0}, {tr("menu.quit"), "", Kind::Button, 0}};
            return {{tr("menu.resume"), "", Kind::Button, 0}, {tr("menu.multiplayer"), at.serverStatus, Kind::Button, 0},
                    {tr("menu.bookmarks"), at.bookmarks.empty() ? std::string() : std::to_string(at.bookmarks.size()), Kind::Button, 0},
                    {tr("menu.tutorial"), "", Kind::Button, 0}, {tr("menu.ship"), shipDesignLabel(settings_.ship), Kind::Button, 0},
                    {tr("menu.livery"), liveryInfo(settings_.shipLivery).name, Kind::Button, 0},
                    {tr("menu.language"), languageName(currentLanguage()), Kind::Button, 0},
                    {tr("menu.audio"), "", Kind::Button, 0}, {tr("menu.key_bindings"), "", Kind::Button, 0},
                    {tr("menu.save_position"), keyName(settings_.key[int(Action::Save)]), Kind::Button, 0},
                    {tr("menu.load_position"), keyName(settings_.key[int(Action::Load)]), Kind::Button, 0},
                    {tr("menu.new_galaxy"), "", Kind::Button, 0}, {tr("menu.quit"), "", Kind::Button, 0}};
        case MenuPage::Multiplayer: {
            const bool blink = std::fmod(at.time, 1.0) < 0.5;
            auto field = [&](const std::string& text, int row) { return text + (item_ == row && blink ? "_" : " "); };
            std::vector<MenuRow> rows = {
                {tr("menu.server_addr"), field(serverText_, 0), Kind::Text, 0},
                {tr("menu.your_name"), field(nameText_, 1), Kind::Text, 0},
                {at.online ? tr("menu.reconnect") : tr("menu.connect"), at.inWorld ? at.serverStatus : "", Kind::Button, 0},
                {tr("menu.disconnect"), "", Kind::Button, 0},
            };
            for (const net::LanServerEntry& s : at.lanServers) {
                rows.push_back({"[LAN] " + s.serverName,
                                fmt("%s:%u (%u/%u online)", s.host.c_str(), s.tcpPort, s.onlinePlayers, s.maxPlayers),
                                Kind::Button, 0});
            }
            if (at.serverChanged) rows.push_back({tr("menu.trust_server"), "", Kind::Button, 0});
            if (at.joined) rows.push_back({tr("menu.account"), at.login.empty() ? tr("menu.no_account") : at.login, Kind::Button, 0});
            rows.push_back({tr("menu.back"), "", Kind::Button, 0});
            return rows;
        }
        case MenuPage::Account: {
            if (!at.joined) return {{tr("menu.back"), "", Kind::Button, 0}};
            const bool blink = std::fmod(at.time, 1.0) < 0.5;
            auto end = [&](int row) { return std::string(item_ == row && blink ? "_" : " "); };
            auto hidden = [&](int row) {
                const auto letters = std::count_if(account_[row].begin(), account_[row].end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
                return std::string(size_t(std::min<long long>(letters, 28)), '*') + end(row);
            };
            if (at.login.empty()) {
                return {{tr("menu.login"), account_[0] + end(0), Kind::Text, 0},
                        {tr("menu.password"), hidden(1), Kind::Text, 0},
                        {tr("menu.password_again"), hidden(2), Kind::Text, 0},
                        {tr("menu.sign_in"), "", Kind::Button, 0},
                        {tr("menu.create_account"), "", Kind::Button, 0},
                        {tr("menu.back"), "", Kind::Button, 0}};
            }
            return {{tr("menu.password"), hidden(0), Kind::Text, 0},
                    {tr("menu.new_password"), hidden(1), Kind::Text, 0},
                    {tr("menu.new_password_again"), hidden(2), Kind::Text, 0},
                    {tr("menu.change_password"), "", Kind::Button, 0},
                    {tr("menu.sign_out"), at.login, Kind::Button, 0},
                    {tr("menu.back"), "", Kind::Button, 0}};
        }
        case MenuPage::Audio: {
            const int choice = radio();
            std::string station = choice == kRadioOff ? tr("menu.radio_off") : musicThemeName(choice);
            if (choice == kRadioAuto) station = at.nowPlaying < 0 ? tr("menu.radio_auto") : std::string(tr("menu.radio_auto")) + ": " + musicThemeName(at.nowPlaying);
            return {{tr("menu.master_volume"), percent(settings_.master), Kind::Slider, settings_.master},
                    {tr("menu.music"), percent(settings_.music), Kind::Slider, settings_.music},
                    {tr("menu.effects"), percent(settings_.effects), Kind::Slider, settings_.effects},
                    {tr("menu.onboard_radio"), station, Kind::Button, 0},
                    {tr("menu.back"), "", Kind::Button, 0}};
        }
        case MenuPage::Keys: {
            std::vector<MenuRow> rows;
            for (int i = 0; i < kActionCount; ++i)
                rows.push_back({actionInfo(Action(i)).label, rebind_ == i ? tr("menu.press_key") : keyName(settings_.key[i]), Kind::Key, 0});
            rows.push_back({tr("menu.restore_keys"), "", Kind::Button, 0});
            rows.push_back({tr("menu.back"), "", Kind::Button, 0});
            return rows;
        }
        case MenuPage::Bookmarks: {
            std::vector<MenuRow> rows;
            for (const MenuSituation::Bookmark& b : at.bookmarks) rows.push_back({b.name, b.where, Kind::Button, 0});
            rows.push_back({tr("menu.bookmark_here"), keyName(settings_.key[int(Action::Bookmark)]), Kind::Button, 0});
            rows.push_back({tr("menu.back"), "", Kind::Button, 0});
            return rows;
        }
        case MenuPage::Tutorial: {
            std::vector<MenuRow> rows;
            for (int i = 0; i < kLessonCount; ++i)
                rows.push_back({fmt("%d. %s", i + 1, lessonTitle(Lesson(i))), at.lesson == i ? "start again" : lessonAbout(Lesson(i)), Kind::Button, 0});
            if (at.lesson >= 0) rows.push_back({tr("menu.leave_tutorial"), "back to your game", Kind::Button, 0});
            rows.push_back({tr("menu.the_guide"), "to read", Kind::Button, 0});
            rows.push_back({tr("menu.back"), "", Kind::Button, 0});
            return rows;
        }
        case MenuPage::Guide: {
            const int pages = int(guidePages(settings_).size());
            return {{tr("menu.next_page"), fmt("%d / %d", guidePage_ + 1, pages), Kind::Button, 0},
                    {tr("menu.prev_page"), "", Kind::Button, 0},
                    {tr("menu.back"), "", Kind::Button, 0}};
        }
        case MenuPage::NewGalaxy:
            return {{tr("menu.seed"), seedText_ + (std::fmod(at.time, 1.0) < 0.5 ? "_" : " "), Kind::Text, 0},
                    {tr("menu.random_seed"), "", Kind::Button, 0},
                    {tr("menu.start_galaxy"), "", Kind::Button, 0},
                    {tr("menu.back"), "", Kind::Button, 0}};
        default: return {};
    }
}

void Menu::setVolume(int row, double value, MenuResult& result) {
    float& level = row == 0 ? settings_.master : (row == 1 ? settings_.music : settings_.effects);
    level = float(clampd(std::round(value * 20.0) / 20.0, 0.0, 1.0));
    store(result);
    result.click = true;
}

void Menu::turnRadio(int step, MenuResult& result) {
    // In the order shown: Automatic, the themes, Off.
    constexpr int kChoices = kMusicThemes + 2;
    const int now = radio() == kRadioOff ? kChoices - 1 : radio() + 1;
    const int next = (now + step + kChoices) % kChoices;
    settings_.radio = next == kChoices - 1 ? kRadioOff : next - 1;
    runRadio_.reset();
    store(result);
    result.click = true;
}

MenuResult Menu::signWith(net::SignOp op) {
    MenuResult result;
    result.click = true;
    net::AccountSignMsg& sign = result.sign;
    sign.op = op;
    accountNote_.clear();
    leaving_ = false;
    if (op == net::SignOp::Create || op == net::SignOp::SignIn) {
        sign.login = net::accountLogin(account_[0]);
        sign.password = account_[1];
        if (sign.login.empty()) accountNote_ = tr("account.bad_login");
    } else if (op == net::SignOp::ChangePassword) {
        sign.password = account_[0];
        sign.newPassword = account_[1];
    }
    const bool chosen = op == net::SignOp::Create || op == net::SignOp::ChangePassword;
    if (accountNote_.empty() && chosen && account_[1].size() < net::kPasswordMin) accountNote_ = tr("account.short_password");
    if (accountNote_.empty() && chosen && account_[1] != account_[2]) accountNote_ = tr("account.not_the_same");
    if (accountNote_.empty()) result.command = MenuCommand::Sign;
    return result;
}

MenuResult Menu::activate(int row, const MenuSituation& at) {
    MenuResult result;
    const std::vector<MenuRow> rows = this->rows(at);
    if (row < 0 || row >= int(rows.size())) return result;
    result.click = true;
    if (rows[size_t(row)].label == tr("menu.back")) {
        open(pageBefore(page_), at);
        return result;
    }
    switch (page_) {
        case MenuPage::Main: {
            const std::string& label = rows[size_t(row)].label;
            if (label == tr("menu.play")) result.command = MenuCommand::Play;
            else if (label == tr("menu.find_earth")) result.command = MenuCommand::PlayLostEarth;
            else if (label == tr("menu.load_saved")) result.command = MenuCommand::PlaySaved;
            else if (label == tr("menu.resume")) result.command = MenuCommand::Close;
            else if (label == tr("menu.multiplayer")) open(MenuPage::Multiplayer, at);
            else if (label == tr("menu.bookmarks")) open(MenuPage::Bookmarks, at);
            else if (label == tr("menu.tutorial")) open(MenuPage::Tutorial, at);
            else if (label == tr("menu.ship")) {
                // The next design, kept at once and shown at once.
                settings_.ship = ShipDesign((int(settings_.ship) + 1) % kShipDesignCount);
                store(result);
                result.command = MenuCommand::ShipChanged;
            } else if (label == tr("menu.livery")) {
                // The next hull livery & cockpit HUD accent theme, kept and shown at once.
                settings_.shipLivery = ShipLivery((int(settings_.shipLivery) + 1) % kShipLiveryCount);
                store(result);
                result.command = MenuCommand::LiveryChanged;
            } else if (label == tr("menu.language")) {
                // Toggle EN <-> FR immediately and persist.
                const Language next = currentLanguage() == Language::English ? Language::French : Language::English;
                settings_.language = next;
                setLanguage(next);
                store(result);
            } else if (label == tr("menu.audio")) open(MenuPage::Audio, at);
            else if (label == tr("menu.key_bindings")) open(MenuPage::Keys, at);
            else if (label == tr("menu.save_position")) result.command = MenuCommand::SavePosition;
            else if (label == tr("menu.load_position")) result.command = MenuCommand::LoadPosition;
            else if (label == tr("menu.new_galaxy")) open(MenuPage::NewGalaxy, at);
            else if (label == tr("menu.quit")) result.command = MenuCommand::Quit;
            break;
        }
        case MenuPage::Audio:
            if (row == kRadioRow) turnRadio(1, result);
            break;
        case MenuPage::Bookmarks:
            if (row < int(at.bookmarks.size())) {
                result.command = MenuCommand::GoToBookmark;
                result.bookmark = size_t(row);
            } else {
                result.command = MenuCommand::AddBookmark;
            }
            break;
        case MenuPage::Multiplayer:
            if (row == 2) {
                settings_.server = serverText_;
                settings_.playerName = nameText_.empty() ? std::string("Pilot") : nameText_;
                store(result);
                result.command = MenuCommand::Connect;
            } else if (row == 3) {
                result.command = MenuCommand::Disconnect;
            } else if (row >= 4 && row < 4 + int(at.lanServers.size())) {
                const net::LanServerEntry& s = at.lanServers[size_t(row - 4)];
                serverText_ = s.host + ":" + std::to_string(s.tcpPort);
                settings_.server = serverText_;
                settings_.playerName = nameText_.empty() ? std::string("Pilot") : nameText_;
                store(result);
                result.command = MenuCommand::Connect;
            } else if (rows[size_t(row)].label == tr("menu.trust_server")) {
                result.command = MenuCommand::TrustServer;
            } else if (rows[size_t(row)].label == tr("menu.account")) {
                open(MenuPage::Account, at);
            }
            break;
        case MenuPage::Account:
            if (row == 3) return signWith(at.login.empty() ? net::SignOp::SignIn : net::SignOp::ChangePassword);
            if (row == 4 && at.login.empty()) return signWith(net::SignOp::Create);
            if (row == 4) {
                if (leaving_) return signWith(net::SignOp::SignOut);
                leaving_ = true;
                accountNote_ = tr("account.sure");
            }
            break;
        case MenuPage::Tutorial:
            if (row < kLessonCount) {
                result.command = MenuCommand::StartLesson;
                result.lesson = row;
            } else if (rows[size_t(row)].label == tr("menu.the_guide")) {
                open(MenuPage::Guide, at);
            } else {
                result.command = MenuCommand::LeaveTutorial;
            }
            break;
        case MenuPage::Guide: {
            const int pages = int(guidePages(settings_).size());
            if (row == 0) guidePage_ = std::min(guidePage_ + 1, pages - 1);
            else if (row == 1) guidePage_ = std::max(guidePage_ - 1, 0);
            break;
        }
        case MenuPage::Keys:
            if (row < kActionCount) rebind_ = row;
            else {
                const Settings defaults;
                for (int i = 0; i < kActionCount; ++i) settings_.key[i] = defaults.key[i];
                store(result);
            }
            break;
        case MenuPage::NewGalaxy:
            if (row == 1) {
                std::random_device random;
                seedText_ = std::to_string(uint64_t(random()) % 1000000ull * 1000000ull + uint64_t(random()) % 1000000ull);
            } else if (row == 2 && !seedText_.empty()) {
                result.command = MenuCommand::NewUniverse;
                result.seed = std::strtoull(seedText_.c_str(), nullptr, 10);
            }
            break;
        default: break;
    }
    return result;
}

MenuResult Menu::key(int key, const MenuSituation& at) {
    MenuResult result;
    const int count = int(rows(at).size());
    if (count > 0 && item_ >= count) item_ = count - 1;
    if (rebind_ >= 0) {
        // The next key pressed becomes the action's key; Esc leaves it as it was. The digits and
        // Backspace have their own work and cannot be taken.
        if (key != kEscape && !(key >= kDigit0 && key <= kDigit9) && key != kBackspace) {
            settings_.key[rebind_] = key;
            store(result);
        }
        rebind_ = -1;
        return result;
    }
    std::string* const typed = rows(at)[size_t(item_)].kind == MenuRow::Kind::Text ? field() : nullptr;
    if (typed && key == kBackspace) {
        // A whole letter: one with an accent is several bytes.
        while (!typed->empty() && (static_cast<unsigned char>(typed->back()) & 0xC0) == 0x80) typed->pop_back();
        if (!typed->empty()) typed->pop_back();
        return result;
    }
    if (page_ == MenuPage::NewGalaxy) {
        const int digit = key >= kDigit0 && key <= kDigit9 ? key - kDigit0 : (key >= kKeypad0 && key <= kKeypad9 ? key - kKeypad0 : -1);
        if (digit >= 0 && seedText_.size() < 19) {
            seedText_ += char('0' + digit);
            return result;
        }
        if (key == kBackspace && !seedText_.empty()) {
            seedText_.pop_back();
            return result;
        }
    }
    if (page_ == MenuPage::Guide && (key == kLeft || key == kRight)) {
        const int pages = int(guidePages(settings_).size());
        guidePage_ = std::clamp(guidePage_ + (key == kRight ? 1 : -1), 0, pages - 1);
        result.click = true;
        return result;
    }
    if (page_ == MenuPage::Bookmarks && (key == kDelete || key == kBackspace) && item_ < int(at.bookmarks.size())) {
        // The row chosen stays where it is: the next bookmark, or the row that adds this place.
        result.command = MenuCommand::RemoveBookmark;
        result.bookmark = size_t(item_);
        return result;
    }
    const int perColumn = twoColumns(count) ? (count + 1) / 2 : count;
    switch (key) {
        case kEscape:
            if (page_ == MenuPage::Main) result.command = MenuCommand::Close;
            else open(pageBefore(page_), at);
            break;
        case kTab: item_ = (item_ + 1) % count; break;
        case kUp: item_ = (item_ + count - 1) % count; break;
        case kDown: item_ = (item_ + 1) % count; break;
        case kLeft:
        case kRight:
            if (page_ == MenuPage::Audio && item_ < kVolumeRows) {
                const float level = item_ == 0 ? settings_.master : (item_ == 1 ? settings_.music : settings_.effects);
                setVolume(item_, double(level) + (key == kLeft ? -0.05 : 0.05), result);
            } else if (page_ == MenuPage::Audio && item_ == kRadioRow) {
                turnRadio(key == kLeft ? -1 : 1, result);
            } else if (twoColumns(count)) {
                item_ = std::min(count - 1, (item_ + perColumn) % (2 * perColumn));
            }
            break;
        case kEnter:
        case kKeypadEnter:
        case kSpace:
            if (typed && key == kSpace) break;   // typed, not a click
            if (page_ == MenuPage::Account && typed) {
                // Enter goes to the next field, and from the last one that counts does what is most often wanted.
                if (at.login.empty() && item_ == 1 && account_[2].empty()) return activate(3, at);
                if (item_ == 2) return activate(at.login.empty() ? 4 : 3, at);
                ++item_;
                break;
            }
            return activate(item_ == 0 && page_ == MenuPage::NewGalaxy ? 2 : (page_ == MenuPage::Multiplayer && item_ <= 1 ? 2 : item_), at);
        default: break;
    }
    return result;
}

bool Menu::character(unsigned codepoint) {
    std::string* const typed = field();
    if (!typed) return false;
    if (page_ == MenuPage::Account) {
        // A password takes any letter, kept in UTF-8.
        std::string letter;
        if (codepoint < 32 || codepoint == 127 || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint < 0xE000)) return true;
        if (codepoint < 0x80) letter = {char(codepoint)};
        else if (codepoint < 0x800) letter = {char(0xC0 | (codepoint >> 6)), char(0x80 | (codepoint & 63))};
        else if (codepoint < 0x10000) letter = {char(0xE0 | (codepoint >> 12)), char(0x80 | ((codepoint >> 6) & 63)), char(0x80 | (codepoint & 63))};
        else letter = {char(0xF0 | (codepoint >> 18)), char(0x80 | ((codepoint >> 12) & 63)), char(0x80 | ((codepoint >> 6) & 63)), char(0x80 | (codepoint & 63))};
        if (typed->size() + letter.size() <= net::kPasswordMax) *typed += letter;
        accountNote_.clear();
        return true;
    }
    // The address takes letters, digits, dots, colons and dashes; the name no spaces.
    const bool fits = item_ == 0 ? (codepoint < 128 && (std::isalnum(int(codepoint)) || codepoint == '.' || codepoint == ':' || codepoint == '-'))
                                 : (codepoint > 32 && codepoint <= 126);
    if (fits && typed->size() < 40) *typed += char(codepoint);
    return true;
}

void Menu::hover(int row) {
    // What is being typed there does not go on in another field, a password in the login's least of all.
    if (const std::string* typed = field(); page_ == MenuPage::Account && typed && !typed->empty()) return;
    if (row >= 0 && rebind_ < 0) item_ = row;
}

MenuResult Menu::click(int row, double level, const MenuSituation& at) {
    const std::vector<MenuRow> rows = this->rows(at);
    if (row < 0 || row >= int(rows.size())) return {};
    item_ = row;
    if (rows[size_t(row)].kind == MenuRow::Kind::Slider) {
        MenuResult result;
        setVolume(row, level, result);
        return result;
    }
    return activate(row, at);
}

}  // namespace wx
