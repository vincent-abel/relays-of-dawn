// Who a key belongs to. Several parts of the game read the keyboard: the chat line, the name being
// given to a world, the menu, the gate's console, build mode on foot, the bookmarks list of the HUD
// and the flight or walking controls. A key goes to the first of them that is open, in that order, and only to it: Backspace
// at the console takes a symbol back, in build mode it removes a structure, in the list a bookmark.
#pragma once

namespace wx {

enum class KeyFocus { Chat, Naming, Menu, Console, Build, BookmarkList, Game };

struct FocusState {
    bool chat = false;           // a chat line is being typed
    bool menu = false;           // the menu opened with Esc
    bool console = false;        // the gate's dial console
    bool build = false;          // build mode, on foot
    bool bookmarkList = false;   // the bookmarks list of the HUD is open and shown
    bool naming = false;         // the name of a world is being typed
};

constexpr KeyFocus keyFocus(const FocusState& s) {
    if (s.chat) return KeyFocus::Chat;
    if (s.naming) return KeyFocus::Naming;
    if (s.menu) return KeyFocus::Menu;
    if (s.console) return KeyFocus::Console;
    if (s.build) return KeyFocus::Build;
    if (s.bookmarkList) return KeyFocus::BookmarkList;
    return KeyFocus::Game;
}

// At the console the letters and digits are symbols of the address being dialled: they do nothing
// else, but for the key that closes the console. GLFW key codes are places on the keyboard, named as
// on a US one: any of those that type a sign may hold a letter on another (M on a French one is at the
// semicolon). The keypad digits are 320 to 329.
constexpr bool consoleSymbolKey(int key, int closeKey) {
    if (key == closeKey) return false;
    return (key > 32 && key < 128) || key == 161 || key == 162 || (key >= 320 && key <= 329);
}

// The digit of a key, of the row above the letters or of the keypad; -1 for another. The row gives its
// digits by the key and not by what it types, which takes Shift on a French keyboard.
constexpr int digitOfKey(int key) {
    if (key >= '0' && key <= '9') return key - '0';
    return key >= 320 && key <= 329 ? key - 320 : -1;
}

}  // namespace wx
