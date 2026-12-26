#pragma once

#include <array>
#include <cstddef>
#include <utility>

// Keep a short look-back for VAD latency. During long pauses send only a
// periodic frame; do not let silence occupy the Wi-Fi queue ahead of speech.
template <typename Packet, unsigned FrameMs>
class SpeechUplink {
public:
    void Reset(bool enabled) {
        enabled_ = enabled;
        history_ = {};
        count_ = 0;
        head_ = 0;
        tail_ = 0;
        quiet_ = 0;
    }

    template <typename Send>
    void Push(Packet packet, bool speech, Send send) {
        if (!enabled_) {
            send(std::move(packet));
            return;
        }
        if (speech || tail_) {
            while (count_) {
                send(TakeOldest());
            }
            // The server needs continuous trailing silence to finish a turn.
            tail_ = speech ? (1200 + FrameMs - 1) / FrameMs : tail_ - 1;
            quiet_ = 0;
            send(std::move(packet));
            return;
        }
        if (count_ == history_.size()) {
            auto oldest = TakeOldest();
            if (++quiet_ >= (900 + FrameMs - 1) / FrameMs) {
                send(std::move(oldest));
                quiet_ = 0;
            }
        }
        history_[(head_ + count_) % history_.size()] = std::move(packet);
        ++count_;
    }

private:
    Packet TakeOldest() {
        auto packet = std::move(history_[head_]);
        head_ = (head_ + 1) % history_.size();
        --count_;
        return packet;
    }

    std::array<Packet, (180 + FrameMs - 1) / FrameMs> history_{};
    size_t count_ = 0;
    size_t head_ = 0;
    unsigned tail_ = 0;
    unsigned quiet_ = 0;
    bool enabled_ = false;
};
