#pragma once
#include "imgui.h"
#include "imgui_stdlib.h"
#include <string>

namespace axios24::ui {

inline bool input_text_std(const char* label, std::string& str, ImGuiInputTextFlags flags = 0) {
    return ImGui::InputText(label, &str, flags);
}

inline bool input_text_hint_std(const char* label, const char* hint, std::string& str, ImGuiInputTextFlags flags = 0) {
    return ImGui::InputTextWithHint(label, hint, &str, flags);
}

} // namespace axios24::ui
