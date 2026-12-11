#pragma once
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace axios24 {

struct MidiMsg {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;

    uint8_t kind() const { return static_cast<uint8_t>(status & 0xF0u); }
    uint8_t channel() const { return static_cast<uint8_t>(status & 0x0Fu); }
};

struct MidiBinding {
    uint8_t channel = 0;
    bool is_note = false;
    uint8_t number = 0;
    size_t target_flat_id = 0;
    bool is_mute = false;

    std::string label() const;
};

std::vector<std::string> list_midi_input_devices();

class MidiControllerEngine {
public:
    std::optional<std::string> connected_name;
    std::vector<std::string> available_devices;
    size_t selected_idx = 0;
    std::vector<MidiBinding> bindings;
    std::optional<std::pair<size_t, bool>> learn_target;
    std::string last_event_label = "Nenhum evento MIDI recebido";

    MidiControllerEngine();
    ~MidiControllerEngine();

    void refresh_devices();
    bool connect(size_t idx, std::string& out_msg);
    void disconnect();
    std::vector<MidiMsg> poll_messages();

    struct QueueBox {
        std::mutex mtx;
        std::deque<MidiMsg> q;
    };

private:
    void* handle_ = nullptr; // HMIDIIN
    std::unique_ptr<QueueBox> qbox_;
};

} // namespace axios24
