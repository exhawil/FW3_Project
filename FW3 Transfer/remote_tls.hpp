#pragma once

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <stdexcept>

namespace fw3::transfer::remote {

struct TlsPeerClosed : std::runtime_error {
    TlsPeerClosed() : std::runtime_error("Remote peer closed its TLS session") {}
};

class TlsStream {
public:
    using Reader = std::function<std::size_t(std::span<char>)>;
    using Writer = std::function<void(std::span<const char>)>;
    using Binding = std::array<char, 32>;

    TlsStream(Reader read, Writer write, bool server);
    ~TlsStream();
    TlsStream(const TlsStream&) = delete;
    TlsStream& operator=(const TlsStream&) = delete;

    [[nodiscard]] const Binding& binding() const;
    [[nodiscard]] bool buffered() const noexcept;
    // Borrow authenticated plaintext until the next read on this stream.
    [[nodiscard]] std::span<const char> read_view(std::size_t limit);
    std::size_t read_some(std::span<char> bytes);
    void read(std::span<char> bytes);
    enum class Batch { normal, background };
    void write(std::span<const char> bytes, std::span<const char> tail = {}, Batch batch = Batch::normal);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
