#pragma once

#include "remote_audio.hpp"
#include "remote_incoming_frames.hpp"
#include "transfer.hpp"

#include <windows.h>

namespace fw3::transfer::remote {

// These notifications describe the live host, not the frame currently being
// presented. Handle them on the reader, even when the video queue is full.
class ViewerFeedback {
public:
    static constexpr UINT cursorChanged = WM_APP + 3;
    static constexpr UINT inputStatusChanged = WM_APP + 7;

    ViewerFeedback(HWND window, bool cursor, bool audio, bool game)
        : target_(window), cursor_(cursor), audio_(audio), game_(game) {}

    template<class Stream, class PlayAudio, class SetGamepad>
    void read(Stream& stream, IncomingFrames& incoming, std::stop_token stop, PlayAudio&& playAudio,
              std::atomic<AudioState>& hostAudio, SetGamepad&& setGamepad) {
        std::vector<char> data, video;
        const auto buffer = incoming.buffer_selector(data, video);
        while (!stop.stop_requested()) {
            const auto type = stream.receive(data, nullptr, buffer);
            if (type == Message::audioSamples) {
                playAudio(data);
                continue;
            }
            if (type != Message::timedFrame && dispatch(type, data, hostAudio, setGamepad)) continue;
            auto& message = type == Message::timedFrame ? video : data;
            if (!incoming.push({type, std::chrono::steady_clock::now(), std::move(message)}, stop)) return;
        }
    }

    template<class SetGamepad>
    bool dispatch(Message type, std::span<const char> bytes, std::atomic<AudioState>& hostAudio,
                  SetGamepad&& setGamepad) {
        switch (type) {
        case Message::cursorShape:
            if (!cursor_ || !valid(bytes, CursorShape::hidden))
                throw Error{L"상대 PC가 올바르지 않은 포인터 모양을 보냈습니다."};
            post(cursorChanged, bytes.front(), lastCursor_);
            return true;
        case Message::inputStatus:
            if (!valid(bytes, InputStatus::rejected))
                throw Error{L"상대 PC가 올바르지 않은 입력 상태를 보냈습니다."};
            post(inputStatusChanged, bytes.front(), lastInput_);
            return true;
        case Message::audioStatus:
            if (!audio_ || !valid(bytes, AudioState::unavailable))
                throw Error{L"상대 PC가 올바르지 않은 오디오 상태를 보냈습니다."};
            hostAudio.store(static_cast<AudioState>(bytes.front()));
            return true;
        case Message::gamepadStatus:
            if (!game_ || !valid(bytes, 1))
                throw Error{L"상대 PC가 올바르지 않은 게임패드 상태를 보냈습니다."};
            setGamepad(bytes.front() == 1);
            return true;
        default:
            return false;
        }
    }

private:
    static bool valid(std::span<const char> bytes, auto last) {
        return bytes.size() == 1 && static_cast<unsigned char>(bytes.front()) <= static_cast<unsigned char>(last);
    }

    void post(UINT message, unsigned char value, int& previous) {
        if (value != previous && PostMessageW(target_, message, value, 0)) previous = value;
    }

    HWND target_;
    bool cursor_, audio_, game_;
    int lastCursor_{-1}, lastInput_{-1};
};

} // namespace fw3::transfer::remote
