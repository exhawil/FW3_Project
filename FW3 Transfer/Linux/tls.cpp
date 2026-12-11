#include "host.hpp"
#include "video_lane.hpp"
#include "../remote_screen_protocol.hpp"

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>

#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/pem.h>
#include <openssl/rand.h>

namespace fw3::transfer::linux_host {
namespace {

using PublicKey = std::array<char, 72>;
using Nonce = std::array<char, 16>;
using Signature = std::array<char, 64>;
using Digest = std::array<unsigned char, 32>;
constexpr std::array<char, 8> keyHeader{'E', 'C', 'S', '1', 32, 0, 0, 0};

std::array<char, 5> packet_header(Message type, std::size_t length) {
    return {static_cast<char>(type), static_cast<char>(length), static_cast<char>(length >> 8),
            static_cast<char>(length >> 16), static_cast<char>(length >> 24)};
}

void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

PublicKey public_key(EVP_PKEY* key) {
    PublicKey result{};
    std::ranges::copy(keyHeader, result.begin());
    std::array<unsigned char, 65> point{};
    std::size_t size{};
    require(EVP_PKEY_get_octet_string_param(key, OSSL_PKEY_PARAM_PUB_KEY,
            point.data(), point.size(), &size) == 1 && size == point.size() && point.front() == 4,
            "Invalid P-256 public key");
    std::memcpy(result.data() + keyHeader.size(), point.data() + 1, point.size() - 1);
    return result;
}

Key import_key(const PublicKey& key) {
    require(std::ranges::equal(keyHeader, std::span(key).first(keyHeader.size())), "Invalid viewer public key");
    std::array<unsigned char, 65> point{4};
    std::memcpy(point.data() + 1, key.data() + keyHeader.size(), point.size() - 1);
    char group[] = "prime256v1";
    OSSL_PARAM params[]{
        OSSL_PARAM_construct_utf8_string(OSSL_PKEY_PARAM_GROUP_NAME, group, 0),
        OSSL_PARAM_construct_octet_string(OSSL_PKEY_PARAM_PUB_KEY, point.data(), point.size()),
        OSSL_PARAM_construct_end()
    };
    Handle<EVP_PKEY_CTX, EVP_PKEY_CTX_free> context(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
    EVP_PKEY* result{};
    require(context && EVP_PKEY_fromdata_init(context.get()) == 1 &&
            EVP_PKEY_fromdata(context.get(), &result, EVP_PKEY_PUBLIC_KEY, params) == 1, "Invalid viewer key");
    return Key(result);
}

std::string fingerprint(const PublicKey& key) {
    Digest hash{};
    require(EVP_Digest(key.data(), key.size(), hash.data(), nullptr, EVP_sha256(), nullptr) == 1,
            "Cannot hash the public key");
    constexpr std::string_view hex = "0123456789abcdef";
    std::string result;
    result.reserve(hash.size() * 2);
    for (auto byte : hash) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

Signature sign(EVP_PKEY* key, std::string_view data) {
    Handle<EVP_MD_CTX, EVP_MD_CTX_free> context(EVP_MD_CTX_new());
    std::array<unsigned char, 80> der{};
    std::size_t size = der.size();
    require(context && EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key) == 1 &&
            EVP_DigestSign(context.get(), der.data(), &size,
                           reinterpret_cast<const unsigned char*>(data.data()), data.size()) == 1,
            "Cannot sign the TLS-bound proof");
    const auto* cursor = der.data();
    Handle<ECDSA_SIG, ECDSA_SIG_free> parsed(d2i_ECDSA_SIG(nullptr, &cursor, size));
    Signature raw{};
    const BIGNUM *r{}, *s{};
    if (parsed) ECDSA_SIG_get0(parsed.get(), &r, &s);
    require(parsed && BN_bn2binpad(r, reinterpret_cast<unsigned char*>(raw.data()), 32) == 32 &&
            BN_bn2binpad(s, reinterpret_cast<unsigned char*>(raw.data()) + 32, 32) == 32,
            "Cannot encode the signature");
    return raw;
}

bool verify(EVP_PKEY* key, std::string_view data, const Signature& raw) {
    Handle<ECDSA_SIG, ECDSA_SIG_free> signature(ECDSA_SIG_new());
    const auto* bytes = reinterpret_cast<const unsigned char*>(raw.data());
    Handle<BIGNUM, BN_free> r(BN_bin2bn(bytes, 32, nullptr)), s(BN_bin2bn(bytes + 32, 32, nullptr));
    if (!signature || !r || !s || !ECDSA_SIG_set0(signature.get(), r.get(), s.get())) return false;
    r.release();
    s.release();
    std::array<unsigned char, 80> der{};
    auto* cursor = der.data();
    const auto size = i2d_ECDSA_SIG(signature.get(), &cursor);
    Handle<EVP_MD_CTX, EVP_MD_CTX_free> context(EVP_MD_CTX_new());
    return size > 0 && context && EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key) == 1 &&
        EVP_DigestVerify(context.get(), der.data(), size,
                         reinterpret_cast<const unsigned char*>(data.data()), data.size()) == 1;
}

Key read_key(const std::filesystem::path& path) {
    Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (fd.get() < 0 && errno == ENOENT) return {};
    struct stat info{};
    require(fd.get() >= 0 && fstat(fd.get(), &info) == 0 && S_ISREG(info.st_mode) &&
            info.st_uid == geteuid() && (info.st_mode & 0077) == 0, "Identity key must be a private regular file");
    Handle<BIO, BIO_free> input(BIO_new_fd(fd.get(), BIO_NOCLOSE));
    Key key(input ? PEM_read_bio_PrivateKey(input.get(), nullptr, nullptr, nullptr) : nullptr);
    char group[32]{};
    require(key && EVP_PKEY_get_group_name(key.get(), group, sizeof(group), nullptr) == 1 &&
            (std::string_view(group) == "prime256v1" || std::string_view(group) == "P-256"),
            "Invalid FW3 Transfer identity key");
    return key;
}
}

std::filesystem::path data_directory() {
    const auto* data = std::getenv("XDG_DATA_HOME");
    const auto* home = std::getenv("HOME");
    require((data && *data) || (home && *home), "Set XDG_DATA_HOME or HOME");
    const auto root = (data && *data ? std::filesystem::path(data) :
                       std::filesystem::path(home) / ".local/share") / "fw3-transfer";
    std::filesystem::create_directories(root.parent_path());
    if (mkdir(root.c_str(), 0700) < 0 && errno != EEXIST)
        throw std::runtime_error("Could not create the FW3 Transfer data directory");
    struct stat info{};
    require(lstat(root.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
            (info.st_mode & 0022) == 0, "FW3 Transfer data directory must be owned by the current user");
    return root;
}

Key load_identity() {
    const auto root = data_directory();
    const auto path = root / "remote-identity.pem";
    if (auto key = read_key(path)) return key;
    Key key(EVP_EC_gen("prime256v1"));
    require(static_cast<bool>(key), "Cannot create FW3 Transfer key");
    auto temporary = (root / ".identity.XXXXXX").string();
    Fd file(mkostemp(temporary.data(), O_CLOEXEC));
    require(file.get() >= 0, "Cannot create a temporary identity file");
    Handle<BIO, BIO_free> output(BIO_new_fd(file.get(), BIO_NOCLOSE));
    const bool saved = output && PEM_write_bio_PrivateKey(output.get(), key.get(), nullptr, nullptr, 0,
                                                         nullptr, nullptr) == 1 &&
                      BIO_flush(output.get()) == 1 && fsync(file.get()) == 0;
    const int linked = saved ? link(temporary.c_str(), path.c_str()) : -1;
    const int linkError = errno;
    unlink(temporary.c_str());
    require(saved && (linked == 0 || linkError == EEXIST), "Cannot save FW3 Transfer key");
    return linked == 0 ? std::move(key) : read_key(path);
}

bool valid_fingerprint(std::string_view value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

std::string fingerprint(EVP_PKEY* key) { return fingerprint(public_key(key)); }


TlsContext make_tls_context(EVP_PKEY* key) {
    TlsContext context(SSL_CTX_new(TLS_server_method()));
    Handle<X509, X509_free> certificate(X509_new());
    require(context && certificate && SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION) == 1 &&
            SSL_CTX_set_max_proto_version(context.get(), TLS1_2_VERSION) == 1 &&
            X509_set_version(certificate.get(), 2) == 1 &&
            ASN1_INTEGER_set(X509_get_serialNumber(certificate.get()), 1) == 1 &&
            X509_gmtime_adj(X509_getm_notBefore(certificate.get()), -60) &&
            X509_gmtime_adj(X509_getm_notAfter(certificate.get()), 86400) &&
            X509_set_pubkey(certificate.get(), key) == 1, "Cannot initialize the TLS certificate");
    auto* name = X509_get_subject_name(certificate.get());
    const auto* commonName = reinterpret_cast<const unsigned char*>("FW3 Transfer");
    require(name && X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, commonName, -1, -1, 0) == 1 &&
            X509_set_issuer_name(certificate.get(), name) == 1 &&
            X509_sign(certificate.get(), key, EVP_sha256()) > 0 &&
            SSL_CTX_use_certificate(context.get(), certificate.get()) == 1 &&
            SSL_CTX_use_PrivateKey(context.get(), key) == 1, "Cannot configure TLS");
    SSL_CTX_set_options(context.get(), SSL_OP_NO_RENEGOTIATION | SSL_OP_NO_TICKET);
    return context;
}

Connection::Connection(SSL_CTX* context, Fd socket)
    : socket_(std::move(socket)), tls_(SSL_new(context)) {
    require(tls_ && SSL_set_fd(tls_.get(), fd()) == 1, "Cannot open TLS connection");
    const auto deadline = Clock::now() + 8s;
    while (!stopping) {
        const auto result = SSL_accept(tls_.get());
        if (result == 1) return;
        wait(result, deadline);
    }
    throw std::runtime_error("Host stopped");
}

Connection::~Connection() = default;

void Connection::wait(int result, Clock::time_point deadline) {
    const auto error = SSL_get_error(tls_.get(), result);
    if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
        throw std::runtime_error("TLS connection closed");
    pollfd event{fd(), static_cast<short>(error == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT), 0};
    while (!stopping && Clock::now() < deadline) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        const auto ready = poll(&event, 1, static_cast<int>(std::max<std::int64_t>(1, remaining)));
        if (ready > 0) return;
        if (ready < 0 && errno != EINTR) break;
    }
    throw std::runtime_error(stopping ? "Host stopped" : "TLS operation timed out");
}

void Connection::read(std::span<char> data) {
    const auto deadline = Clock::now() + 8s;
    while (!data.empty() && !stopping) {
        std::size_t read{};
        if (SSL_read_ex(tls_.get(), data.data(), data.size(), &read) == 1) data = data.subspan(read);
        else wait(0, deadline);
    }
    require(data.empty(), "Host stopped");
}

void Connection::write(std::span<const char> data) {
    const auto deadline = Clock::now() + 8s;
    while (!data.empty() && !stopping) {
        std::size_t wrote{};
        if (SSL_write_ex(tls_.get(), data.data(), data.size(), &wrote) == 1) data = data.subspan(wrote);
        else wait(0, deadline);
    }
    require(data.empty(), "Host stopped");
}

bool Connection::pending() const { return SSL_pending(tls_.get()) > 0; }

Dimensions Connection::authenticate(EVP_PKEY* identity, std::span<const std::string_view> viewers) {
    std::array<char, remote::screenProtocols.back().size()> version{};
    PublicKey client{};
    Nonce clientNonce{}, hostNonce{};
    std::array<char, 5> offer{};
    read(version);
    const std::string_view protocol(version.data(), version.size());
    require(protocol == remote::screenProtocols.back(),
            "Only the current-screen protocol is supported");
    read(client);
    const auto clientId = fingerprint(client);
    const auto viewerKey = import_key(client);
    read(clientNonce);
    read(offer);
    const std::array<char, 1> accepted{static_cast<char>(
        static_cast<unsigned char>(offer[4]) & (remote::audioCapability | remote::sourceFpsCapability |
                                               remote::videoDatagramCapability))};
    datagramOffered_ = (static_cast<unsigned char>(accepted[0]) & remote::videoDatagramCapability) != 0;
    const auto width = read16(offer);
    fps_ = (width & remote::halfRateWidthFlag) ? 30 : 60;
    const Dimensions requested{width & ~remote::halfRateWidthFlag, read16(std::span(offer).subspan(2))};
    require(requested.width >= 320 && requested.width <= 3840 && requested.height >= 200 &&
            requested.height <= 2160 && !(requested.width % 2) && !(requested.height % 2),
            "Invalid screen dimensions");
    Digest binding{};
    unsigned bindingSize{};
    require(X509_digest(SSL_get_certificate(tls_.get()), EVP_sha256(), binding.data(), &bindingSize) == 1 &&
            bindingSize == binding.size() &&
            RAND_bytes(reinterpret_cast<unsigned char*>(hostNonce.data()), hostNonce.size()) == 1,
            "Cannot initialize the pairing proof");
    const auto hostKey = public_key(identity);
    const auto proof = [&](std::string_view role) {
        std::string data(protocol);
        data += role;
        data.append(reinterpret_cast<const char*>(binding.data()), binding.size());
        for (std::span<const char> fields : {std::span<const char>(client), std::span<const char>(hostKey),
                std::span<const char>(clientNonce), std::span<const char>(hostNonce),
                std::span<const char>(offer), std::span<const char>(accepted)})
            data.append(fields.data(), fields.size());
        return data;
    };
    const auto hostProof = sign(identity, proof("host"));
    std::array<char, hostKey.size() + hostNonce.size() + accepted.size() + hostProof.size()> reply{};
    auto* next = std::ranges::copy(hostKey, reply.begin()).out;
    next = std::ranges::copy(hostNonce, next).out;
    next = std::ranges::copy(accepted, next).out;
    std::ranges::copy(hostProof, next);
    write(reply);
    Signature signature{};
    read(signature);
    require(verify(viewerKey.get(), proof("viewer"), signature), "Viewer proof verification failed");
    if (std::ranges::find(viewers, clientId) == viewers.end()) {
        send(Message::denied);
        throw std::runtime_error("The connecting viewer is not paired");
    }
    return requested;
}

void Connection::send(Message type, std::span<const char> payload) {
    if (type == Message::keepAlive && video_) video_->checkpoint();
    std::array<char, 5 + remote::audioPacketBytes> packet;
    require(payload.size() <= packet.size() - 5, "Invalid control packet size");
    const auto end = std::ranges::copy(packet_header(type, payload.size()), packet.begin()).out;
    std::ranges::copy(payload, end);
    write(std::span(packet).first(5 + payload.size()));
}

void Connection::send_frame(std::span<const char> payload, const remote::TimedFrameHeader& timing) {
    require(!payload.empty() && payload.size() <= remote::maximumFrame, "Invalid encoded frame size");
    if (video_) {
        video_->send(payload, timing);
        return;
    }
    constexpr auto prefix = 5 + sizeof(timing);
    // Fill the first TLS record with the header and video together.
    std::array<char, SSL3_RT_MAX_PLAIN_LENGTH> packet;
    const auto end = std::ranges::copy(packet_header(Message::timedFrame, sizeof(timing) + payload.size()),
                                       packet.begin()).out;
    std::memcpy(end, &timing, sizeof(timing));
    const auto count = std::min(payload.size(), packet.size() - prefix);
    std::memcpy(packet.data() + prefix, payload.data(), count);
    write(std::span(packet).first(prefix + count));
    if (count < payload.size()) write(payload.subspan(count));
}

void Connection::configure_video_transport() {
    if (!datagramOffered_) return;
    namespace wire = remote::video_datagram;
    wire::Key key{};
    if (RAND_bytes(key.data(), static_cast<int>(key.size())) == 1) video_ = VideoLane::bind_to(fd(), key);
    auto offer = wire::make_offer(video_ ? video_->port() : 0, key);
    OPENSSL_cleanse(key.data(), key.size());
    write(offer);
    OPENSSL_cleanse(offer.data(), offer.size());
    char ready{};
    read({&ready, 1});
    if (ready != 1 || !video_ || !video_->accept()) video_.reset();
    ready = static_cast<char>(video_ != nullptr);
    write({&ready, 1});
    read({&ready, 1});
    if (ready != 1) video_.reset();
}

bool Connection::video_needs_key_frame() { return video_ && video_->needs_key_frame(); }
int Connection::video_feedback_fd() const noexcept { return video_ ? video_->fd() : -1; }

Message Connection::receive(std::vector<char>& payload) {
    std::array<char, 5> header{};
    read(header);
    const auto type = static_cast<Message>(header[0]);
    const auto size = read16(std::span(header).subspan(1));
    unsigned expected{};
    switch (type) {
    case Message::pointer: expected = 4; break;
    case Message::wheel:
    case Message::key: expected = 3; break;
    case Message::button:
    case Message::mediaKey: expected = 2; break;
    case Message::videoRate:
    case Message::sourceFps:
    case Message::audioControl: expected = 1; break;
    case Message::linuxText:
        require(size > 0 && size <= 1024, "Invalid remote text length");
        expected = size;
        break;
    case Message::keepAlive:
    case Message::release: break;
    default: throw std::runtime_error("Unexpected viewer message");
    }
    require(size == expected && !header[3] && !header[4], "Invalid viewer message length");
    payload.resize(size);
    read(payload);
    if (type == Message::audioControl) require(payload[0] == 0 || payload[0] == 1, "Invalid audio control");
    if (type == Message::linuxText) require(payload[0] == 0 || payload[0] == 1, "Invalid remote text action");
    return type;
}

} // namespace fw3::transfer::linux_host
