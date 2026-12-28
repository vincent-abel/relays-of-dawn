// What the game keeps of the servers it has joined, in a file of the pilot's own (identities.txt):
//  - the key of each server (net/tls.h), by its address: another key at the same address is another
//    server, or somebody between the two, and the game does not go on without asking;
//  - for each key, a secret drawn at random, sent at each connection (net::HelloMsg::token), by which
//    that server knows this machine again. No server ever sees the secret of another.
// Whoever has the file is that pilot. A pilot with an account (net::AccountSignMsg) can do without it.
#pragma once

#include <cstdint>
#include <string>

namespace wx {

enum class ServerTrust {
    Known,        // the key it had; or one seen for the first time, now remembered
    Changed,      // another key than last time
    Unreadable,   // the file could not be read or kept (`error`)
};
ServerTrust checkServerKey(const std::string& path, const std::string& host, uint16_t port, const std::string& key, std::string& error);
// The pilot says that this is the server's key from now on.
bool trustServerKey(const std::string& path, const std::string& host, uint16_t port, const std::string& key, std::string& error);

// The secret for the server of that key, made and kept when there is none yet. Empty, with `error`, when
// it could not be read or kept: the pilot is then a guest there.
std::string serverSecret(const std::string& path, const std::string& key, std::string& error);

std::string defaultIdentityPath();      // identities.txt beside the saved position

}  // namespace wx
