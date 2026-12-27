// What the player sets once and keeps: the sound levels, the keys, the lighting effects and the
// design of the ship. It is saved as a small text file in the user's configuration directory.
#pragma once
#include <functional>
#include <string>

#include "render/ship_design.h"
#include "ui/i18n.h"
#include "world/livery.h"

namespace wx {

// What a key can be bound to. Keys are GLFW key codes; they are plain numbers here so that the
// settings can be read, written and tested without a window.
enum class Action {
    Forward, Back, Left, Right, Up, Down, RollLeft, RollRight, Fast,
    Jump, Abort, JumpFurther, JumpNearer, TargetCentre, LevelHorizon,
    View, CameraBack, MouseLook, Interact, CallShip,
    Darker, Brighter, Help, Details, Save, Load, Bookmark, BookmarksList,
    Chat, Directory, ClaimParcel, BuildMode,
    DScan, Probes, ProbeScan, ProbeWider, ProbeTighter, ProbeNext, ProbeFormation,
    NameWorld,
    Contracts,
    TutorialNext,
    Count
};
constexpr int kActionCount = int(Action::Count);

struct ActionInfo {
    const char* id;       // name in the settings file
    const char* label;    // name shown in the menu
    int defaultKey;
};
const ActionInfo& actionInfo(Action action);

// The onboard radio (Settings::radio): a theme of audio/synth.h held, or one of these.
constexpr int kRadioAuto = -1;    // the music follows what the player does (audio/music_choice.h)
constexpr int kRadioOff = -2;     // no music

struct Settings {
    float master = 1.0f, music = 1.0f, effects = 1.0f;   // sound levels, 0..1
    int key[kActionCount];
    // Lighting effects, each of which can be turned off on a slow card: the sun's shadow maps, the
    // darkening of corners (ambient occlusion) and the glow round bright lights (bloom).
    bool shadows = true, ambientOcclusion = true, bloom = true;
    // Temporal antialiasing near the ground: each frame drawn a fraction of a pixel aside and blended
    // with the frames before, so that far houses and thin edges do not shimmer as the view moves.
    bool temporalAA = true;
    // The multiplayer server last joined from the menu ("host" or "host:port") and the name shown to
    // the other players. Empty server: none yet.
    std::string server;
    std::string playerName = "Pilot";
    int antialiasing = 4;     // samples per pixel on edges: 1 (off), 2, 4 or 8
    int radio = kRadioAuto;   // the music: kRadioAuto, kRadioOff or a theme, 0..kMusicThemes-1
    ShipDesign ship = ShipDesign::Modern;     // which of its designs the player's ship has
    ShipLivery shipLivery = ShipLivery::Default;  // hull livery & matching cockpit HUD accent theme
    Language language = Language::English;    // UI language ("en" or "fr")
    Settings();
};

// Name of a key as shown in the menu: "W", "Left Shift", "Page Up"... A key code is a place on the
// keyboard, called after what a US one has there; what the player reads on the key is another matter
// (Z where a US keyboard has W, on a French one), so the game gives the labels of the layout in use.
std::string keyName(int key);
// `label` tells what the layout in use types with a key, in UTF-8; empty when it does not know, as for
// a dead key. Null: the names of a US keyboard. Digits keep their names whatever types them.
void setKeyLabels(std::function<std::string(int key)> label);

// Where the settings are kept unless told otherwise: relays-of-dawn/settings.txt in the user's
// configuration directory ($XDG_CONFIG_HOME, or .config in the home directory; %APPDATA% on Windows).
std::string defaultSettingsPath();

bool writeSettings(const std::string& path, const Settings& settings, std::string& error);
// Reads what the file holds; anything it does not mention keeps the value `settings` came with, and
// lines it does not understand are skipped. Returns false when the file cannot be opened.
bool readSettings(const std::string& path, Settings& settings, std::string& error);

}  // namespace wx
