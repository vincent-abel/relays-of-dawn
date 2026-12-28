// How a pilot is known again by a server: a secret drawn at random the first time he joins it, kept in a
// file of his own and sent at each connection (net::HelloMsg::token). What the server keeps of him, his
// account and his parcels, is held by that secret: whoever has the file is that pilot.
#pragma once

#include <cstdint>
#include <string>

namespace wx {

// Which servers share a secret. Each public one has its own, so that none can pass for the pilot on
// another. The machines of a private network share one, their addresses changing from day to day.
std::string serverIdentityKey(const std::string& host, uint16_t port);

// The secret for that server, from the file at `path`, made and written there when there is none yet.
// Empty, with `error`, when it could not be read or kept: the pilot is then a guest there.
std::string serverIdentity(const std::string& path, const std::string& host, uint16_t port, std::string& error);

std::string defaultIdentityPath();      // identities.txt beside the saved position

}  // namespace wx
