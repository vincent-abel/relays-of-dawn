#include "net/socket_os.h"

#include <algorithm>

#include <cerrno>
#include <cstring>

#ifdef _WIN32
#include <mutex>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <unistd.h>
#endif

namespace wx::net::os {

#ifdef _WIN32

namespace {
SOCKET handle(int fd) { return SOCKET(static_cast<unsigned int>(fd)); }
}  // namespace

bool startSockets() {
    static std::once_flag once;
    static bool ready = false;
    std::call_once(once, [] {
        WSADATA data;
        ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    });
    return ready;
}

int lastError() { return WSAGetLastError(); }
bool wouldBlock(int error) { return error == WSAEWOULDBLOCK; }
bool inProgress(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
bool interrupted(int error) { return error == WSAEINTR; }

std::string errorText(int error) {
    char text[256] = {};
    if (FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, DWORD(error), 0, text, sizeof(text), nullptr) == 0)
        return "socket error " + std::to_string(error);
    std::string s = text;
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s;
}

int openSocket(int family, int type, int protocol) {
    if (!startSockets()) return -1;
    const SOCKET s = ::socket(family, type, protocol);
    return s == INVALID_SOCKET ? -1 : int(s);
}

void closeSocket(int fd) {
    if (fd >= 0) ::closesocket(handle(fd));
}

bool configure(int fd) {
    u_long nonBlocking = 1;
    if (::ioctlsocket(handle(fd), FIONBIO, &nonBlocking) != 0) return false;
    SetHandleInformation(reinterpret_cast<HANDLE>(handle(fd)), HANDLE_FLAG_INHERIT, 0);
    const BOOL one = TRUE;
    ::setsockopt(handle(fd), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
    return true;
}

void reuseAddress(int fd) {
    // Winsock's SO_REUSEADDR lets another program steal the port; exclusive use is the safe choice.
    const BOOL one = TRUE;
    ::setsockopt(handle(fd), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&one), sizeof(one));
}

void reuseAddressUdp(int fd) {
    const BOOL one = TRUE;
    ::setsockopt(handle(fd), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&one), sizeof(one));
}

void enableBroadcast(int fd) {
    const BOOL one = TRUE;
    ::setsockopt(handle(fd), SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&one), sizeof(one));
}

int connectTo(int fd, const sockaddr* address, size_t length) {
    return ::connect(handle(fd), address, int(length)) == 0 ? 0 : -1;
}

bool bindSocket(int fd, const sockaddr* address, size_t length) {
    return ::bind(handle(fd), address, int(length)) == 0;
}

bool bindAndListen(int fd, const sockaddr* address, size_t length, int backlog) {
    return ::bind(handle(fd), address, int(length)) == 0 && ::listen(handle(fd), backlog) == 0;
}

int acceptOne(int fd) {
    const SOCKET s = ::accept(handle(fd), nullptr, nullptr);
    return s == INVALID_SOCKET ? -1 : int(s);
}

int pendingError(int fd) {
    int error = 0;
    int length = sizeof(error);
    if (::getsockopt(handle(fd), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) != 0) return lastError();
    return error;
}

long long sendSome(int fd, const uint8_t* data, size_t length) {
    const int n = ::send(handle(fd), reinterpret_cast<const char*>(data), int(length > 0x40000000 ? 0x40000000 : length), 0);
    return n == SOCKET_ERROR ? -1 : n;
}

long long receiveSome(int fd, uint8_t* data, size_t length) {
    const int n = ::recv(handle(fd), reinterpret_cast<char*>(data), int(length > 0x40000000 ? 0x40000000 : length), 0);
    return n == SOCKET_ERROR ? -1 : n;
}

long long sendTo(int fd, const uint8_t* data, size_t length, const sockaddr* address, size_t addrLength) {
    const int n = ::sendto(handle(fd), reinterpret_cast<const char*>(data), int(length > 0x40000000 ? 0x40000000 : length), 0, address,
                           int(addrLength));
    return n == SOCKET_ERROR ? -1 : n;
}

long long receiveFrom(int fd, uint8_t* data, size_t length, sockaddr* address, size_t* addrLength) {
    int alen = addrLength ? int(*addrLength) : 0;
    const int n = ::recvfrom(handle(fd), reinterpret_cast<char*>(data), int(length > 0x40000000 ? 0x40000000 : length), 0, address,
                             addrLength ? &alen : nullptr);
    if (addrLength) *addrLength = alen >= 0 ? size_t(alen) : 0;
    return n == SOCKET_ERROR ? -1 : n;
}

std::string formatAddress(const sockaddr* address) {
    if (!address) return {};
    char buf[NI_MAXHOST] = {};
    const int addrLen = address->sa_family == AF_INET ? int(sizeof(sockaddr_in))
                                                      : (address->sa_family == AF_INET6 ? int(sizeof(sockaddr_in6)) : 0);
    if (addrLen == 0) return {};
    if (::getnameinfo(address, addrLen, buf, sizeof(buf), nullptr, 0, NI_NUMERICHOST) == 0) return buf;
    return {};
}

uint16_t localPort(int fd) {
    sockaddr_storage ss{};
    int length = sizeof(ss);
    if (::getsockname(handle(fd), reinterpret_cast<sockaddr*>(&ss), &length) != 0) return 0;
    if (ss.ss_family == AF_INET) return ntohs(reinterpret_cast<const sockaddr_in*>(&ss)->sin_port);
    if (ss.ss_family == AF_INET6) return ntohs(reinterpret_cast<const sockaddr_in6*>(&ss)->sin6_port);
    return 0;
}

int pollSockets(pollfd* fds, size_t count, int timeoutMs) {
    if (count == 0) {
        Sleep(DWORD(timeoutMs > 0 ? timeoutMs : 0));
        return 0;
    }
    return ::WSAPoll(fds, ULONG(count), timeoutMs);
}

#else

bool startSockets() { return true; }
int lastError() { return errno; }
bool wouldBlock(int error) { return error == EAGAIN || error == EWOULDBLOCK; }
bool inProgress(int error) { return error == EINPROGRESS; }
bool interrupted(int error) { return error == EINTR; }
std::string errorText(int error) { return std::strerror(error); }

int openSocket(int family, int type, int protocol) { return ::socket(family, type, protocol); }

void closeSocket(int fd) {
    if (fd >= 0) ::close(fd);
}

bool configure(int fd) {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return false;
    const int clo = ::fcntl(fd, F_GETFD, 0);
    if (clo >= 0) ::fcntl(fd, F_SETFD, clo | FD_CLOEXEC);
    const int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return true;
}

void reuseAddress(int fd) {
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}

void reuseAddressUdp(int fd) {
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
}

void enableBroadcast(int fd) {
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
}

int connectTo(int fd, const sockaddr* address, size_t length) { return ::connect(fd, address, socklen_t(length)); }

bool bindSocket(int fd, const sockaddr* address, size_t length) {
    return ::bind(fd, address, socklen_t(length)) == 0;
}

bool bindAndListen(int fd, const sockaddr* address, size_t length, int backlog) {
    return ::bind(fd, address, socklen_t(length)) == 0 && ::listen(fd, backlog) == 0;
}

int acceptOne(int fd) {
    for (;;) {
        const int c = ::accept(fd, nullptr, nullptr);
        if (c >= 0 || errno != EINTR) return c;
    }
}

int pendingError(int fd) {
    int error = 0;
    socklen_t length = sizeof(error);
    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) < 0) return errno;
    return error;
}

long long sendSome(int fd, const uint8_t* data, size_t length) { return ::send(fd, data, length, MSG_NOSIGNAL); }
long long receiveSome(int fd, uint8_t* data, size_t length) { return ::recv(fd, data, length, 0); }

long long sendTo(int fd, const uint8_t* data, size_t length, const sockaddr* address, size_t addrLength) {
    return ::sendto(fd, data, length, MSG_NOSIGNAL, address, socklen_t(addrLength));
}

long long receiveFrom(int fd, uint8_t* data, size_t length, sockaddr* address, size_t* addrLength) {
    socklen_t alen = addrLength ? socklen_t(*addrLength) : 0;
    const ssize_t n = ::recvfrom(fd, data, length, 0, address, addrLength ? &alen : nullptr);
    if (addrLength) *addrLength = size_t(alen);
    return n;
}

std::string formatAddress(const sockaddr* address) {
    if (!address) return {};
    char buf[NI_MAXHOST] = {};
    const int addrLen = address->sa_family == AF_INET ? int(sizeof(sockaddr_in))
                                                      : (address->sa_family == AF_INET6 ? int(sizeof(sockaddr_in6)) : 0);
    if (addrLen == 0) return {};
    if (::getnameinfo(address, addrLen, buf, sizeof(buf), nullptr, 0, NI_NUMERICHOST) == 0) return buf;
    return {};
}

uint16_t localPort(int fd) {
    sockaddr_storage ss{};
    socklen_t length = sizeof(ss);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&ss), &length) < 0) return 0;
    if (ss.ss_family == AF_INET) return ntohs(reinterpret_cast<const sockaddr_in*>(&ss)->sin_port);
    if (ss.ss_family == AF_INET6) return ntohs(reinterpret_cast<const sockaddr_in6*>(&ss)->sin6_port);
    return 0;
}

int pollSockets(pollfd* fds, size_t count, int timeoutMs) { return ::poll(fds, nfds_t(count), timeoutMs); }

#endif

std::string peerNetwork(int fd) {
    sockaddr_storage ss{};
    socklen_t length = sizeof(ss);
#ifdef _WIN32
    if (::getpeername(SOCKET(fd), reinterpret_cast<sockaddr*>(&ss), &length) != 0) return {};
#else
    if (::getpeername(fd, reinterpret_cast<sockaddr*>(&ss), &length) != 0) return {};
#endif
    if (ss.ss_family == AF_INET6) {
        auto* v6 = reinterpret_cast<sockaddr_in6*>(&ss);
        v6->sin6_scope_id = 0;
        if (!IN6_IS_ADDR_V4MAPPED(&v6->sin6_addr)) std::fill(v6->sin6_addr.s6_addr + 8, v6->sin6_addr.s6_addr + 16, uint8_t(0));
    }
    return formatAddress(reinterpret_cast<const sockaddr*>(&ss));
}

}  // namespace wx::net::os
