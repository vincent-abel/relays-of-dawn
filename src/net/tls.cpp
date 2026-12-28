#include "net/tls.h"

#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>

#include "core/paths.h"

namespace wx::net {

namespace {

template <auto Free>
struct Freed {
    template <typename T>
    void operator()(T* p) const { Free(p); }
};
void freeBio(BIO* b) { BIO_free_all(b); }
using KeyPtr = std::unique_ptr<EVP_PKEY, Freed<EVP_PKEY_free>>;
using CertPtr = std::unique_ptr<X509, Freed<X509_free>>;
using BioPtr = std::unique_ptr<BIO, Freed<freeBio>>;
using ContextPtr = std::unique_ptr<SSL_CTX, Freed<SSL_CTX_free>>;

SSL* sslOf(void* p) { return static_cast<SSL*>(p); }
BIO* bioOf(void* p) { return static_cast<BIO*>(p); }

std::string hex(const unsigned char* data, size_t length) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < length; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

bool unhex(const std::string& text, std::vector<unsigned char>& out) {
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1); };
    if (text.size() % 2 != 0) return false;
    out.clear();
    for (size_t i = 0; i < text.size(); i += 2) {
        const int high = digit(text[i]), low = digit(text[i + 1]);
        if (high < 0 || low < 0) return false;
        out.push_back(static_cast<unsigned char>(high * 16 + low));
    }
    return true;
}

std::string fingerprintOf(EVP_PKEY* key) {
    unsigned char* der = nullptr;
    const int length = i2d_PUBKEY(key, &der);
    if (length <= 0) return {};
    const std::string out = sha256Hex(std::string(reinterpret_cast<const char*>(der), size_t(length)));
    OPENSSL_free(der);
    return out;
}

// TLS sends a certificate, so the key gets one that it signs itself. The game looks at the key alone.
CertPtr certificateFor(EVP_PKEY* key) {
    CertPtr cert(X509_new());
    if (!cert) return nullptr;
    X509_set_version(cert.get(), 2);
    ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1);
    X509_gmtime_adj(X509_getm_notBefore(cert.get()), -24L * 3600L);
    X509_gmtime_adj(X509_getm_notAfter(cert.get()), 10L * 365L * 24L * 3600L);
    std::unique_ptr<X509_NAME, Freed<X509_NAME_free>> name(X509_NAME_new());
    if (!name || !X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("relays-of-dawn"), -1, -1, 0) ||
        !X509_set_subject_name(cert.get(), name.get()) || !X509_set_issuer_name(cert.get(), name.get()) ||
        !X509_set_pubkey(cert.get(), key) || !X509_sign(cert.get(), key, EVP_sha256())) {
        return nullptr;
    }
    return cert;
}

ContextPtr newContext(const SSL_METHOD* method) {
    ContextPtr context(SSL_CTX_new(method));
    if (context && !SSL_CTX_set_min_proto_version(context.get(), TLS1_3_VERSION)) context.reset();
    return context;
}

// 2^15 blocks of 8, once: about 32 MB.
constexpr uint64_t kScryptN = 1u << 15, kScryptR = 8, kScryptP = 1;
constexpr size_t kSaltBytes = 16, kHashBytes = 32;

bool scrypt(const std::string& password, const std::vector<unsigned char>& salt, uint64_t n, uint64_t r, uint64_t p, std::vector<unsigned char>& out) {
    out.assign(kHashBytes, 0);
    return EVP_PBE_scrypt(password.data(), password.size(), salt.data(), salt.size(), n, r, p, uint64_t(64) << 20, out.data(), out.size()) == 1;
}

}  // namespace

std::string sha256Hex(const std::string& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned length = 0;
    if (EVP_Digest(data.data(), data.size(), digest, &length, EVP_sha256(), nullptr) != 1) return {};
    return hex(digest, length);
}

std::string randomHex(size_t bytes) {
    std::vector<unsigned char> data(bytes);
    return RAND_bytes(data.data(), int(bytes)) == 1 ? hex(data.data(), bytes) : std::string();
}

std::string hashPassword(const std::string& password) {
    std::vector<unsigned char> salt(kSaltBytes), hash;
    if (RAND_bytes(salt.data(), int(salt.size())) != 1 || !scrypt(password, salt, kScryptN, kScryptR, kScryptP, hash)) return {};
    return "scrypt " + std::to_string(kScryptN) + " " + std::to_string(kScryptR) + " " + std::to_string(kScryptP) + " " +
           hex(salt.data(), salt.size()) + " " + hex(hash.data(), hash.size());
}

bool checkPassword(const std::string& password, const std::string& kept) {
    unsigned long long n = 0, r = 0, p = 0;
    char saltText[129] = {}, hashText[129] = {};
    if (std::sscanf(kept.c_str(), "scrypt %llu %llu %llu %128s %128s", &n, &r, &p, saltText, hashText) != 5) return false;
    std::vector<unsigned char> salt, expected, hash;
    if (!unhex(saltText, salt) || !unhex(hashText, expected) || expected.size() != kHashBytes) return false;
    return scrypt(password, salt, n, r, p, hash) && CRYPTO_memcmp(hash.data(), expected.data(), kHashBytes) == 0;
}

// ---- The key of a server -------------------------------------------------------------------------

TlsIdentity::~TlsIdentity() { SSL_CTX_free(static_cast<SSL_CTX*>(context_)); }

std::shared_ptr<TlsIdentity> TlsIdentity::load(const std::string& path, std::string& error) {
    KeyPtr key;
    std::error_code ec;
    const bool kept = !path.empty() && std::filesystem::exists(fsPath(path), ec);
    if (ec) {
        error = "cannot read " + path;
        return nullptr;
    }
    if (kept) {
        // One that cannot be read is left as it is: with another key, nobody would know the server.
        std::vector<uint8_t> text;
        if (!readWholeFile(path, text, error, 65536)) return nullptr;
        BioPtr bio(BIO_new_mem_buf(text.data(), int(text.size())));
        if (bio) key.reset(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr));
        if (!key) {
            error = path + " does not hold the key of a server";
            return nullptr;
        }
    } else {
        key.reset(EVP_EC_gen("P-256"));
        if (key && !path.empty()) {
            BioPtr bio(BIO_new(BIO_s_mem()));
            char* text = nullptr;
            if (!bio || !PEM_write_bio_PKCS8PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr)) {
                error = "cannot write the key of the server";
                return nullptr;
            }
            const long length = BIO_get_mem_data(bio.get(), &text);
            if (!writePrivateFile(path, std::string(text, size_t(length)))) {
                error = "cannot write " + path;
                return nullptr;
            }
        }
    }
    CertPtr cert = key ? certificateFor(key.get()) : nullptr;
    ContextPtr context = newContext(TLS_server_method());
    if (!cert || !context || SSL_CTX_use_certificate(context.get(), cert.get()) != 1 || SSL_CTX_use_PrivateKey(context.get(), key.get()) != 1) {
        ERR_clear_error();
        error = "cannot use the key of the server";
        return nullptr;
    }
    SSL_CTX_set_num_tickets(context.get(), 0);      // each connection starts afresh
    std::shared_ptr<TlsIdentity> identity(new TlsIdentity());
    identity->fingerprint_ = fingerprintOf(key.get());
    identity->context_ = context.release();
    return identity;
}

// ---- One connection ------------------------------------------------------------------------------

namespace {

bool begin(SSL_CTX* context, void*& ssl, void*& in, void*& out) {
    SSL* s = context ? SSL_new(context) : nullptr;
    BIO* i = BIO_new(BIO_s_mem());
    BIO* o = BIO_new(BIO_s_mem());
    if (!s || !i || !o) {
        SSL_free(s);
        BIO_free(i);
        BIO_free(o);
        return false;
    }
    SSL_set_bio(s, i, o);
    ssl = s;
    in = i;
    out = o;
    return true;
}

}  // namespace

std::unique_ptr<TlsSession> TlsSession::client() {
    // The key of the server is looked at by whoever connects, not against a list of authorities. That
    // the server has that key is checked by TLS all the same.
    static const ContextPtr context = newContext(TLS_client_method());
    std::unique_ptr<TlsSession> session(new TlsSession());
    if (!begin(context.get(), session->ssl_, session->in_, session->out_)) return nullptr;
    SSL_set_verify(sslOf(session->ssl_), SSL_VERIFY_NONE, nullptr);
    SSL_set_connect_state(sslOf(session->ssl_));
    session->advance();      // its first message
    return session;
}

std::unique_ptr<TlsSession> TlsSession::server(const TlsIdentity& identity) {
    std::unique_ptr<TlsSession> session(new TlsSession());
    if (!begin(static_cast<SSL_CTX*>(identity.context_), session->ssl_, session->in_, session->out_)) return nullptr;
    SSL_set_accept_state(sslOf(session->ssl_));
    return session;
}

TlsSession::~TlsSession() { SSL_free(sslOf(ssl_)); }

bool TlsSession::advance() {
    if (ready_) return true;
    ERR_clear_error();
    const int rc = SSL_do_handshake(sslOf(ssl_));
    if (rc == 1) {
        ready_ = true;
        return true;
    }
    return SSL_get_error(sslOf(ssl_), rc) == SSL_ERROR_WANT_READ;
}

bool TlsSession::receive(const uint8_t* data, size_t length, std::vector<uint8_t>& plain) {
    while (length > 0) {
        const int n = BIO_write(bioOf(in_), data, int(std::min<size_t>(length, 65536)));
        if (n <= 0) return false;
        data += n;
        length -= size_t(n);
    }
    if (!advance()) return false;
    if (!ready_) return true;
    uint8_t chunk[16384];
    for (;;) {
        ERR_clear_error();
        const int n = SSL_read(sslOf(ssl_), chunk, int(sizeof(chunk)));
        if (n <= 0) return SSL_get_error(sslOf(ssl_), n) == SSL_ERROR_WANT_READ;
        plain.insert(plain.end(), chunk, chunk + n);
    }
}

bool TlsSession::send(const uint8_t* data, size_t length) {
    if (!ready_) return false;
    while (length > 0) {
        ERR_clear_error();
        const int n = SSL_write(sslOf(ssl_), data, int(std::min<size_t>(length, 16384)));
        if (n <= 0) return false;
        data += n;
        length -= size_t(n);
    }
    return true;
}

void TlsSession::takeOutgoing(std::vector<uint8_t>& wire) {
    const size_t pending = BIO_ctrl_pending(bioOf(out_));
    if (pending == 0) return;
    const size_t at = wire.size();
    wire.resize(at + pending);
    const int n = BIO_read(bioOf(out_), wire.data() + at, int(pending));
    wire.resize(at + size_t(std::max(n, 0)));
}

std::string TlsSession::peerFingerprint() const {
    if (!ready_) return {};
    const CertPtr cert(SSL_get1_peer_certificate(sslOf(ssl_)));
    EVP_PKEY* key = cert ? X509_get0_pubkey(cert.get()) : nullptr;
    return key ? fingerprintOf(key) : std::string();
}

}  // namespace wx::net
