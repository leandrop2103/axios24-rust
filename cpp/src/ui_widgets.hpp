#pragma once
#include "imgui.h"
#include "model.hpp"

#include <array>
#include <string>

namespace axios24::ui {

inline constexpr ImU32 rgba(int r, int g, int b, int a = 255) {
    return IM_COL32(r, g, b, a);
}
inline int col_r(ImU32 c) { return static_cast<int>((c >> IM_COL32_R_SHIFT) & 0xFF); }
inline int col_g(ImU32 c) { return static_cast<int>((c >> IM_COL32_G_SHIFT) & 0xFF); }
inline int col_b(ImU32 c) { return static_cast<int>((c >> IM_COL32_B_SHIFT) & 0xFF); }
inline ImU32 with_alpha(ImU32 c, int a) { return rgba(col_r(c), col_g(c), col_b(c), a); }
inline ImVec4 to_vec4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

extern const std::array<ImU32, 32> STRIP_PALETTE;
extern const std::array<ImU32, 9> EQ_BAND_COLORS;

// Font size helper (egui points -> ImGui pixels)
float fs(float egui_size);
void add_text_aligned(ImDrawList* dl, ImVec2 pos, float align_x, float align_y, const char* text, ImU32 col, float size);
ImVec2 calc_text(const char* text, float size);
float consume_wheel_on_hovered_item();

std::string format_freq(float freq);
std::string format_fader_db(float db);

bool draw_interactive_peq_graph(Axios24State& state, uint8_t group, size_t ch, ImVec2 size);
bool draw_mini_eq_thumbnail(const char* id, const Axios24State& state, uint8_t group, size_t ch, ImVec2 size, const char* tooltip = nullptr);
void draw_geq_response_graph(const std::array<float, 31>& gains_db, bool enabled, ImVec2 size);
bool draw_gate_curve_graph(const char* id, float& threshold_db, bool enabled, float input_meter_db, ImVec2 size);
bool draw_comp_curve_graph(const char* id, float& threshold_db, float ratio, float gain_db, bool enabled, float input_meter_db, ImVec2 size);
bool draw_rotary_knob(const char* id_label, float& val, float min, float max, float default_val,
                      const char* value_text, ImU32 accent, float diameter, const char* tooltip = nullptr);

float db_to_fader_norm(float db, float max_db);
float fader_norm_to_db(float norm, float max_db);
bool draw_console_fader_and_meter(const char* id, float& db, float max_db, float meter_db, ImU32 accent, float width, float height);
bool draw_pill_button(const char* label, bool active, ImU32 active_bg, ImVec2 size, const char* tooltip = nullptr);
bool draw_egui_slider(const char* id, float& val, float min_v, float max_v, float width, float reset_val = 0.0f,
                      const char* right_text = nullptr, const char* tooltip = nullptr, float height = 18.0f);
void draw_vsep(float row_height = 20.0f, bool dark = true);
void draw_row_label(const char* text, ImU32 col, float row_height = 20.0f, float font_pt = 10.5f);
bool draw_horizontal_gain_bar(const char* id, float& gain_db, float width, bool text_is_light);
void draw_color_palette_grid(Axios24State& state, SelectedChannel sel, int cols, float swatch_size);
void draw_channel_strip(Axios24State& state, SelectedChannel sel, float strip_w, float strip_height, bool is_master_section);
void channel_context_menu_body(Axios24State& state, SelectedChannel sel);

} // namespace axios24::ui
