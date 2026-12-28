#include "net/transport.h"

#include <algorithm>
#include <utility>

#include "net/socket_os.h"

namespace wx::net {

namespace {

constexpr size_t kMaxSendBufferBytes = 4u * 1024u * 1024u;
constexpr size_t kMaxRecvBufferBytes = 4u * 1024u * 1024u;

constexpr size_t kWireAheadBytes = 64u * 1024u;

bool configureSocket(int fd) { return os::configure(fd); }

// Lets go of what has been dealt with at the head of a buffer.
void compact(std::vector<uint8_t>& buffer, size_t& offset) {
    if (offset == buffer.size()) buffer.clear();
    else if (offset > 65536) buffer.erase(buffer.begin(), buffer.begin() + std::ptrdiff_t(offset));
    else return;
    offset = 0;
}

}  // namespace

TcpSocket::TcpSocket() = default;
TcpSocket::TcpSocket(int fd, SocketState state, std::unique_ptr<TlsSession> tls) : fd_(fd), state_(state), tls_(std::move(tls)) {}
TcpSocket::~TcpSocket() { close(); }

bool TcpSocket::fail(const std::string& why) {
    lastError_ = why;
    close();
    state_ = SocketState::Failed;
    return false;
}

TcpSocket::TcpSocket(TcpSocket&& o) noexcept
    : fd_(std::exchange(o.fd_, -1)),
      state_(std::exchange(o.state_, SocketState::Disconnected)),
      tls_(std::move(o.tls_)),
      wire_(std::move(o.wire_)),
      wireOffset_(std::exchange(o.wireOffset_, 0)),
      sendBuf_(std::move(o.sendBuf_)),
      sendOffset_(std::exchange(o.sendOffset_, 0)),
      recvBuf_(std::move(o.recvBuf_)),
      recvOffset_(std::exchange(o.recvOffset_, 0)),
      lastError_(std::move(o.lastError_)) {}

TcpSocket& TcpSocket::operator=(TcpSocket&& o) noexcept {
    if (this != &o) {
        close();
        fd_ = std::exchange(o.fd_, -1);
        state_ = std::exchange(o.state_, SocketState::Disconnected);
        tls_ = std::move(o.tls_);
        wire_ = std::move(o.wire_);
        wireOffset_ = std::exchange(o.wireOffset_, 0);
        sendBuf_ = std::move(o.sendBuf_);
        sendOffset_ = std::exchange(o.sendOffset_, 0);
        recvBuf_ = std::move(o.recvBuf_);
        recvOffset_ = std::exchange(o.recvOffset_, 0);
        lastError_ = std::move(o.lastError_);
    }
    return *this;
}

bool TcpSocket::connectNonBlocking(const std::string& host, uint16_t port, std::string& error) {
    close();
    lastError_.clear();
    tls_ = TlsSession::client();
    if (!tls_) {
        error = "cannot encrypt the connection";
        return fail(error);
    }
    os::startSockets();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    const std::string portStr = std::to_string(port);
    addrinfo* res = nullptr;
    const int gai = ::getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
    if (gai != 0) {
        error = std::string("getaddrinfo: ") + ::gai_strerror(gai);
        lastError_ = error;
        state_ = SocketState::Failed;
        return false;
    }

    int lastErrno = 0;
    for (addrinfo* p = res; p; p = p->ai_next) {
        const int fd = os::openSocket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            lastErrno = os::lastError();
            continue;
        }
        if (!configureSocket(fd)) {
            lastErrno = os::lastError();
            os::closeSocket(fd);
            continue;
        }
        if (os::connectTo(fd, p->ai_addr, p->ai_addrlen) == 0) {
            fd_ = fd;
            state_ = SocketState::Connected;
            ::freeaddrinfo(res);
            return true;
        }
        const int connectError = os::lastError();
        if (os::inProgress(connectError)) {
            fd_ = fd;
            state_ = SocketState::Connecting;
            ::freeaddrinfo(res);
            return true;
        }
        lastErrno = connectError;
        os::closeSocket(fd);
    }

    ::freeaddrinfo(res);
    error = lastErrno ? os::errorText(lastErrno) : "connection failed";
    lastError_ = error;
    state_ = SocketState::Failed;
    return false;
}

TcpSocket TcpSocket::fromAcceptedFd(int fd, const TlsIdentity& identity) {
    std::unique_ptr<TlsSession> tls = fd >= 0 ? TlsSession::server(identity) : nullptr;
    if (!tls || !configureSocket(fd)) {
        if (fd >= 0) os::closeSocket(fd);
        return TcpSocket{};
    }
    return TcpSocket(fd, SocketState::Connected, std::move(tls));
}

void TcpSocket::checkConnectComplete() {
    if (state_ != SocketState::Connecting || fd_ < 0) return;
    const int err = os::pendingError(fd_);
    if (err == 0) {
        state_ = SocketState::Connected;
    } else {
        lastError_ = os::errorText(err);
        if (fd_ >= 0) {
            os::closeSocket(fd_);
            fd_ = -1;
        }
        state_ = SocketState::Failed;
    }
}

bool TcpSocket::queueFrame(MsgType type, const std::vector<uint8_t>& payload) {
    if (fd_ < 0 || state_ != SocketState::Connected) return false;
    if (payload.size() > kMaxFrameBytes) return false;
    const size_t total = kFrameHeaderBytes + payload.size();
    const size_t pending = sendBuf_.size() - sendOffset_;
    if (pending + total > kMaxSendBufferBytes) return false;
    const uint16_t rawType = uint16_t(type);
    const uint32_t len = uint32_t(payload.size());
    const uint8_t hdr[kFrameHeaderBytes] = {
        uint8_t(kFrameMagic & 0xFFu),         uint8_t((kFrameMagic >> 8) & 0xFFu),
        uint8_t(rawType & 0xFFu),             uint8_t((rawType >> 8) & 0xFFu),
        uint8_t(len & 0xFFu),                 uint8_t((len >> 8) & 0xFFu),
        uint8_t((len >> 16) & 0xFFu),         uint8_t((len >> 24) & 0xFFu),
    };
    sendBuf_.insert(sendBuf_.end(), hdr, hdr + kFrameHeaderBytes);
    sendBuf_.insert(sendBuf_.end(), payload.begin(), payload.end());
    return true;
}

bool TcpSocket::queueRawFrame(const uint8_t* frameData, size_t frameLen) {
    if (fd_ < 0 || state_ != SocketState::Connected) return false;
    if (frameLen == 0 || frameLen > kFrameHeaderBytes + kMaxFrameBytes) return false;
    const size_t pending = sendBuf_.size() - sendOffset_;
    if (pending + frameLen > kMaxSendBufferBytes) return false;
    sendBuf_.insert(sendBuf_.end(), frameData, frameData + frameLen);
    return true;
}

bool TcpSocket::flushSend() {
    if (fd_ < 0 || state_ != SocketState::Connected) return false;
    for (;;) {
        // Encrypted a little ahead of what the network takes, no more.
        while (tls_->ready() && sendOffset_ < sendBuf_.size() && wire_.size() - wireOffset_ < kWireAheadBytes) {
            const size_t n = std::min(sendBuf_.size() - sendOffset_, size_t(16384));
            if (!tls_->send(sendBuf_.data() + sendOffset_, n)) return fail("the encrypted connection broke");
            sendOffset_ += n;
            tls_->takeOutgoing(wire_);
        }
        tls_->takeOutgoing(wire_);
        if (wireOffset_ >= wire_.size()) break;
        const long long n = os::sendSome(fd_, wire_.data() + wireOffset_, wire_.size() - wireOffset_);
        if (n > 0) {
            wireOffset_ += size_t(n);
            compact(wire_, wireOffset_);
            continue;
        }
        const int err = n < 0 ? os::lastError() : 0;
        if (n < 0 && os::interrupted(err)) continue;
        if (n < 0 && os::wouldBlock(err)) break;
        return fail(n < 0 ? os::errorText(err) : "send failed");
    }
    compact(sendBuf_, sendOffset_);
    return true;
}

bool TcpSocket::pumpRecv(std::vector<Frame>& outFrames) {
    if (fd_ < 0 || state_ != SocketState::Connected) return false;

    uint8_t tmp[16384];
    bool ended = false;
    std::string broken;
    while (!ended && broken.empty()) {
        const long long n = os::receiveSome(fd_, tmp, sizeof(tmp));
        if (n > 0) {
            if (!tls_->receive(tmp, size_t(n), recvBuf_)) broken = "the other end does not speak the encrypted protocol";
            else if (recvBuf_.size() - recvOffset_ > kMaxRecvBufferBytes) broken = "receive buffer overflow";
            continue;
        }
        if (n == 0) {
            ended = true;
            break;
        }
        const int err = os::lastError();
        if (os::interrupted(err)) continue;
        if (os::wouldBlock(err)) break;
        broken = os::errorText(err);
    }

    // What came before the end is still read: a server says why it closes a connection just before.
    while (recvOffset_ < recvBuf_.size()) {
        MsgType type = MsgType::Hello;
        std::vector<uint8_t> payload;
        size_t consumed = 0;
        const FrameStatus st = tryDecodeFrame(recvBuf_.data() + recvOffset_, recvBuf_.size() - recvOffset_, type, payload, consumed);
        if (st == FrameStatus::NeedMoreData) break;
        if (st == FrameStatus::Invalid) return fail("invalid frame header");
        recvOffset_ += consumed;
        outFrames.push_back({type, std::move(payload)});
    }
    if (!broken.empty()) return fail(broken);
    if (ended) {
        close();
        return false;
    }
    compact(recvBuf_, recvOffset_);
    return flushSend();      // the two ends may still be agreeing on their keys
}

void TcpSocket::close() {
    if (fd_ >= 0) {
        os::closeSocket(fd_);
        fd_ = -1;
    }
    state_ = SocketState::Disconnected;
    tls_.reset();
    wire_.clear();
    wireOffset_ = 0;
    sendBuf_.clear();
    sendOffset_ = 0;
    recvBuf_.clear();
    recvOffset_ = 0;
}

TcpListener::~TcpListener() { close(); }

TcpListener::TcpListener(TcpListener&& o) noexcept : fd_(std::exchange(o.fd_, -1)), identity_(std::move(o.identity_)) {}

TcpListener& TcpListener::operator=(TcpListener&& o) noexcept {
    if (this != &o) {
        close();
        fd_ = std::exchange(o.fd_, -1);
        identity_ = std::move(o.identity_);
    }
    return *this;
}

bool TcpListener::listen(const std::string& host, uint16_t port, std::shared_ptr<const TlsIdentity> identity, std::string& error) {
    close();
    identity_ = std::move(identity);
    os::startSockets();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    const std::string portStr = std::to_string(port);
    const char* node = host.empty() ? nullptr : host.c_str();
    addrinfo* res = nullptr;
    const int gai = ::getaddrinfo(node, portStr.c_str(), &hints, &res);
    if (gai != 0) {
        error = std::string("getaddrinfo: ") + ::gai_strerror(gai);
        return false;
    }

    int lastErrno = 0;
    for (addrinfo* p = res; p; p = p->ai_next) {
        const int fd = os::openSocket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) {
            lastErrno = os::lastError();
            continue;
        }
        os::reuseAddress(fd);
        if (!configureSocket(fd)) {
            lastErrno = os::lastError();
            os::closeSocket(fd);
            continue;
        }
        if (os::bindAndListen(fd, p->ai_addr, p->ai_addrlen, 128)) {
            fd_ = fd;
            ::freeaddrinfo(res);
            return true;
        }
        lastErrno = os::lastError();
        os::closeSocket(fd);
    }

    ::freeaddrinfo(res);
    error = lastErrno ? os::errorText(lastErrno) : "listen failed";
    return false;
}

uint16_t TcpListener::localPort() const {
    return fd_ < 0 ? 0 : os::localPort(fd_);
}

std::optional<TcpSocket> TcpListener::acceptOne() {
    if (fd_ < 0) return std::nullopt;
    const int cfd = os::acceptOne(fd_);
    if (cfd >= 0) return TcpSocket::fromAcceptedFd(cfd, *identity_);
    return std::nullopt;
}

void TcpListener::close() {
    if (fd_ >= 0) {
        os::closeSocket(fd_);
        fd_ = -1;
    }
}

}  // namespace wx::net
