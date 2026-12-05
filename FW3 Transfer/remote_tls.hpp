#pragma once

#include <array>
#include <functional>
#include <memory>
#include <span>

namespace fw3::transfer::remote {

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
    void read(std::span<char> bytes);
    void write(std::span<const char> bytes);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace fw3::transfer::remote
