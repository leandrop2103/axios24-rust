#include "midi.hpp"

#include <windows.h>
#include <mmsystem.h>

#include <cstdio>

namespace axios24 {

namespace {

std::string wide_to_utf8_midi(const wchar_t* wstr) {
    if (!wstr || !wstr[0]) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

void CALLBACK midi_in_proc(
    HMIDIIN /*hMidiIn*/,
    UINT wMsg,
    DWORD_PTR dwInstance,
    DWORD_PTR dwParam1,
    DWORD_PTR /*dwParam2*/
) {
    if (wMsg == MIM_DATA && dwInstance != 0) {
        auto* qbox = reinterpret_cast<MidiControllerEngine::QueueBox*>(dwInstance);
        MidiMsg msg;
        msg.status = static_cast<uint8_t>(dwParam1 & 0xFFu);
        msg.data1 = static_cast<uint8_t>((dwParam1 >> 8) & 0xFFu);
        msg.data2 = static_cast<uint8_t>((dwParam1 >> 16) & 0xFFu);
        std::lock_guard<std::mutex> lk(qbox->mtx);
        if (qbox->q.size() < 512) {
            qbox->q.push_back(msg);
        }
    }
}

} // namespace

std::string MidiBinding::label() const {
    char buf[96];
    std::snprintf(
        buf,
        sizeof(buf),
        "Ch%u %s #%u -> ID %zu (%s)",
        static_cast<unsigned>(channel + 1),
        is_note ? "Note" : "CC",
        static_cast<unsigned>(number),
        target_flat_id,
        is_mute ? "Mute" : "Fader"
    );
    return buf;
}

std::vector<std::string> list_midi_input_devices() {
    std::vector<std::string> list;
    UINT count = midiInGetNumDevs();
    for (UINT i = 0; i < count; ++i) {
        MIDIINCAPSW caps{};
        if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
            list.push_back(wide_to_utf8_midi(caps.szPname));
        }
    }
    return list;
}

MidiControllerEngine::MidiControllerEngine() {
    available_devices = list_midi_input_devices();
}

MidiControllerEngine::~MidiControllerEngine() {
    disconnect();
}

void MidiControllerEngine::refresh_devices() {
    available_devices = list_midi_input_devices();
    if (selected_idx >= available_devices.size()) {
        selected_idx = 0;
    }
}

bool MidiControllerEngine::connect(size_t idx, std::string& out_msg) {
    disconnect();
    refresh_devices();
    if (idx >= available_devices.size()) {
        out_msg = "Nenhum controlador MIDI USB encontrado.";
        return false;
    }

    std::string name = available_devices[idx];
    auto box = std::make_unique<QueueBox>();
    HMIDIIN hmi = nullptr;
    MMRESULT res = midiInOpen(
        &hmi,
        static_cast<UINT>(idx),
        reinterpret_cast<DWORD_PTR>(&midi_in_proc),
        reinterpret_cast<DWORD_PTR>(box.get()),
        CALLBACK_FUNCTION
    );
    if (res != MMSYSERR_NOERROR || !hmi) {
        out_msg = "Erro ao abrir porta MIDI '" + name + "' (código " + std::to_string(res) + ")";
        return false;
    }

    midiInStart(hmi);
    handle_ = reinterpret_cast<void*>(hmi);
    qbox_ = std::move(box);
    connected_name = name;
    selected_idx = idx;
    out_msg = name;
    return true;
}

void MidiControllerEngine::disconnect() {
    if (handle_ != nullptr) {
        auto hmi = reinterpret_cast<HMIDIIN>(handle_);
        midiInStop(hmi);
        midiInClose(hmi);
        handle_ = nullptr;
    }
    qbox_.reset();
    connected_name.reset();
}

std::vector<MidiMsg> MidiControllerEngine::poll_messages() {
    std::vector<MidiMsg> msgs;
    if (qbox_) {
        std::lock_guard<std::mutex> lk(qbox_->mtx);
        while (!qbox_->q.empty()) {
            msgs.push_back(qbox_->q.front());
            qbox_->q.pop_front();
        }
    }
    return msgs;
}

} // namespace axios24
