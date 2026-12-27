#include "game/settings.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

#include "audio/synth.h"
#include "core/paths.h"

namespace wx {

namespace {

// GLFW key codes used here (GLFW/glfw3.h): letters and digits are their ASCII codes.
constexpr int kSpace = 32, kLeftBracket = 91, kRightBracket = 93, kTab = 258, kArrowRight = 262, kArrowLeft = 263, kPageUp = 266, kPageDown = 267, kF1 = 290, kLeftShift = 340;

const ActionInfo kActions[kActionCount] = {
    {"forward", "Forward", 'W'},
    {"back", "Back", 'S'},
    {"left", "Turn left / step left", 'A'},
    {"right", "Turn right / step right", 'D'},
    {"up", "Up", 'R'},
    {"down", "Down", 'F'},
    {"roll_left", "Roll left", kArrowLeft},
    {"roll_right", "Roll right", kArrowRight},
    {"fast", "Ten times faster / run", kLeftShift},
    {"jump", "Hyperspace jump", 'J'},
    {"abort", "Abort jump / clear target", 'X'},
    {"jump_further", "Free jump: further", kPageUp},
    {"jump_nearer", "Free jump: nearer", kPageDown},
    {"target_centre", "Target the galaxy's centre", 'G'},
    {"level", "Level with the horizon", 'H'},
    {"view", "Chase / cockpit view", 'V'},
    {"camera_back", "Camera behind the ship", 'B'},
    {"mouse_look", "Capture the mouse", kTab},
    {"interact", "Leave / board / use", 'E'},
    {"call_ship", "Call the ship", 'C'},
    {"darker", "Darker stars", kLeftBracket},
    {"brighter", "Brighter stars", kRightBracket},
    {"help", "Show the controls", kF1},
    {"details", "Flight details", kF1 + 1},
    {"save", "Save the position", kF1 + 4},
    {"load", "Load the position", kF1 + 8},
    {"bookmark", "Bookmark this place", 'N'},
    {"bookmarks_list", "Bookmarks list", 'O'},
    {"chat", "Open the chat", 'T'},
    {"directory", "Public beacons list", 'L'},
    {"claim_parcel", "Claim a parcel (on foot)", 'P'},
    {"build_mode", "Build mode (on foot)", 'K'},
    {"dscan", "Directional scanner", 'Y'},
    {"probes", "Launch / recall the probes", 'U'},
    {"probe_scan", "Scan with the probes", 'I'},
    {"probe_wider", "Probes: wider radius", ','},
    {"probe_tighter", "Probes: tighter radius", '.'},
    {"probe_next", "Probes: centre on the next signature", '/'},
    {"probe_formation", "Probes: Tetra 4 / Pinpoint 8", 'Z'},
    {"name_world", "Name this world", kF1 + 2},
    {"contracts", "Contracts & market", 'M'},
    {"tutorial_next", "Tutorial: next step or lesson", kF1 + 3},
};

std::function<std::string(int)>& keyLabel() {
    static std::function<std::string(int)> label;
    return label;
}

}  // namespace

const ActionInfo& actionInfo(Action action) { return kActions[int(action)]; }

Settings::Settings() {
    for (int i = 0; i < kActionCount; ++i) key[i] = kActions[i].defaultKey;
}

void setKeyLabels(std::function<std::string(int key)> label) { keyLabel() = std::move(label); }

std::string keyName(int key) {
    const bool sign = (key > kSpace && key < 128 && !(key >= '0' && key <= '9')) || key == 161 || key == 162;
    if (sign && keyLabel()) {
        const std::string label = keyLabel()(key);
        // The typeface has the printable ASCII characters only.
        if (label.size() == 1 && label[0] > ' ' && label[0] < 127) return std::string(1, char(std::toupper(label[0])));
        if (label.empty() && key == kLeftBracket) return "^";     // the dead key of French keyboards, at that place
        // A letter it cannot draw: a name in words, and never the bare US sign, which another key may have.
        if (label == "\u00f9") return "U grave";
        if (label == "\u00b2") return "Square";
        if (label.size() > 1 && key < 128) return std::string("US ") + char(key);
    }
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return std::string(1, char(key));
    if (key >= kF1 && key < kF1 + 25) return "F" + std::to_string(key - kF1 + 1);
    if (key >= 320 && key <= 329) return "Keypad " + std::to_string(key - 320);
    switch (key) {
        case kSpace: return "Space";
        case 39: return "'";
        case 44: return ",";
        case 45: return "-";
        case 46: return ".";
        case 47: return "/";
        case 59: return ";";
        case 61: return "=";
        case kLeftBracket: return "[";
        case 92: return "\\";
        case kRightBracket: return "]";
        case 96: return "`";
        case 257: return "Enter";
        case kTab: return "Tab";
        case 259: return "Backspace";
        case 260: return "Insert";
        case 261: return "Delete";
        case 262: return "Right";
        case 263: return "Left";
        case 264: return "Down";
        case 265: return "Up";
        case kPageUp: return "Page Up";
        case kPageDown: return "Page Down";
        case 268: return "Home";
        case 269: return "End";
        case 280: return "Caps Lock";
        case 330: return "Keypad .";
        case 331: return "Keypad /";
        case 332: return "Keypad *";
        case 333: return "Keypad -";
        case 334: return "Keypad +";
        case 335: return "Keypad Enter";
        case kLeftShift: return "Left Shift";
        case 341: return "Left Ctrl";
        case 342: return "Left Alt";
        case 344: return "Right Shift";
        case 345: return "Right Ctrl";
        case 346: return "Right Alt";
        default: return "Key " + std::to_string(key);
    }
}

std::string defaultSettingsPath() {
    std::string base;
#ifdef _WIN32
    if (const std::string appData = environment("APPDATA"); !appData.empty()) return appData + "/relays-of-dawn/settings.txt";
#endif
    if (const std::string config = environment("XDG_CONFIG_HOME"); !config.empty()) base = config;
    else if (const std::string home = environment("HOME"); !home.empty()) base = home + "/.config";
    else base = ".";
    return base + "/relays-of-dawn/settings.txt";
}

bool writeSettings(const std::string& path, const Settings& s, std::string& error) {
    std::error_code ec;
    const std::filesystem::path file = fsPath(path);
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(fsPath(path), std::ios::trunc);
    if (!out) {
        error = "cannot write " + path;
        return false;
    }
    out << "relays-of-dawn settings 2\n";
    out << "volume_master " << s.master << "\n";
    out << "volume_music " << s.music << "\n";
    out << "volume_effects " << s.effects << "\n";
    for (int i = 0; i < kActionCount; ++i) out << "key_" << kActions[i].id << " " << s.key[i] << "\n";
    out << "graphics_shadows " << (s.shadows ? 1 : 0) << "\n";
    out << "graphics_ambient_occlusion " << (s.ambientOcclusion ? 1 : 0) << "\n";
    out << "graphics_bloom " << (s.bloom ? 1 : 0) << "\n";
    out << "graphics_temporal_aa " << (s.temporalAA ? 1 : 0) << "\n";
    out << "graphics_antialiasing " << s.antialiasing << "\n";
    out << "music_radio " << s.radio << "\n";
    out << "ship_design " << shipDesignId(s.ship) << "\n";
    out << "ship_livery " << liveryInfo(s.shipLivery).id << "\n";
    out << "language " << languageCode(s.language) << "\n";
    if (!s.server.empty()) out << "multiplayer_server " << s.server << "\n";
    if (!s.playerName.empty()) out << "multiplayer_name " << s.playerName << "\n";
    out.flush();
    if (!out) {
        error = "cannot write " + path;
        return false;
    }
    return true;
}

bool readSettings(const std::string& path, Settings& s, std::string& error) {
    std::ifstream in(fsPath(path));
    if (!in) {
        error = "no settings at " + path;
        return false;
    }
    auto level = [](double v) { return float(v < 0 ? 0 : (v > 1 ? 1 : v)); };
    int version = 1;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string name;
        if (!(words >> name)) continue;
        if (name == "relays-of-dawn") {
            std::string word;
            words >> word >> version;
            continue;
        }
        if (name == "ship_design") {
            std::string id;
            words >> id;
            parseShipDesign(id, s.ship);      // an unknown design keeps the one there was
            continue;
        }
        if (name == "ship_livery") {
            std::string id;
            words >> id;
            parseShipLivery(id, s.shipLivery);  // an unknown livery keeps the one there was
            continue;
        }
        if (name == "language") {
            std::string id;
            words >> id;
            if (auto lang = parseLanguage(id)) s.language = *lang;  // an unknown language keeps the one there was
            continue;
        }
        if (name == "multiplayer_server" || name == "multiplayer_name") {
            std::string text;
            words >> text;      // one word: neither an address nor a name holds spaces
            (name == "multiplayer_server" ? s.server : s.playerName) = text;
            continue;
        }
        double value = 0;
        if (!(words >> value)) continue;
        if (name == "volume_master") s.master = level(value);
        else if (name == "volume_music") s.music = level(value);
        else if (name == "volume_effects") s.effects = level(value);
        else if (name == "graphics_shadows") s.shadows = value != 0;
        else if (name == "graphics_ambient_occlusion") s.ambientOcclusion = value != 0;
        else if (name == "graphics_bloom") s.bloom = value != 0;
        else if (name == "graphics_temporal_aa") s.temporalAA = value != 0;
        else if (name == "graphics_antialiasing") s.antialiasing = value >= 8 ? 8 : (value >= 4 ? 4 : (value >= 2 ? 2 : 1));
        else if (name == "music_radio") {
            if (value == std::floor(value) && value >= kRadioOff && value < kMusicThemes) s.radio = int(value);
        }
        // The first version rolled with Q and E, E being also the key of the door: those defaults, written
        // with the rest whether chosen or not, give way to the new ones.
        else if (version < 2 && ((name == "key_roll_left" && value == 'Q') || (name == "key_roll_right" && value == 'E'))) continue;
        else if (name.rfind("key_", 0) == 0 && value >= 32 && value <= 348) {
            for (int i = 0; i < kActionCount; ++i)
                if (name.substr(4) == kActions[i].id) s.key[i] = int(value);
        }
    }
    return true;
}

}  // namespace wx
