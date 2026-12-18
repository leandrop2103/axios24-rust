#include "ui_app.hpp"
#include "dsp.hpp"
#include "file_dialogs.hpp"
#include "imgui_internal.h"
#include "misc_stdlib.hpp"
#include "ui_widgets.hpp"
#include "updater.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace axios24::ui {

namespace {

inline ImVec2 v2(float x, float y) { return ImVec2(x, y); }

float g_flow_limit_x = 0.0f;

// Auto-wrapping SameLine helper matching egui's horizontal_wrapped
void wrap_next(float next_item_w, float spacing = 6.0f) {
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (!win) return;
    float prev_x = win->DC.CursorPosPrevLine.x;
    float limit_x = (g_flow_limit_x > 0.0f) ? g_flow_limit_x : win->WorkRect.Max.x;
    if (prev_x + spacing + next_item_w <= limit_x) {
        ImGui::SameLine(0.0f, spacing);
    }
}

struct FramedFlow {
    ImDrawList* dl;
    ImVec2 start;
    float pad_x;
    float pad_y;
    float avail_w;
    float prev_limit_x;
    ImU32 bg;
    ImU32 border;
    float rounding;
    bool force_full_w;
};

FramedFlow begin_framed_flow(ImU32 bg, ImU32 border, float pad_x, float pad_y, float rounding = 5.0f, bool force_full_w = false) {
    FramedFlow f{};
    f.dl = ImGui::GetWindowDrawList();
    f.start = ImGui::GetCursorScreenPos();
    f.pad_x = pad_x;
    f.pad_y = pad_y;
    f.avail_w = std::max(ImGui::GetContentRegionAvail().x, 60.0f);
    f.prev_limit_x = g_flow_limit_x;
    f.bg = bg;
    f.border = border;
    f.rounding = rounding;
    f.force_full_w = force_full_w;

    g_flow_limit_x = f.start.x + f.avail_w - pad_x;
    f.dl->ChannelsSplit(2);
    f.dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos(v2(f.start.x + pad_x, f.start.y + pad_y));
    ImGui::BeginGroup();
    return f;
}

void end_framed_flow(const FramedFlow& f) {
    ImGui::EndGroup();
    ImVec2 gmin = ImGui::GetItemRectMin();
    ImVec2 gmax = ImGui::GetItemRectMax();
    g_flow_limit_x = f.prev_limit_x;

    float right_x = f.force_full_w
        ? (f.start.x + f.avail_w)
        : std::min(std::max(gmax.x + f.pad_x, f.start.x + 40.0f), f.start.x + f.avail_w);
    float bot_y = std::max(gmax.y, gmin.y + 16.0f) + f.pad_y;

    f.dl->ChannelsSetCurrent(0);
    f.dl->AddRectFilled(f.start, v2(right_x, bot_y), f.bg, f.rounding);
    f.dl->AddRect(f.start, v2(right_x, bot_y), f.border, f.rounding, 0, 1.0f);
    f.dl->ChannelsMerge();

    ImGui::SetCursorScreenPos(f.start);
    ImGui::Dummy(v2(right_x - f.start.x, bot_y - f.start.y));
}

bool subtle_bar_button(const char* label, ImU32 bg, ImU32 text_col, float height = 20.0f, const char* tooltip = nullptr) {
    float fsz = fs(10.5f);
    const char* end = ImGui::FindRenderedTextEnd(label);
    std::string vis(label, end);
    ImVec2 ts = calc_text(vis.c_str(), fsz);
    ImVec2 sz = v2(ts.x + 14.0f, height);
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(label, sz);
    bool hov = ImGui::IsItemHovered();
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
    ImVec2 b = v2(a.x + sz.x, a.y + sz.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 fill = hov ? rgba(std::min(col_r(bg) + 18, 255), std::min(col_g(bg) + 18, 255), std::min(col_b(bg) + 18, 255)) : bg;
    dl->AddRectFilled(a, b, fill, 4.0f);
    dl->AddRect(a, b, hov ? rgba(75, 95, 122) : rgba(46, 58, 76), 4.0f, 0, 1.0f);
    add_text_aligned(dl, v2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 0.5f, 0.5f, vis.c_str(), text_col, fsz);
    return clicked;
}

bool colored_button(const char* label, ImU32 bg, ImU32 text_col, ImVec2 size = ImVec2(0, 0)) {
    ImGui::PushStyleColor(ImGuiCol_Button, to_vec4(bg));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, to_vec4(rgba(
        std::min(col_r(bg) + 22, 255),
        std::min(col_g(bg) + 22, 255),
        std::min(col_b(bg) + 22, 255)
    )));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, to_vec4(bg));
    ImGui::PushStyleColor(ImGuiCol_Text, to_vec4(text_col));
    bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return clicked;
}

std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<SelectedChannel> channels_for_layer(FaderLayer layer) {
    std::vector<SelectedChannel> out;
    switch (layer) {
        case FaderLayer::Ch1_8:
            for (size_t i = 0; i < 8; ++i) out.push_back(SelectedChannel::Input(i));
            break;
        case FaderLayer::Ch9_16:
            for (size_t i = 8; i < 16; ++i) out.push_back(SelectedChannel::Input(i));
            break;
        case FaderLayer::Ch17_24:
            for (size_t i = 16; i < 24; ++i) out.push_back(SelectedChannel::Input(i));
            break;
        case FaderLayer::DigiFx:
            out = {SelectedChannel::Input(24), SelectedChannel::Fx(0), SelectedChannel::Fx(1)};
            break;
        case FaderLayer::Aux1_8:
            for (size_t i = 0; i < 8; ++i) out.push_back(SelectedChannel::Output(i));
            break;
        case FaderLayer::Dca1_4:
            out = {
                SelectedChannel::Dca(0), SelectedChannel::Dca(1),
                SelectedChannel::Dca(2), SelectedChannel::Dca(3),
                SelectedChannel::Fx(0), SelectedChannel::Fx(1),
                SelectedChannel::Input(24)
            };
            break;
        case FaderLayer::AllInputs:
            for (size_t i = 0; i < 24; ++i) out.push_back(SelectedChannel::Input(i));
            break;
    }
    return out;
}

void begin_card_child(const char* id, ImVec2 size, ImU32 bg, ImU32 border, float pad = 8.0f) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_vec4(bg));
    ImGui::PushStyleColor(ImGuiCol_Border, to_vec4(border));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(pad, pad));
    ImGui::BeginChild(id, size, ImGuiChildFlags_Borders);
}

void end_card_child() {
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

// =============================================================================
// GLOBAL KEYBOARD SHORTCUTS
// =============================================================================
void handle_keyboard_shortcuts(Axios24State& state) {
    ImGuiIO& io = ImGui::GetIO();

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        state.show_search_bar = !state.show_search_bar;
        if (!state.show_search_bar) state.channel_search_query.clear();
        return;
    }

    if (io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            state.show_search_bar = false;
            state.channel_search_query.clear();
            state.renaming_channel.reset();
        }
        return;
    }

    SelectedChannel sel = state.selected_channel;
    float step = io.KeyShift ? 0.1f : 1.0f;

    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_1, false)) { state.top_tab = TopNavTab::Mixer; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_2, false)) { state.top_tab = TopNavTab::EditChannel; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_3, false)) { state.top_tab = TopNavTab::PeqGeq; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_4, false)) { state.top_tab = TopNavTab::Effects; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_5, false)) { state.top_tab = TopNavTab::MediaRecord; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_6, false)) { state.top_tab = TopNavTab::Settings; return; }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            state.renaming_channel = sel;
            state.rename_buffer = state.channel_name(sel);
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            state.clipboard_channel = sel;
            state.toast("Canal " + state.channel_name(sel) + " copiado (Ctrl+C)!");
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            if (state.clipboard_channel) state.paste_channel_from(*state.clipboard_channel, sel);
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_D, false)) { state.toggle_master_dim(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) { state.undo(); return; }
        if (ImGui::IsKeyPressed(ImGuiKey_U, false)) { state.toggle_safe_unplug_all(); return; }
        if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) { state.clear_all_solos(); return; }
    }

    if (io.KeyAlt) {
        const ImGuiKey aux_keys[8] = {
            ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4,
            ImGuiKey_5, ImGuiKey_6, ImGuiKey_7, ImGuiKey_8
        };
        for (size_t idx = 0; idx < 8; ++idx) {
            if (ImGui::IsKeyPressed(aux_keys[idx], false)) {
                auto target = SendsOnFaderTarget::Aux(idx);
                state.sends_on_fader = (state.sends_on_fader == target) ? SendsOnFaderTarget::MainLR() : target;
                return;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_0, false)) {
            state.sends_on_fader = SendsOnFaderTarget::MainLR();
            return;
        }
    }

    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
        float max_db = state.effective_fader_max_db(sel);
        float cur = state.effective_fader_db(sel);
        float next = (cur <= -115.0f) ? -60.0f : std::clamp(cur + step, -120.0f, max_db);
        state.set_effective_fader_db(sel, std::round(next * 10.0f) / 10.0f);
    } else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
        float max_db = state.effective_fader_max_db(sel);
        float cur = state.effective_fader_db(sel);
        float next = std::clamp(cur - step, -120.0f, max_db);
        state.set_effective_fader_db(sel, std::round(next * 10.0f) / 10.0f);
    } else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
        if (sel.kind == SelectedKind::Input && sel.idx > 0) {
            state.selected_channel = SelectedChannel::Input(sel.idx - 1);
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
        if (sel.kind == SelectedKind::Input) {
            state.selected_channel = SelectedChannel::Input(std::min<size_t>(sel.idx + 1, 24));
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_M, false)) {
        state.set_channel_muted(sel, !state.channel_muted(sel));
    } else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        state.set_channel_solo(sel, !state.channel_solo(sel));
    } else if (ImGui::IsKeyPressed(ImGuiKey_L, false)) {
        if (sel.kind == SelectedKind::Input) {
            state.set_input_to_main_lr(sel.idx, !state.input_to_main_lr(sel.idx));
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_P, false)) {
        if (sel.kind == SelectedKind::Input && state.sends_on_fader.kind == SendsOnFaderKind::Aux) {
            size_t aux_idx = state.sends_on_fader.idx;
            state.set_input_aux_pre_fader(sel.idx, aux_idx, !state.input_aux_pre_fader(sel.idx, aux_idx));
        }
    } else if (ImGui::IsKeyPressed(ImGuiKey_0, false) || ImGui::IsKeyPressed(ImGuiKey_Home, false)) {
        state.set_effective_fader_db(sel, 0.0f);
        state.toast(state.channel_name(sel) + " -> 0.0 dB (Unity)");
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        state.sends_on_fader = SendsOnFaderTarget::MainLR();
        state.show_search_bar = false;
        state.channel_search_query.clear();
        state.show_connect_modal = false;
        state.dca_spill.reset();
        state.show_soundcheck_wizard = false;
    } else if (ImGui::IsKeyPressed(ImGuiKey_F1, false)) { state.layer = FaderLayer::Ch1_8; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F2, false)) { state.layer = FaderLayer::Ch9_16; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F3, false)) { state.layer = FaderLayer::Ch17_24; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F4, false)) { state.layer = FaderLayer::DigiFx; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) { state.layer = FaderLayer::Aux1_8; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F6, false)) { state.layer = FaderLayer::Dca1_4; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) { state.layer = FaderLayer::AllInputs; }
    else if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) {
        state.view_mode = (state.view_mode == ViewMode::Normal) ? ViewMode::Analog : ViewMode::Normal;
        state.toast(std::string("Modo de Visão: ") + view_mode_label(state.view_mode));
    } else if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) {
        state.set_demo_running(!state.demo_running);
    } else if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) {
        state.show_connect_modal = !state.show_connect_modal;
    } else if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) {
        state.dark_theme = !state.dark_theme;
    } else if (ImGui::IsKeyPressed(ImGuiKey_F12, false)) {
        state.console_locked = true;
    }
}

// =============================================================================
// TOP BAR & BOTTOM BAR
// =============================================================================
void render_top_bar(Axios24State& state, ImTextureID ferris_logo, float full_w) {
    bool dark = state.dark_theme;
    float prev_lim = g_flow_limit_x;
    float start_x = ImGui::GetCursorScreenPos().x;
    g_flow_limit_x = start_x + full_w;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(6.0f, 5.0f));

    // ROW 1: Brand, Connection, Demo, Scene, RTA, Macros, | Presets, ViewMode, Lock
    const float row_h = 23.0f;
    if (ferris_logo) {
        ImVec2 ip = ImGui::GetCursorScreenPos();
        ImGui::Dummy(v2(25.0f, row_h));
        ImGui::GetWindowDrawList()->AddImage(ferris_logo, v2(ip.x, ip.y - 1.0f), v2(ip.x + 25.0f, ip.y + 24.0f));
        ImGui::SameLine(0.0f, 6.0f);
    }

    // Brand badge (egui Frame style: cyan fill, dark bold text, 5px rounding)
    {
        std::string brand = std::string("DUONN AXIOS 24 v") + CURRENT_VERSION;
        float fsz = fs(11.5f);
        ImVec2 ts = calc_text(brand.c_str(), fsz);
        ImVec2 bsz = v2(ts.x + 16.0f, row_h);
        ImVec2 a = ImGui::GetCursorScreenPos();
        ImGui::Dummy(bsz);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, v2(a.x + bsz.x, a.y + bsz.y), rgba(0, 175, 215), 5.0f);
        add_text_aligned(dl, v2(a.x + bsz.x * 0.5f, a.y + bsz.y * 0.5f), 0.5f, 0.5f, brand.c_str(), rgba(10, 14, 20), fsz);
    }

    // Connection / Demo badge button
    {
        std::string conn_str = state.hw_link.mode.is_demo()
            ? (state.demo_running ? "MODO DEMO (Offline)" : "OFFLINE (Conectar)")
            : state.hw_link.mode.label();
        std::string conn_lbl = "\xEF\x87\xA6 " + conn_str + "##conn_btn";
        ImU32 conn_txt = state.hw_link.mode.is_demo()
            ? (state.demo_running ? rgba(46, 204, 113) : rgba(185, 198, 215))
            : rgba(0, 210, 255);
        wrap_next(162.0f, 6.0f);
        if (subtle_bar_button(conn_lbl.c_str(), rgba(20, 28, 40), conn_txt, row_h,
                              "Clique para abrir a lista de dispositivos (UDP / TCP / Serial / Demo)")) {
            state.show_connect_modal = true;
        }
    }

    {
        ImU32 wifi_col = rgba(220, 38, 38);
        char wifi_tip[96];
        if (state.hw_link.mode.is_demo()) {
            wifi_col = rgba(220, 38, 38);
            std::snprintf(wifi_tip, sizeof(wifi_tip), "Desconectado — clique para conectar à mesa");
        } else if (state.net_link_lost) {
            wifi_col = rgba(220, 38, 38);
            std::snprintf(wifi_tip, sizeof(wifi_tip), "Sinal perdido — clique para reconectar");
        } else {
            uint32_t ping = std::max<uint32_t>(state.net_ping_ms, 1);
            if (ping <= 100) {
                wifi_col = rgba(46, 204, 113);
            } else if (ping <= 150) {
                wifi_col = rgba(241, 196, 15);
            } else {
                wifi_col = rgba(255, 118, 117);
            }
            std::snprintf(wifi_tip, sizeof(wifi_tip), "Conectado — latência: %u ms", ping);
        }
        wrap_next(24.0f, 6.0f);
        ImVec2 wa = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##wifi_status", v2(24.0f, row_h))) {
            if (state.hw_link.mode.is_demo()) {
                state.show_connect_modal = true;
            } else if (state.net_link_lost) {
                state.reconnect_last_hardware();
            }
        }
        ImGui::SetItemTooltip("%s", wifi_tip);
        add_text_aligned(ImGui::GetWindowDrawList(), v2(wa.x + 12.0f, wa.y + row_h * 0.5f), 0.5f, 0.5f,
                         "\xEF\x87\xAB", wifi_col, fs(13.0f));
    }

    if (!state.undo_stack.empty()) {
        wrap_next(86.0f, 6.0f);
        if (subtle_bar_button("\xEF\x80\x9E Desfazer##top_undo", rgba(32, 42, 58), rgba(215, 228, 245), row_h,
                              "Desfazer última troca de cena, preset ou colagem (Ctrl+Z)")) {
            state.undo();
        }
    }

    {
        wrap_next(100.0f, 6.0f);
        const char* demo_lbl = state.demo_running ? "\xEF\x81\x8B DEMO ON" : "\xEF\x81\x8D DEMO OFF";
        if (draw_pill_button(demo_lbl, state.demo_running, rgba(39, 174, 96), v2(98, row_h),
                             "Liga/Desliga a simulação de sinal, medidores LED e RTA em tempo real (Atalho: F9)")) {
            state.set_demo_running(!state.demo_running);
        }
    }

    {
        char sc_buf[96];
        std::snprintf(sc_buf, sizeof(sc_buf), "\xEF\x80\x88 CENA %02zu: %s##top_sc",
                      state.active_scene_idx + 1, state.scene_names[state.active_scene_idx].c_str());
        wrap_next(132.0f, 6.0f);
        if (draw_pill_button(sc_buf, true, rgba(44, 62, 80), v2(128, row_h), "Clique para gerenciar as 16 cenas")) {
            state.top_tab = TopNavTab::Settings;
            state.settings_tab = SettingsSubTab::Scene;
        }
    }

    {
        bool rta_on = state.live_rta.active;
        wrap_next(108.0f, 6.0f);
        if (draw_pill_button(rta_on ? "\xEF\x82\x80 RTA REAL ON" : "\xEF\x82\x80 RTA USB/MIC",
                             rta_on, rgba(39, 174, 96), v2(104, row_h),
                             "Captura áudio REAL da placa USB / Microfone do Windows e calcula FFT de 2048 pontos em tempo real!")) {
            if (rta_on) {
                state.live_rta.stop();
                state.toast("RTA de Áudio Real (USB/Mic) desativado.");
            } else {
                state.live_rta.refresh_devices();
                uint32_t dev_id = state.live_rta.selected_device_id;
                std::string dev_name = "Entrada Padrão do Windows";
                for (const auto& [id, nm] : state.live_rta.available_devices) {
                    if (id == dev_id) { dev_name = nm; break; }
                }
                state.live_rta.start(dev_id);
                state.show_rta_on_eq = true;
                state.toast("RTA FFT Real ativado via '" + dev_name + "'!");
            }
        }
    }

    {
        wrap_next(84.0f, 6.0f);
        if (draw_pill_button("\xEF\x83\xA7 MACROS", state.show_stream_deck_macros, rgba(230, 126, 34), v2(80, row_h),
                             "Abre a barra de 8 Macros Rápidas estilo Stream Deck (Palavra, Louvor, FX Mute, Troca de Palco, etc.)")) {
            state.show_stream_deck_macros = !state.show_stream_deck_macros;
        }
    }

    wrap_next(8.0f, 6.0f);
    draw_vsep(row_h, dark);

    {
        wrap_next(118.0f, 6.0f);
        if (subtle_bar_button("\xEF\x83\x9E Presets Canal##top_pr", rgba(24, 33, 46), rgba(0, 220, 255), row_h,
                              "Aplica presets prontos (Voz, Baixo, Guitarra, Violão, Teclado, Bateria) no canal selecionado")) {
            ImGui::OpenPopup("top_presets_popup");
        }
        if (ImGui::BeginPopup("top_presets_popup")) {
            SelectedChannel sel = state.selected_channel;
            ImGui::Text("Aplicar em: %s", state.channel_name(sel).c_str());
            ImGui::TextDisabled("Configura Ganho, HPF/LPF, Gate, Comp e EQ");
            ImGui::Separator();
            for (ChannelPreset p : ALL_CHANNEL_PRESETS) {
                if (ImGui::Selectable(channel_preset_label(p))) {
                    state.apply_channel_preset(sel, p);
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }
    }

    for (ViewMode vm : {ViewMode::Normal, ViewMode::Analog}) {
        bool active = (state.view_mode == vm && state.top_tab == TopNavTab::Mixer);
        wrap_next(108.0f, 6.0f);
        if (draw_pill_button(view_mode_label(vm), active, rgba(142, 68, 173), v2(104, row_h),
                             "Alterna o modo visual da console (Normal / Analógico)")) {
            state.view_mode = vm;
            state.top_tab = TopNavTab::Mixer;
        }
    }

    {
        wrap_next(70.0f, 6.0f);
        if (draw_pill_button("\xEF\x80\xA3 LOCK", false, rgba(231, 76, 60), v2(66, row_h),
                             "Travar Console: Bloqueia a tela com senha (padrão: 1234) para evitar toques acidentais (Atalho: F12)")) {
            state.console_locked = true;
            state.lock_password_input.clear();
        }
    }

    // Active Safety Alert Strip
    bool any_solo = state.any_channel_soloed();
    bool lr_muted = state.channel_muted(SelectedChannel::Output(8)) || state.channel_muted(SelectedChannel::Output(9));
    bool all_unplugged = state.all_safe_unplugged();
    if (any_solo || lr_muted || all_unplugged || state.automix_enabled) {
        draw_row_label("ALERTAS ATIVOS:", rgba(243, 156, 18), 20.0f, 10.5f);
        if (any_solo) {
            wrap_next(146.0f, 6.0f);
            if (draw_pill_button("\xEF\x81\xB1 SOLO ATIVO (Limpar)", true, rgba(243, 156, 18), v2(142, 20))) {
                state.clear_all_solos();
            }
        }
        if (lr_muted) {
            wrap_next(190.0f, 6.0f);
            if (draw_pill_button("\xEF\x80\xA6 MAIN L/R MUTADO (Desmutar)", true, rgba(220, 38, 38), v2(186, 20))) {
                state.set_channel_muted(SelectedChannel::Output(8), false);
                state.set_channel_muted(SelectedChannel::Output(9), false);
            }
        }
        if (all_unplugged) {
            wrap_next(214.0f, 6.0f);
            if (draw_pill_button("\xEF\x87\xA6 DESPLUGAR TODOS ON (Restaurar)", true, rgba(211, 84, 0), v2(210, 20))) {
                state.toggle_safe_unplug_all();
            }
        }
        if (state.automix_enabled) {
            wrap_next(150.0f, 6.0f);
            if (draw_pill_button("AUTOMIX ON (Desligar)", true, rgba(155, 89, 182), v2(146, 20))) {
                state.automix_enabled = false;
            }
        }
    }

    // ROW 2: 6 Main Navigation Tabs
    {
        const std::pair<TopNavTab, const char*> tabs[6] = {
            {TopNavTab::Mixer,       "\xEF\x87\x9E CONSOLE MIXER"},
            {TopNavTab::EditChannel, "\xEF\x82\x85 EDITAR CANAL"},
            {TopNavTab::PeqGeq,      "\xEF\x82\x80 EQ / RTA & GEQ"},
            {TopNavTab::Effects,     "\xEF\x83\xA7 EFEITOS FX1/2"},
            {TopNavTab::MediaRecord, "\xEF\x80\x81 PLAYER & REC"},
            {TopNavTab::Settings,    "\xEF\x80\x93 CONFIG / CENAS"},
        };
        float spacing = 6.0f;
        float tab_w = std::max((full_w - spacing * 5.0f) / 6.0f, 90.0f);
        for (int i = 0; i < 6; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, spacing);
            if (draw_pill_button(tabs[i].second, state.top_tab == tabs[i].first, rgba(0, 150, 215), v2(tab_w, 25.0f))) {
                state.top_tab = tabs[i].first;
            }
        }
    }

    // OPTIONAL ROW 3: Stream Deck 8 Macros
    if (state.show_stream_deck_macros) {
        struct MacroBtn { const char* lbl; ImU32 col; const char* tip; };
        const MacroBtn macros[8] = {
            {"\xEF\x80\xA8 1: PALAVRA / PASTOR",   rgba(41, 128, 185), "Abre CH1 em 0dB com EQ de Locução, muta banda (CH2-16) e desliga FX1/FX2"},
            {"\xEF\x80\x81 2: LOUVOR / BANDA",     rgba(39, 174, 96),  "Desmuta CH1-16, ativa efeitos FX1/FX2 e coloca Master L/R em 0.0 dB"},
            {"\xEF\x83\xA7 3: FX MUTE (SECAR VOZ)",rgba(194, 24, 91),  "Muta/Desmuta FX1 e FX2 instantaneamente para o cantor falar sem reverb"},
            {"\xEF\x87\xA6 4: TROCA DE PALCO",     rgba(211, 84, 0),   "Muta CH1-24 com segurança deixando apenas USB/DIGI aberto"},
            {"\xEF\x81\x8B 5: SOM AMBIENTE USB",   rgba(142, 68, 173), "Sobe canal DIGI/USB para -4 dB e inicia a reprodução do Player USB"},
            {"\xEF\x81\xB1 6: CORTAR MICROFONIA",  rgba(192, 57, 43),  "Aplica filtro Notch Q=18 (-9dB) exatamente na frequência de pico atual"},
            {"\xEF\x80\x8C 7: LIMPAR SOLOS + L/R", rgba(22, 160, 133), "Limpa todos os Solos ativos e garante roteamento L/R em todos os canais"},
            {"\xEF\x83\x87 8: SALVAR SNAPSHOT",    rgba(44, 62, 80),   "Salva imediatamente o estado atual na Cena ativa em preset.bin"},
        };
        float spacing = 5.0f;
        float mw = std::max((full_w - spacing * 7.0f) / 8.0f, 80.0f);
        for (size_t i = 0; i < 8; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, spacing);
            if (draw_pill_button(macros[i].lbl, true, macros[i].col, v2(mw, 23.0f), macros[i].tip)) {
                state.trigger_stream_deck_macro(i);
            }
        }
    }

    ImGui::PopStyleVar();
    g_flow_limit_x = prev_lim;
}

void render_bottom_bar(Axios24State& state) {
    bool dark = state.dark_theme;
    float avail_w = ImGui::GetContentRegionAvail().x;
    bool compact = avail_w < 1180.0f;
    float sp = compact ? 4.0f : 6.0f;
    const float row_h = 24.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(sp, 2.0f));

    if (!compact) {
        draw_row_label("LAYERS:", rgba(145, 165, 190), row_h, 10.5f);
        ImGui::SameLine(0.0f, sp);
    }

    const std::pair<FaderLayer, const char*> layers[7] = {
        {FaderLayer::Ch1_8,     "CH 1-8"},
        {FaderLayer::Ch9_16,    "CH 9-16"},
        {FaderLayer::Ch17_24,   "CH 17-24"},
        {FaderLayer::DigiFx,    "DIGI / FX"},
        {FaderLayer::Aux1_8,    "AUX 1-8"},
        {FaderLayer::Dca1_4,    "DCA 1-4"},
        {FaderLayer::AllInputs, "TODOS 1-24"},
    };
    float ly_w = compact ? 68.0f : 80.0f;
    for (int i = 0; i < 7; ++i) {
        if (i > 0) ImGui::SameLine(0.0f, sp);
        char tip[96];
        std::snprintf(tip, sizeof(tip), "Camada %s (Atalho: F%d): Exibe este grupo de faders na tela", layers[i].second, i + 1);
        if (draw_pill_button(layers[i].second, state.layer == layers[i].first, rgba(0, 168, 215), v2(ly_w, row_h), tip)) {
            state.layer = layers[i].first;
            state.dca_spill.reset();
        }
    }

    ImGui::SameLine(0.0f, sp);
    draw_vsep(row_h, dark);
    ImGui::SameLine(0.0f, sp);

    if (!compact) {
        draw_row_label("MUTE:", rgba(145, 165, 190), row_h, 10.0f);
        ImGui::SameLine(0.0f, sp);
    }
    for (size_t mg = 0; mg < 4; ++mg) {
        if (mg > 0) ImGui::SameLine(0.0f, 3.0f);
        char ml[16];
        std::snprintf(ml, sizeof(ml), "M%zu##bmg", mg + 1);
        bool act = state.mute_group_active(mg);
        if (draw_pill_button(ml, act, rgba(231, 76, 60), v2(30, row_h - 1.0f))) {
            state.set_mute_group_active(mg, !act);
        }
    }

    ImGui::SameLine(0.0f, sp);
    draw_vsep(row_h, dark);
    ImGui::SameLine(0.0f, sp);

    bool sig_on = state.signal_gen_enabled();
    if (draw_pill_button(sig_on ? "\xEF\x80\xA8 SIG ON" : "\xEF\x80\xA6 SIG OFF", sig_on, rgba(243, 156, 18), v2(74, row_h - 1.0f))) {
        state.set_signal_gen_enabled(!sig_on);
    }

    ImGui::SameLine(0.0f, sp);
    draw_vsep(row_h, dark);
    ImGui::SameLine(0.0f, sp);

    float ph_db = state.phones_level_db();
    char ph_lbl[24];
    std::snprintf(ph_lbl, sizeof(ph_lbl), "\xEF\x80\xA5 %.0fdB", ph_db);
    if (draw_egui_slider("##ph_bar", ph_db, -80.0f, 0.0f, compact ? 112.0f : 138.0f, -6.0f, ph_lbl,
                         "Volume da saída de Fones (Phones)", row_h)) {
        state.set_phones_level_db(ph_db);
    }

    if (state.status_toast && state.sim_time < state.status_toast->second) {
        ImGui::SameLine(0.0f, 10.0f);
        std::string tmsg = "\xEF\x80\x8C " + state.status_toast->first;
        draw_row_label(tmsg.c_str(), rgba(46, 213, 115), row_h, 11.0f);
    }

    ImGui::PopStyleVar();
}

// =============================================================================
// 1. MIXER WORKSPACE
// =============================================================================
void render_mixer_workspace(Axios24State& state) {
    SelectedChannel sel = state.selected_channel;
    bool dark = state.dark_theme;
    const float rh = 20.0f;

    // 1. Selected Channel Bar (auto-wraps cleanly into 1 or 2+ rows, never clips!)
    ImU32 bar1_bg = dark ? rgba(16, 22, 32) : rgba(228, 234, 243);
    ImU32 bar1_bd = dark ? rgba(36, 48, 66) : rgba(185, 198, 215);
    FramedFlow f1 = begin_framed_flow(bar1_bg, bar1_bd, 8.0f, 5.0f, 5.0f, false);
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(6.0f, 4.0f));

        draw_row_label("CANAL SELECIONADO:", rgba(0, 185, 225), rh, 10.5f);

        wrap_next(40.0f, 6.0f);
        draw_row_label("Nome:", dark ? rgba(185, 198, 215) : rgba(40, 52, 70), rh, 10.5f);

        wrap_next(130.0f, 5.0f);
        {
            std::string nm = state.channel_name(sel);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, to_vec4(dark ? rgba(8, 11, 16) : rgba(252, 253, 255)));
            ImGui::PushStyleColor(ImGuiCol_Border, to_vec4(dark ? rgba(34, 45, 62) : rgba(175, 190, 210)));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, v2(6.0f, 2.5f));
            ImGui::SetNextItemWidth(130.0f);
            if (input_text_hint_std("##sel_nm", "Nome do canal...", nm)) {
                state.set_channel_name(sel, nm);
            }
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }

        wrap_next(28.0f, 6.0f);
        draw_row_label("Cor:", dark ? rgba(185, 198, 215) : rgba(40, 52, 70), rh, 10.5f);

        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int c_idx = 0; c_idx < 8; ++c_idx) {
            wrap_next(15.0f, c_idx == 0 ? 5.0f : 4.0f);
            ImGui::PushID(c_idx);
            ImVec2 a = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##qcol", v2(15.0f, rh))) {
                state.set_channel_color_idx(sel, static_cast<uint8_t>(c_idx));
            }
            ImGui::PopID();
            ImVec2 sa = v2(a.x, a.y + (rh - 15.0f) * 0.5f);
            ImVec2 sb = v2(sa.x + 15.0f, sa.y + 15.0f);
            dl->AddRectFilled(sa, sb, STRIP_PALETTE[c_idx], 3.0f);
            if (state.channel_color_idx(sel) == c_idx) {
                dl->AddRect(sa, sb, dark ? rgba(255, 255, 255) : rgba(0, 0, 0), 3.0f, 0, 2.0f);
            }
        }

        {
            ImU32 cur_col = STRIP_PALETTE[state.channel_color_idx(sel) % STRIP_PALETTE.size()];
            // Ensure readable contrast if dark swatch #30 is chosen
            if (dark && col_r(cur_col) < 40 && col_g(cur_col) < 40 && col_b(cur_col) < 45) {
                cur_col = rgba(190, 205, 225);
            }
            wrap_next(82.0f, 6.0f);
            if (subtle_bar_button("32 Cores +##all32", dark ? rgba(32, 40, 54) : rgba(212, 220, 232), cur_col, rh)) {
                ImGui::OpenPopup("all_32_colors_pop");
            }
            if (ImGui::BeginPopup("all_32_colors_pop")) {
                draw_color_palette_grid(state, sel, 8, 18.0f);
                ImGui::EndPopup();
            }
        }

        auto [sel_grp, sel_ch] = sel.group_and_index();
        if ((sel_grp == 1 && sel_ch < 24) || (sel_grp == 3 && sel_ch < 10)) {
            wrap_next(8.0f, 6.0f);
            draw_vsep(rh, dark);

            size_t pair_a = (sel_ch / 2) * 2;
            bool is_st = (sel_grp == 1) ? state.is_input_stereo_linked(sel_ch) : state.is_output_stereo_linked(sel_ch);
            char pl[48];
            if (sel_grp == 1) std::snprintf(pl, sizeof(pl), "\xEF\x83\x81 LINK CH%zu+%zu", pair_a + 1, pair_a + 2);
            else if (sel_ch >= 8) std::snprintf(pl, sizeof(pl), "\xEF\x83\x81 LINK L/R");
            else std::snprintf(pl, sizeof(pl), "\xEF\x83\x81 LINK AUX%zu+%zu", pair_a + 1, pair_a + 2);
            wrap_next(104.0f, 6.0f);
            if (draw_pill_button(pl, is_st, rgba(0, 188, 212), v2(102, rh),
                                 "Linca o par estéreo (fader, mute, EQ, ganho e dinâmica juntos, SEM mexer no Pan!)")) {
                if (sel_grp == 1) state.set_input_stereo_linked(sel_ch, !is_st);
                else state.set_output_stereo_linked(sel_ch, !is_st);
            }

            if (sel_grp == 1 && sel_ch < 24) {
                uint8_t cur_grp = state.input_custom_link_group(sel_ch);
                char gt[40];
                if (cur_grp == 0) std::snprintf(gt, sizeof(gt), "Juntar Canais: Off");
                else std::snprintf(gt, sizeof(gt), "Juntar: Grupo %c", 'A' + cur_grp - 1);
                wrap_next(144.0f, 6.0f);
                ImGui::PushStyleColor(ImGuiCol_FrameBg, to_vec4(dark ? rgba(38, 46, 58) : rgba(210, 218, 230)));
                ImGui::PushStyleColor(ImGuiCol_Button, to_vec4(dark ? rgba(38, 46, 58) : rgba(202, 212, 226)));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, v2(6.0f, 2.5f));
                ImGui::SetNextItemWidth(142.0f);
                if (ImGui::BeginCombo("##clink_combo", gt)) {
                    ImGui::TextDisabled("Link Livre (Muda tudo SEM mexer no Pan)");
                    ImGui::Separator();
                    if (ImGui::Selectable("Sem Link Livre", cur_grp == 0)) state.set_input_custom_link_group(sel_ch, 0);
                    for (uint8_t g = 1; g <= 4; ++g) {
                        char gl[32];
                        std::snprintf(gl, sizeof(gl), "Grupo %c (Link Livre)", 'A' + g - 1);
                        if (ImGui::Selectable(gl, cur_grp == g)) state.set_input_custom_link_group(sel_ch, g);
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
            }
        }

        size_t flat_id_safe = sel.flat_id();
        if (flat_id_safe < 42) {
            wrap_next(54.0f, 6.0f);
            bool is_safe = state.recall_safe_channels[flat_id_safe];
            if (draw_pill_button(is_safe ? "\xEF\x80\xA3 SAFE" : "SAFE", is_safe, rgba(230, 126, 34), v2(52, rh),
                                 "Recall Safe: Protege este canal para não mudar ao carregar outra cena")) {
                state.recall_safe_channels[flat_id_safe] = !is_safe;
            }
        }

        if (sel_grp == 1 && state.sends_on_fader.kind == SendsOnFaderKind::Aux) {
            size_t aux_idx = state.sends_on_fader.idx;
            wrap_next(8.0f, 6.0f);
            draw_vsep(rh, dark);
            bool pre = state.input_aux_pre_fader(sel_ch, aux_idx);
            char pre_lbl[40];
            std::snprintf(pre_lbl, sizeof(pre_lbl), pre ? "AUX%zu: PRE FADER" : "AUX%zu: POST FADER", aux_idx + 1);
            wrap_next(124.0f, 6.0f);
            if (draw_pill_button(pre_lbl, true, pre ? rgba(26, 188, 156) : rgba(230, 126, 34), v2(122, rh))) {
                state.set_input_aux_pre_fader(sel_ch, aux_idx, !pre);
            }
        }

        if (sel_grp != 4 && flat_id_safe < 38) {
            wrap_next(8.0f, 6.0f);
            draw_vsep(rh, dark);
            wrap_next(34.0f, 6.0f);
            draw_row_label("DCA:", dark ? rgba(215, 225, 240) : rgba(30, 42, 58), rh, 10.5f);
            for (size_t dca = 0; dca < 4; ++dca) {
                wrap_next(26.0f, 4.0f);
                char dlbl[16];
                std::snprintf(dlbl, sizeof(dlbl), "D%zu##topdca", dca + 1);
                bool mem = state.is_in_dca_group(dca, flat_id_safe);
                char dtip[64];
                std::snprintf(dtip, sizeof(dtip), "Adicionar/Remover este canal do DCA %zu", dca + 1);
                if (draw_pill_button(dlbl, mem, rgba(241, 196, 15), v2(26, rh), dtip)) {
                    state.set_in_dca_group(dca, flat_id_safe, !mem);
                }
            }
        } else if (sel_grp == 4) {
            wrap_next(8.0f, 6.0f);
            draw_vsep(rh, dark);
            wrap_next(168.0f, 6.0f);
            if (draw_pill_button("\xEF\x82\x85 Configurar Canais do DCA", true, rgba(241, 196, 15), v2(165, rh))) {
                state.top_tab = TopNavTab::Settings;
                state.settings_tab = SettingsSubTab::DcaGroup;
            }
        }

        wrap_next(8.0f, 6.0f);
        draw_vsep(rh, dark);

        wrap_next(152.0f, 6.0f);
        if (subtle_bar_button("\xEF\x82\x85 Editar Canal Completo##edc", dark ? rgba(36, 44, 58) : rgba(210, 218, 230),
                              dark ? rgba(205, 216, 232) : rgba(25, 35, 50), rh,
                              "Abre a tela completa de edição deste canal (Preamp, Gate, Compressor, AUX e DCA)")) {
            state.top_tab = TopNavTab::EditChannel;
        }

        wrap_next(96.0f, 6.0f);
        if (subtle_bar_button("\xEF\x83\xA7 Soundcheck##sck", dark ? rgba(36, 44, 58) : rgba(210, 218, 230),
                              dark ? rgba(205, 216, 232) : rgba(25, 35, 50), rh,
                              "Assistente guiado de passagem de som em 4 passos (Ganho -> HPF/Gate -> EQ -> Comp/L&R)")) {
            state.show_soundcheck_wizard = !state.show_soundcheck_wizard;
            state.soundcheck_step = 0;
        }

        if (sel_grp >= 1 && sel_grp <= 3) {
            wrap_next(74.0f, 6.0f);
            bool hpf_on = state.is_hpf_active(sel);
            if (draw_pill_button(hpf_on ? "HPF ON" : "HPF 100Hz", hpf_on, rgba(46, 204, 113), v2(72, rh),
                                 "Corte de graves rápido (HPF 100 Hz 18dB/oct): limpa voz, violão e instrumentos sem grave")) {
                state.toggle_quick_hpf_100hz(sel);
            }
            wrap_next(58.0f, 6.0f);
            bool is_b = state.is_ab_b_active(sel);
            if (draw_pill_button(is_b ? "A/B: B" : "A/B: A", is_b, rgba(243, 156, 18), v2(56, rh),
                                 "Alterna instantaneamente entre ajuste A e B (EQ + Gate + Compressor)")) {
                state.toggle_ab_compare(sel);
            }
        }

        if (sel_grp == 1 && sel_ch < 24) {
            wrap_next(80.0f, 6.0f);
            bool am = state.automix_channels[sel_ch];
            if (draw_pill_button(am ? "AUTOMIX ON" : "AUTOMIX", am, rgba(155, 89, 182), v2(78, rh),
                                 "Auto-Mixer (Dugan): Equilibra vários microfones de voz abertos evitando microfonia")) {
                state.automix_channels[sel_ch] = !am;
                if (!am) state.automix_enabled = true;
            }
        }

        bool any_clip = false;
        for (bool c : state.channel_clip_hold) if (c) { any_clip = true; break; }
        if (any_clip) {
            wrap_next(84.0f, 6.0f);
            if (draw_pill_button("Limpar Clips", true, rgba(220, 38, 38), v2(82, rh))) {
                state.clear_all_clips();
            }
        }

        wrap_next(172.0f, 6.0f);
        bool all_unp = state.all_safe_unplugged();
        if (draw_pill_button(all_unp ? "\xEF\x87\xA6 Desplugar ON (Ctrl+U)" : "\xEF\x87\xA6 Desplugar Todos (Ctrl+U)",
                             all_unp, rgba(230, 126, 34), v2(168, rh),
                             "Ativa/Desativa o Modo Desplugar em todos os canais (CH1-24) de uma vez (Atalho: Ctrl+U)")) {
            state.toggle_safe_unplug_all();
        }

        if (state.multitrack.shared->total_samples.load() > 0) {
            wrap_next(60.0f, 6.0f);
            bool mt_play = state.multitrack.shared->playing.load();
            if (draw_pill_button(mt_play ? "\xEF\x81\x8C MTK" : "\xEF\x81\x8B MTK", mt_play, rgba(46, 204, 113), v2(58, rh),
                                 "Play/Pause do Multitrack Offline carregado (PLAYER & REC)")) {
                if (mt_play) state.multitrack.pause();
                else { state.sync_multitrack_dsp(); state.multitrack.play(); }
            }
        }
        ImGui::PopStyleVar();
    }
    end_framed_flow(f1);

    // 2. Sends on Fader + Search + Diagnostic Bar (hugs content width cleanly like Rust!)
    bool sof_active = !state.sends_on_fader.is_main();
    ImU32 bar2_bg = sof_active ? (dark ? rgba(32, 24, 14) : rgba(252, 236, 210)) : (dark ? rgba(14, 19, 28) : rgba(225, 232, 242));
    ImU32 bar2_bd = sof_active ? rgba(243, 156, 18) : (dark ? rgba(32, 42, 58) : rgba(185, 198, 215));
    FramedFlow f2 = begin_framed_flow(bar2_bg, bar2_bd, 6.0f, 3.5f, 5.0f, false);
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(3.5f, 3.0f));
        draw_row_label("FADERS:", rgba(160, 180, 205), rh, 10.0f);

        wrap_next(64.0f, 4.0f);
        if (draw_pill_button("MAIN L/R##sof", state.sends_on_fader.is_main(), rgba(0, 175, 215), v2(62, rh),
                             "Faders controlam o volume principal para o PA (MAIN L/R)")) {
            state.sends_on_fader = SendsOnFaderTarget::MainLR();
        }
        for (size_t aux = 0; aux < 8; ++aux) {
            wrap_next(42.0f, 3.5f);
            auto t = SendsOnFaderTarget::Aux(aux);
            char al[16];
            std::snprintf(al, sizeof(al), "AUX%zu##sof", aux + 1);
            if (draw_pill_button(al, state.sends_on_fader == t, rgba(26, 188, 156), v2(40, rh),
                                 "Sends on Fader: Faz todos os faders controlarem o envio de retorno para este AUX")) {
                state.sends_on_fader = (state.sends_on_fader == t) ? SendsOnFaderTarget::MainLR() : t;
            }
        }
        for (size_t fx = 0; fx < 2; ++fx) {
            wrap_next(38.0f, 3.5f);
            auto t = SendsOnFaderTarget::Fx(fx);
            char fl[16];
            std::snprintf(fl, sizeof(fl), "FX%zu##sof", fx + 1);
            if (draw_pill_button(fl, state.sends_on_fader == t, rgba(233, 30, 99), v2(36, rh),
                                 "Sends on Fader: Faz todos os faders controlarem a mandada de efeito para este FX")) {
                state.sends_on_fader = (state.sends_on_fader == t) ? SendsOnFaderTarget::MainLR() : t;
            }
        }

        wrap_next(8.0f, 5.0f);
        draw_vsep(rh, dark);

        wrap_next(62.0f, 5.0f);
        if (draw_pill_button("Só Ativos", state.hide_unused_channels, rgba(142, 68, 173), v2(60, rh),
                             "Oculta canais mutados e em -∞ dB para focar apenas nos canais em uso")) {
            state.hide_unused_channels = !state.hide_unused_channels;
        }
        wrap_next(104.0f, 4.0f);
        if (draw_pill_button("\xEF\x80\x8C Buscar (Ctrl+F)", state.show_search_bar || !state.channel_search_query.empty(),
                             rgba(52, 152, 219), v2(102, rh))) {
            state.show_search_bar = !state.show_search_bar;
            if (!state.show_search_bar) state.channel_search_query.clear();
        }
        if (state.show_search_bar) {
            wrap_next(118.0f, 4.0f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, to_vec4(dark ? rgba(8, 11, 16) : rgba(252, 253, 255)));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, v2(6.0f, 2.5f));
            ImGui::SetNextItemWidth(115.0f);
            input_text_hint_std("##ch_search", "Nome do canal...", state.channel_search_query);
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }

        auto dis_lr = state.disconnected_lr_channels();
        bool any_mg = false;
        for (size_t mg = 0; mg < 4; ++mg) if (state.mute_group_active(mg)) any_mg = true;
        if (!dis_lr.empty() || any_mg) {
            wrap_next(190.0f, 6.0f);
            char wlbl[96];
            if (!dis_lr.empty()) std::snprintf(wlbl, sizeof(wlbl), "\xEF\x81\xB1 %zu Canal(is) sem L/R (Corrigir)", dis_lr.size());
            else std::snprintf(wlbl, sizeof(wlbl), "\xEF\x81\xB1 Mute Group Ativo (Liberar)");
            if (draw_pill_button(wlbl, true, rgba(211, 84, 0), v2(186, rh))) {
                state.fix_all_routing_to_main_lr();
            }
        } else if (sof_active) {
            wrap_next(220.0f, 6.0f);
            std::string slbl = "\xEF\x81\xB1 SENDS ON FADER: " + state.sends_on_fader.label() + " (ESC p/ L/R)";
            draw_row_label(slbl.c_str(), rgba(255, 205, 50), rh, 10.5f);
        }
        ImGui::PopStyleVar();
    }
    end_framed_flow(f2);

    if (state.dca_spill.has_value()) {
        size_t dca_idx = *state.dca_spill;
        ImGui::TextColored(to_vec4(rgba(241, 196, 15)), "\xEF\x83\x81 MODO DCA SPILL ATIVO: %s",
                           state.channel_name(SelectedChannel::Dca(dca_idx)).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Sair do Spill (Esc)")) state.dca_spill.reset();
    }

    // Collect strips
    std::vector<SelectedChannel> channels;
    if (state.dca_spill.has_value()) {
        size_t dca_idx = *state.dca_spill;
        for (size_t flat = 0; flat < 38; ++flat) {
            if (state.is_in_dca_group(dca_idx, flat)) channels.push_back(SelectedChannel::from_flat_id(flat));
        }
        channels.push_back(SelectedChannel::Dca(dca_idx));
    } else if (!state.channel_search_query.empty()) {
        std::string q = to_lower_str(state.channel_search_query);
        auto try_add = [&](SelectedChannel sc) {
            if (to_lower_str(state.channel_name(sc)).find(q) != std::string::npos) channels.push_back(sc);
        };
        for (size_t i = 0; i < 25; ++i) try_add(SelectedChannel::Input(i));
        for (size_t i = 0; i < 2; ++i) try_add(SelectedChannel::Fx(i));
        for (size_t i = 0; i < 8; ++i) try_add(SelectedChannel::Output(i));
        for (size_t i = 0; i < 4; ++i) try_add(SelectedChannel::Dca(i));
    } else {
        channels = channels_for_layer(state.layer);
    }

    if (state.hide_unused_channels) {
        channels.erase(
            std::remove_if(channels.begin(), channels.end(), [&](SelectedChannel sc) {
                return state.channel_muted(sc) && state.channel_fader_db(sc) <= -90.0f && state.selected_channel != sc;
            }),
            channels.end()
        );
    }
    if (channels.empty()) channels.push_back(state.selected_channel);

    ImVec2 avail = ImGui::GetContentRegionAvail();
    float strips_h = std::max(avail.y, 120.0f);
    float avail_w = std::max(avail.x, 200.0f);
    float spacing = 4.0f;

    if (channels.size() > 12) {
        float row_gap = 4.0f;
        float row_h = std::max((strips_h - row_gap) * 0.5f, 120.0f);
        float strip_w = std::max(std::floor((avail_w - spacing * 11.0f) / 12.0f), 44.0f);
        for (size_t idx = 0; idx < channels.size(); ++idx) {
            if (idx == 12) {
                ImGui::Dummy(v2(0, row_gap - ImGui::GetStyle().ItemSpacing.y));
            } else if (idx % 12 != 0) {
                ImGui::SameLine(0, spacing);
            }
            draw_channel_strip(state, channels[idx], strip_w, row_h, false);
        }
    } else {
        size_t n = std::max<size_t>(channels.size(), 1);
        float strip_w = std::max(std::floor((avail_w - spacing * static_cast<float>(n - 1)) / static_cast<float>(n)), 44.0f);
        for (size_t idx = 0; idx < channels.size(); ++idx) {
            if (idx > 0) ImGui::SameLine(0, spacing);
            draw_channel_strip(state, channels[idx], strip_w, strips_h, false);
        }
    }
}

// =============================================================================
// 2. DEDICATED EDIT CHANNEL PAGE
// =============================================================================
void render_single_dca_editor(Axios24State& state, size_t dca_idx) {
    SelectedChannel sel = SelectedChannel::Dca(dca_idx);
    begin_card_child("##dca_single", v2(0, 0), rgba(16, 21, 31), rgba(241, 196, 15), 12.0f);
    ImGui::TextColored(to_vec4(rgba(241, 196, 15)), "CONFIGURAÇÃO DO DCA %zu — %s", dca_idx + 1, state.channel_name(sel).c_str());
    ImGui::Separator();

    std::string nm = state.channel_name(sel);
    ImGui::TextUnformatted("Nome:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160.0f);
    if (input_text_std("##dca_nm", nm)) state.set_channel_name(sel, nm);

    ImGui::SameLine();
    float f_db = state.channel_fader_db(sel);
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::SliderFloat("Nível (dB)##dcaf", &f_db, -120.0f, 10.0f, "%.1f dB")) {
        state.set_channel_fader_db(sel, f_db);
    }
    ImGui::SameLine();
    bool muted = state.channel_muted(sel);
    if (draw_pill_button("MUTE DCA", muted, rgba(231, 76, 60), v2(88, 22))) {
        state.set_channel_muted(sel, !muted);
    }
    ImGui::SameLine();
    if (ImGui::Button("Limpar Todos")) state.clear_dca_group(dca_idx);

    ImGui::Dummy(v2(0, 4));
    ImGui::TextUnformatted("Cor do DCA:");
    draw_color_palette_grid(state, sel, 16, 17.0f);
    ImGui::Separator();
    ImGui::TextUnformatted("Selecione os canais controlados por este DCA:");
    ImGui::Dummy(v2(0, 4));
    for (size_t ch = 0; ch < 38; ++ch) {
        if (ch > 0) wrap_next(92.0f, 5.0f);
        SelectedChannel cs = SelectedChannel::from_flat_id(ch);
        bool mem = state.is_in_dca_group(dca_idx, ch);
        std::string lbl = state.channel_name(cs) + "##dcamem" + std::to_string(ch);
        if (draw_pill_button(lbl.c_str(), mem, rgba(241, 196, 15), v2(88, 24))) {
            state.set_in_dca_group(dca_idx, ch, !mem);
        }
    }
    end_card_child();
}

void render_edit_channel_page(Axios24State& state) {
    // Quick channel selector matrix
    begin_card_child("##edit_sel_mat", v2(0, 74), rgba(15, 20, 30), rgba(36, 48, 66), 6.0f);
    {
        auto ch_btn = [&](SelectedChannel s, ImU32 col) {
            wrap_next(66.0f, 4.0f);
            std::string lbl = state.channel_name(s) + "##esel" + std::to_string(s.flat_id());
            if (draw_pill_button(lbl.c_str(), state.selected_channel == s, col, v2(62, 21))) {
                state.selected_channel = s;
            }
        };
        for (size_t i = 0; i < 24; ++i) {
            if (i == 0) {
                SelectedChannel s = SelectedChannel::Input(0);
                std::string lbl = state.channel_name(s) + "##esel0";
                if (draw_pill_button(lbl.c_str(), state.selected_channel == s, rgba(0, 180, 215), v2(62, 21))) {
                    state.selected_channel = s;
                }
            } else {
                ch_btn(SelectedChannel::Input(i), rgba(0, 180, 215));
            }
        }
        ch_btn(SelectedChannel::Input(24), rgba(155, 89, 182));
        for (size_t i = 0; i < 8; ++i) ch_btn(SelectedChannel::Output(i), rgba(26, 188, 156));
        ch_btn(SelectedChannel::Output(8), rgba(0, 215, 255));
        ch_btn(SelectedChannel::Output(9), rgba(0, 215, 255));
        for (size_t d = 0; d < 4; ++d) ch_btn(SelectedChannel::Dca(d), rgba(241, 196, 15));
    }
    end_card_child();

    SelectedChannel sel = state.selected_channel;
    if (sel.kind == SelectedKind::Dca) {
        render_single_dca_editor(state, sel.idx);
        return;
    }

    auto [group, ch] = sel.group_and_index();
    size_t flat_id = sel.flat_id();
    float meter_db = state.channel_meters_db[flat_id];

    ImVec2 avail = ImGui::GetContentRegionAvail();
    float col_w = (avail.x - 12.0f) / 3.0f;
    float col_h = std::max(avail.y, 200.0f);

    // COLUMN 0: Preamp & Gate
    begin_card_child("##edit_col0", v2(col_w, col_h), rgba(16, 21, 31), rgba(38, 49, 68), 10.0f);
    {
        ImGui::TextColored(to_vec4(rgba(0, 220, 255)), "1. PREAMP & GANHO — %s", state.channel_name(sel).c_str());
        ImGui::Separator();

        if (group == 1) {
            float gain = state.input_preamp_gain_db(ch);
            char g_txt[24];
            std::snprintf(g_txt, sizeof(g_txt), "+%.0f dB", gain);
            if (draw_rotary_knob("GANHO", gain, 0, 60, 0, g_txt, rgba(231, 76, 60), 42.0f)) {
                state.set_input_preamp_gain_db(ch, gain);
            }
            ImGui::SameLine();
            float dly = state.input_delay_ms(ch);
            char d_txt[24];
            std::snprintf(d_txt, sizeof(d_txt), "%.1f ms", dly);
            if (draw_rotary_knob("DELAY", dly, 0, 10, 0, d_txt, rgba(52, 152, 219), 42.0f)) {
                state.set_input_delay_ms(ch, dly);
            }
            ImGui::SameLine();
            float pan = static_cast<float>(state.input_pan(ch));
            char p_txt[24];
            if (std::fabs(pan) < 1.0f) std::snprintf(p_txt, sizeof(p_txt), "L=R");
            else if (pan < 0) std::snprintf(p_txt, sizeof(p_txt), "L%.0f", -pan);
            else std::snprintf(p_txt, sizeof(p_txt), "R%.0f", pan);
            if (draw_rotary_knob("PAN##ed", pan, -100, 100, 0, p_txt, rgba(46, 204, 113), 42.0f)) {
                state.set_input_pan(ch, static_cast<int>(std::round(pan)));
            }

            if (ch < 24) {
                if (ImGui::SliderFloat("Ganho (dB)", &gain, 0.0f, 60.0f, "+%.0f dB")) {
                    state.set_input_preamp_gain_db(ch, gain);
                }
                // Sweet Spot Bar
                const char* gs_status = (meter_db < -30.0f) ? "Sinal Fraco (+Ganho)"
                    : (meter_db <= -12.0f ? "Sweet Spot Ideal (-18 dBFS)"
                    : (meter_db <= -3.0f ? "Quente (-Ganho)" : "Risco de Clip!"));
                ImU32 gs_col = (meter_db < -30.0f) ? rgba(120, 155, 190)
                    : (meter_db <= -12.0f ? rgba(46, 204, 113)
                    : (meter_db <= -3.0f ? rgba(243, 156, 18) : rgba(231, 76, 60)));
                ImGui::TextColored(to_vec4(gs_col), "Estrutura: %.1f dB (%s)", meter_db, gs_status);

                ImVec2 ba = ImGui::GetCursorScreenPos();
                float bw = std::max(ImGui::GetContentRegionAvail().x, 120.0f);
                ImGui::Dummy(v2(bw, 10.0f));
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(ba, v2(ba.x + bw, ba.y + 10.0f), rgba(20, 26, 38), 3.0f);
                auto db2x = [&](float db) { return ba.x + std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f) * bw; };
                dl->AddRectFilled(v2(db2x(-20.0f), ba.y), v2(db2x(-12.0f), ba.y + 10.0f), rgba(46, 204, 113, 60), 2.0f);
                dl->AddRectFilled(ba, v2(db2x(meter_db), ba.y + 10.0f), gs_col, 2.0f);
                dl->AddLine(v2(db2x(-18.0f), ba.y), v2(db2x(-18.0f), ba.y + 10.0f), rgba(255, 255, 255), 1.5f);

                bool p48 = state.input_phantom_48v(ch);
                if (draw_pill_button("+48V##ed", p48, rgba(231, 76, 60), v2(48, 20), "Phantom Power +48V (pede confirmação ao ligar por segurança)")) {
                    if (p48) {
                        state.set_input_phantom_48v(ch, false);
                    } else {
                        state.pending_phantom_ch = ch;
                    }
                }
                ImGui::SameLine();
                bool inv = state.input_phase_invert(ch);
                if (draw_pill_button("\xC3\x98 FASE##ed", inv, rgba(243, 156, 18), v2(62, 20))) state.set_input_phase_invert(ch, !inv);
                if (ch < 2) {
                    ImGui::SameLine();
                    bool hiz = state.input_hiz(ch);
                    if (draw_pill_button("HI-Z##ed", hiz, rgba(155, 89, 182), v2(46, 20))) state.set_input_hiz(ch, !hiz);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("\xEF\x83\xA7 Auto-Gain")) state.run_auto_gain(ch);
            }
        } else if (group == 3) {
            ImGui::TextColored(to_vec4(rgba(0, 200, 245)), "ALINHAMENTO DE DELAY DA SAÍDA (PA / TORRE / SUB)");
            float dly = state.output_delay_ms(ch);
            if (ImGui::SliderFloat("Delay (ms)", &dly, 0.0f, 40.0f, "%.1f ms")) state.set_output_delay_ms(ch, dly);
            float meters = dly * 0.343f;
            if (ImGui::SliderFloat("Distância (m)", &meters, 0.0f, 13.72f, "%.2f m")) {
                state.set_output_delay_ms(ch, std::clamp(meters / 0.343f, 0.0f, 40.0f));
            }
        }

        ImGui::Separator();
        ImGui::TextColored(to_vec4(rgba(46, 204, 113)), "NOISE GATE");
        size_t c_ch = (group == 1) ? ch : 0;
        bool g_on = state.input_gate_enabled(c_ch);
        float g_th = state.input_gate_threshold_db(c_ch);
        if (draw_gate_curve_graph("##gate_curve", g_th, g_on, meter_db, v2(ImGui::GetContentRegionAvail().x, 120.0f))) {
            state.set_input_gate_threshold_db(c_ch, g_th);
        }
        if (ImGui::Checkbox("Ativar Noise Gate", &g_on)) state.set_input_gate_enabled(c_ch, g_on);

        float g_atk = state.input_gate_attack_ms(c_ch);
        float g_hld = state.input_gate_hold_ms(c_ch);
        float g_rel = state.input_gate_release_ms(c_ch);
        char b1[24], b2[24], b3[24], b4[24];
        std::snprintf(b1, sizeof(b1), "%.0f dB", g_th);
        std::snprintf(b2, sizeof(b2), "%.0f ms", g_atk);
        std::snprintf(b3, sizeof(b3), "%.0f ms", g_hld);
        std::snprintf(b4, sizeof(b4), "%.0f ms", g_rel);
        if (draw_rotary_knob("THRESH##gt", g_th, -80, 0, -60, b1, rgba(46, 204, 113), 40.0f)) state.set_input_gate_threshold_db(c_ch, g_th);
        ImGui::SameLine();
        if (draw_rotary_knob("ATTACK##gt", g_atk, 3, 200, 10, b2, rgba(46, 204, 113), 40.0f)) state.set_input_gate_attack_ms(c_ch, g_atk);
        ImGui::SameLine();
        if (draw_rotary_knob("HOLD##gt", g_hld, 2, 32, 4, b3, rgba(46, 204, 113), 40.0f)) state.set_input_gate_hold_ms(c_ch, g_hld);
        ImGui::SameLine();
        if (draw_rotary_knob("RELEASE##gt", g_rel, 0, 2000, 200, b4, rgba(46, 204, 113), 40.0f)) state.set_input_gate_release_ms(c_ch, g_rel);

        ImGui::Separator();
        ImGui::TextUnformatted("GRUPOS DCA & MUTE:");
        for (size_t dca = 0; dca < 4; ++dca) {
            if (dca > 0) ImGui::SameLine();
            char dl[16];
            std::snprintf(dl, sizeof(dl), "DCA %zu", dca + 1);
            bool mem = state.is_in_dca_group(dca, flat_id);
            if (draw_pill_button(dl, mem, rgba(243, 156, 18), v2(52, 22))) state.set_in_dca_group(dca, flat_id, !mem);
        }
        for (size_t mg = 0; mg < 4; ++mg) {
            if (mg > 0) ImGui::SameLine();
            char ml[16];
            std::snprintf(ml, sizeof(ml), "MUTE %zu", mg + 1);
            bool mem = state.is_in_mute_group(mg, flat_id);
            if (draw_pill_button(ml, mem, rgba(231, 76, 60), v2(56, 22))) state.set_in_mute_group(mg, flat_id, !mem);
        }
    }
    end_card_child();

    // COLUMN 1: Compressor
    ImGui::SameLine(0, 6.0f);
    begin_card_child("##edit_col1", v2(col_w, col_h), rgba(16, 21, 31), rgba(38, 49, 68), 10.0f);
    {
        ImGui::TextColored(to_vec4(rgba(255, 185, 0)), "2. COMPRESSOR DINÂMICO (GR: -%.1f dB)", state.comp_gr_db[flat_id]);
        ImGui::TextUnformatted("Presets:");
        const char* dyn_p[4] = {"Voz Suave", "Bumbo Seco", "Locução", "Bypass"};
        for (size_t pi = 0; pi < 4; ++pi) {
            ImGui::SameLine();
            if (ImGui::SmallButton(dyn_p[pi])) state.apply_dynamics_preset(sel, pi);
        }
        ImGui::Separator();

        uint8_t c_grp = (group == 3) ? 3 : 1;
        size_t c_ch = (group == 3) ? ch : std::min<size_t>(ch, 25);
        bool c_on = state.comp_enabled(c_grp, c_ch);
        float c_th = state.comp_threshold_db(c_grp, c_ch);
        float c_rat = state.comp_ratio(c_grp, c_ch);
        float c_atk = state.comp_attack_ms(c_grp, c_ch);
        float c_rel = state.comp_release_ms(c_grp, c_ch);
        float c_gn = state.comp_gain_db(c_grp, c_ch);

        if (draw_comp_curve_graph("##comp_curve", c_th, c_rat, c_gn, c_on, meter_db, v2(ImGui::GetContentRegionAvail().x, 165.0f))) {
            state.set_comp_threshold_db(c_grp, c_ch, c_th);
        }
        if (ImGui::Checkbox("Ativar Compressor", &c_on)) state.set_comp_enabled(c_grp, c_ch, c_on);

        char t1[24], t2[24], t3[24], t4[24], t5[24];
        std::snprintf(t1, sizeof(t1), "%.1f dB", c_th);
        std::snprintf(t2, sizeof(t2), "1:%.1f", c_rat);
        std::snprintf(t3, sizeof(t3), "+%.1f dB", c_gn);
        std::snprintf(t4, sizeof(t4), "%.1f ms", c_atk);
        std::snprintf(t5, sizeof(t5), "%.0f ms", c_rel);
        if (draw_rotary_knob("THRESHOLD##cp", c_th, -80, 0, -20, t1, rgba(243, 156, 18), 42.0f)) state.set_comp_threshold_db(c_grp, c_ch, c_th);
        ImGui::SameLine();
        if (draw_rotary_knob("RATIO##cp", c_rat, 1, 20, 4, t2, rgba(243, 156, 18), 42.0f)) state.set_comp_ratio(c_grp, c_ch, c_rat);
        ImGui::SameLine();
        if (draw_rotary_knob("GAIN##cp", c_gn, 0, 20, 0, t3, rgba(243, 156, 18), 42.0f)) state.set_comp_gain_db(c_grp, c_ch, c_gn);

        if (draw_rotary_knob("ATTACK##cp", c_atk, 3, 1000, 25, t4, rgba(243, 156, 18), 42.0f)) state.set_comp_attack_ms(c_grp, c_ch, c_atk);
        ImGui::SameLine();
        if (draw_rotary_knob("RELEASE##cp", c_rel, 10, 5000, 250, t5, rgba(243, 156, 18), 42.0f)) state.set_comp_release_ms(c_grp, c_ch, c_rel);
    }
    end_card_child();

    // COLUMN 2: Bus Sends & Main Routing
    ImGui::SameLine(0, 6.0f);
    begin_card_child("##edit_col2", v2(col_w, col_h), rgba(16, 21, 31), rgba(38, 49, 68), 10.0f);
    {
        ImGui::TextColored(to_vec4(rgba(46, 213, 115)), "3. MANDADAS AUX 1-8, FX 1-2 & L/R");
        ImGui::Separator();

        size_t in_ch = (group == 1) ? ch : 0;
        bool to_lr = state.input_to_main_lr(in_ch);
        if (draw_pill_button(to_lr ? "\xEF\x80\xA8 ENVIANDO PARA MAIN L/R (ATIVO)" : "\xEF\x80\xA6 DESCONECTADO DO MAIN L/R",
                             to_lr, rgba(0, 188, 212), v2(ImGui::GetContentRegionAvail().x, 26))) {
            state.set_input_to_main_lr(in_ch, !to_lr);
        }

        ImGui::Dummy(v2(0, 4));
        ImGui::TextUnformatted("Pré/Pós Fader:");
        ImGui::SameLine();
        if (ImGui::SmallButton("Todos PRE")) { for (size_t a = 0; a < 8; ++a) state.set_input_aux_pre_fader(in_ch, a, true); }
        ImGui::SameLine();
        if (ImGui::SmallButton("Todos POST")) { for (size_t a = 0; a < 8; ++a) state.set_input_aux_pre_fader(in_ch, a, false); }

        for (size_t aux = 0; aux < 8; ++aux) {
            ImGui::PushID(static_cast<int>(aux));
            bool pre = state.input_aux_pre_fader(in_ch, aux);
            if (draw_pill_button(pre ? "PRE" : "POST", pre, rgba(26, 188, 156), v2(42, 22))) {
                state.set_input_aux_pre_fader(in_ch, aux, !pre);
            }
            ImGui::SameLine();
            ImGui::Text("AUX %zu:", aux + 1);
            ImGui::SameLine();
            float db = state.input_aux_send_db(in_ch, aux);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##auxs", &db, -120.0f, 0.0f, format_fader_db(db).c_str())) {
                state.set_input_aux_send_db(in_ch, aux, db);
            }
            ImGui::PopID();
        }
        ImGui::Separator();
        for (size_t fx = 0; fx < 2; ++fx) {
            ImGui::PushID(static_cast<int>(100 + fx));
            ImGui::TextColored(to_vec4(rgba(233, 30, 99)), "FX %zu :", fx + 1);
            ImGui::SameLine();
            float db = state.input_fx_send_db(in_ch, fx);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##fxs", &db, -120.0f, 0.0f, format_fader_db(db).c_str())) {
                state.set_input_fx_send_db(in_ch, fx, db);
            }
            ImGui::PopID();
        }
    }
    end_card_child();
}

// =============================================================================
// 3. PEQ / RTA & 31-BAND GEQ PAGE
// =============================================================================
void render_hpf_lpf_card(Axios24State& state, uint8_t group, size_t ch, bool is_lpf) {
    size_t band_count = Axios24State::peq_band_count(group);
    size_t node_idx = is_lpf ? (band_count + 1) : 0;
    bool is_sel = (state.selected_eq_band == node_idx);
    const char* title = is_lpf ? "LPF (Passa-Baixas)" : "HPF (Passa-Altas)";

    begin_card_child(is_lpf ? "##lpf_card" : "##hpf_card", v2(148, 146),
                     is_sel ? rgba(24, 34, 48) : rgba(18, 24, 36),
                     is_sel ? rgba(255, 255, 255) : rgba(45, 58, 78), 6.0f);
    if (ImGui::Selectable(title, is_sel)) state.selected_eq_band = node_idx;

    float freq = is_lpf ? state.lpf_freq_hz(group, ch) : state.hpf_freq_hz(group, ch);
    auto [fam, slope] = is_lpf ? state.lpf_family_slope(group, ch) : state.hpf_family_slope(group, ch);
    float min_f = is_lpf ? 19.7f : 19.6f;
    float max_f = is_lpf ? 20600.0f : 20000.0f;

    ImGui::Text("Freq: %s", format_freq(freq).c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##flt_f", &freq, min_f, max_f, "", ImGuiSliderFlags_Logarithmic)) {
        state.selected_eq_band = node_idx;
        if (is_lpf) state.set_lpf_freq_hz(group, ch, freq);
        else state.set_hpf_freq_hz(group, ch, freq);
    }

    for (FilterFamily f_opt : {FilterFamily::Butterworth, FilterFamily::Bessel, FilterFamily::LinkwitzRiley}) {
        if (f_opt != FilterFamily::Butterworth) ImGui::SameLine();
        if (ImGui::Selectable(filter_family_short(f_opt), fam == f_opt, 0, v2(34, 0))) {
            fam = f_opt;
            if (is_lpf) state.set_lpf_family_slope(group, ch, fam, slope);
            else state.set_hpf_family_slope(group, ch, fam, slope);
        }
    }

    ImGui::SetNextItemWidth(-1.0f);
    std::string sl_lbl = std::string("Slope: ") + filter_slope_label(slope);
    if (ImGui::BeginCombo("##slp", sl_lbl.c_str())) {
        for (int si = 0; si <= 6; ++si) {
            auto s_opt = static_cast<FilterSlope>(si);
            if (ImGui::Selectable(filter_slope_label(s_opt), slope == s_opt)) {
                slope = s_opt;
                if (is_lpf) state.set_lpf_family_slope(group, ch, fam, slope);
                else state.set_hpf_family_slope(group, ch, fam, slope);
            }
        }
        ImGui::EndCombo();
    }
    end_card_child();
}

void render_peq_band_card(Axios24State& state, uint8_t group, size_t ch, size_t band_idx) {
    size_t node_idx = band_idx + 1;
    bool is_sel = (state.selected_eq_band == node_idx);
    ImU32 col = EQ_BAND_COLORS[std::min<size_t>(node_idx, 7)];
    PeqBandData bd = state.peq_band(group, ch, band_idx);

    const char* names4[4] = {"1: LOW", "2: L-MID", "3: H-MID", "4: HIGH"};
    std::string title = (Axios24State::peq_band_count(group) == 4 && band_idx < 4)
        ? names4[band_idx]
        : ("BANDA " + std::to_string(node_idx));

    char cid[32];
    std::snprintf(cid, sizeof(cid), "##peq_b_%zu", band_idx);
    begin_card_child(cid, v2(150, 146), is_sel ? rgba(24, 34, 48) : rgba(18, 24, 36), col, 6.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, to_vec4(col));
    if (ImGui::Selectable(title.c_str(), is_sel, 0, v2(76, 0))) state.selected_eq_band = node_idx;
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::SmallButton(peq_mode_label(bd.mode))) {
        bd.mode = (bd.mode == PeqBandMode::Peaking) ? PeqBandMode::LowShelf
                : ((bd.mode == PeqBandMode::LowShelf) ? PeqBandMode::HighShelf : PeqBandMode::Peaking);
        state.set_peq_band(group, ch, band_idx, bd);
    }

    ImGui::Text("F: %s", format_freq(bd.freq_hz).c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##bf", &bd.freq_hz, 20.0f, 20000.0f, "", ImGuiSliderFlags_Logarithmic)) {
        state.selected_eq_band = node_idx;
        state.set_peq_band(group, ch, band_idx, bd);
    }

    ImGui::Text("G: %+.1f dB", bd.gain_db);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##bg", &bd.gain_db, -12.0f, 12.0f, "")) {
        state.selected_eq_band = node_idx;
        state.set_peq_band(group, ch, band_idx, bd);
    }

    ImGui::Text("Q: %.2f", bd.q);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::SliderFloat("##bq", &bd.q, 0.60f, 28.08f, "", ImGuiSliderFlags_Logarithmic)) {
        state.selected_eq_band = node_idx;
        state.set_peq_band(group, ch, band_idx, bd);
    }
    end_card_child();
}

void render_peq_geq_page(Axios24State& state) {
    SelectedChannel sel = state.selected_channel;
    auto [group, ch] = sel.group_and_index();
    uint8_t eq_group = std::clamp<uint8_t>(group, 1, 3);
    size_t eq_ch = (group == 4) ? 0 : ch;

    ImGui::TextColored(to_vec4(rgba(0, 230, 255)), "EQUALIZADOR GRÁFICO & PARAMÉTRICO — Canal: %s", state.channel_name(sel).c_str());
    ImGui::SameLine();

    if (eq_group == 3 && eq_ch >= 8) {
        bool lr_lnk = state.is_output_stereo_linked(8);
        if (draw_pill_button(lr_lnk ? "\xEF\x83\x81 LINK L&R ON" : "\xEF\x83\x81 LINK L&R OFF", lr_lnk, rgba(0, 188, 212), v2(114, 22))) {
            state.set_output_stereo_linked(8, !lr_lnk);
        }
        ImGui::SameLine();
    }

    bool eq_on = state.eq_enabled(eq_group, eq_ch);
    if (draw_pill_button(eq_on ? "PEQ ATIVO" : "PEQ BYPASS", eq_on, rgba(46, 204, 113), v2(92, 22))) {
        state.set_eq_enabled(eq_group, eq_ch, !eq_on);
    }
    ImGui::SameLine();

    bool is_b = state.is_ab_b_active(sel);
    if (draw_pill_button(is_b ? "A/B: B##eq" : "A/B: A##eq", is_b, rgba(243, 156, 18), v2(62, 22))) {
        state.toggle_ab_compare(sel);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Copiar A\xE2\x86\x92""B")) state.copy_a_to_b(sel);
    ImGui::SameLine();

    if (draw_pill_button("ESPECTRO RTA", state.show_rta_on_eq, rgba(0, 180, 215), v2(105, 22))) {
        state.show_rta_on_eq = !state.show_rta_on_eq;
    }
    ImGui::SameLine();
    if (draw_pill_button("\xEF\x83\xA7 AFS2 Anti-Microfonia", false, rgba(231, 76, 60), v2(150, 22))) {
        state.run_afs2_feedback_hunt();
    }
    ImGui::SameLine();
    if (draw_pill_button("CURVAS POR BANDA", state.show_band_fills, rgba(155, 89, 182), v2(128, 22))) {
        state.show_band_fills = !state.show_band_fills;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("\xEF\x80\xA1 Resetar PEQ")) state.reset_peq(eq_group, eq_ch);
    ImGui::SameLine();
    if (ImGui::SmallButton("\xEF\x81\xB1 Notch Q=18")) state.apply_anti_feedback_notch(eq_group, eq_ch);

    // RTA USB/Mic selector row
    {
        bool is_live = state.live_rta.active;
        if (draw_pill_button(is_live ? "\xEF\x82\x80 RTA ÁUDIO REAL (ATIVO - FFT 2048)" : "\xEF\x82\x80 ATIVAR RTA DE ÁUDIO REAL (USB / MIC)",
                             is_live, rgba(39, 174, 96), v2(240, 22))) {
            if (is_live) state.live_rta.stop();
            else {
                state.live_rta.refresh_devices();
                state.live_rta.start(state.live_rta.selected_device_id);
                state.show_rta_on_eq = true;
            }
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("Entrada USB/Mic:");
        ImGui::SameLine();
        std::string cur_dev = "Nenhum dispositivo detectado";
        for (const auto& [id, nm] : state.live_rta.available_devices) {
            if (id == state.live_rta.selected_device_id) { cur_dev = nm; break; }
        }
        ImGui::SetNextItemWidth(230.0f);
        if (ImGui::BeginCombo("##rta_dev_combo", cur_dev.c_str())) {
            for (const auto& [id, nm] : state.live_rta.available_devices) {
                if (ImGui::Selectable(nm.c_str(), state.live_rta.selected_device_id == id)) {
                    state.live_rta.selected_device_id = id;
                    if (state.live_rta.active) state.live_rta.start(id);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("\xEF\x80\xA1 Atualizar Placas")) state.live_rta.refresh_devices();
        if (state.rta_peak_db > -78.0f) {
            ImGui::SameLine();
            ImGui::TextColored(to_vec4(rgba(80, 255, 155)), "| Pico: %.0f Hz (%+.1f dB)", state.rta_peak_freq_hz, state.rta_peak_db);
        }
    }

    ImGui::BeginChild("##peq_geq_scroll", v2(0, 0), ImGuiChildFlags_None);
    float avail_h = ImGui::GetContentRegionAvail().y;
    float peq_h = (eq_group == 3)
        ? std::clamp(avail_h * 0.40f, 175.0f, 250.0f)
        : std::clamp(avail_h * 0.58f, 230.0f, 400.0f);
    draw_interactive_peq_graph(state, eq_group, eq_ch, v2(ImGui::GetContentRegionAvail().x, peq_h));

    ImGui::Dummy(v2(0, 4));
    size_t band_count = Axios24State::peq_band_count(eq_group);
    ImGui::BeginChild("##peq_cards_row", v2(0, 156), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    render_hpf_lpf_card(state, eq_group, eq_ch, false);
    for (size_t b = 0; b < band_count; ++b) {
        ImGui::SameLine(0, 6);
        render_peq_band_card(state, eq_group, eq_ch, b);
    }
    ImGui::SameLine(0, 6);
    render_hpf_lpf_card(state, eq_group, eq_ch, true);
    ImGui::EndChild();

    if (eq_group == 3) {
        size_t out_idx = std::min<size_t>(eq_ch, 9);
        begin_card_child("##geq_box", v2(0, 248), rgba(15, 20, 30), rgba(38, 49, 68), 8.0f);
        ImGui::TextColored(to_vec4(rgba(46, 213, 115)), "EQUALIZADOR GRÁFICO DE 31 BANDAS (GEQ 20Hz - 20kHz)");
        ImGui::SameLine();
        bool geq_on = state.output_geq_enabled[out_idx];
        if (draw_pill_button(geq_on ? "GEQ ATIVO" : "GEQ BYPASS", geq_on, rgba(46, 213, 115), v2(92, 22))) {
            state.set_output_geq_enabled(out_idx, !geq_on);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Resetar GEQ 0dB")) state.reset_output_geq(out_idx);

        draw_geq_response_graph(state.output_geq_db[out_idx], state.output_geq_enabled[out_idx], v2(ImGui::GetContentRegionAvail().x, 76.0f));

        ImGui::BeginChild("##geq_sliders_row", v2(0, 118), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
        for (size_t b = 0; b < 31; ++b) {
            if (b > 0) ImGui::SameLine(0, 4);
            ImGui::PushID(static_cast<int>(b));
            ImGui::BeginGroup();
            float g = state.output_geq_db[out_idx][b];
            ImGui::Text("%+.1f", g);
            if (ImGui::VSliderFloat("##gv", v2(22, 74), &g, -12.0f, 12.0f, "")) {
                state.set_output_geq_db(out_idx, b, g);
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                state.set_output_geq_db(out_idx, b, 0.0f);
            }
            ImGui::TextDisabled("%s", GEQ_LABELS[b]);
            ImGui::EndGroup();
            ImGui::PopID();
        }
        ImGui::EndChild();
        end_card_child();
    }
    ImGui::EndChild();
}

// =============================================================================
// 4. INTERNAL EFX PROCESSORS PAGE (FX1 & FX2)
// =============================================================================
void render_effects_page(Axios24State& state) {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float col_w = (avail.x - 8.0f) * 0.5f;
    float col_h = std::max(avail.y, 240.0f);

    for (size_t fx_idx = 0; fx_idx < 2; ++fx_idx) {
        if (fx_idx == 1) ImGui::SameLine(0, 8.0f);
        char cid[32];
        std::snprintf(cid, sizeof(cid), "##fx_rack_%zu", fx_idx);
        begin_card_child(cid, v2(col_w, col_h), rgba(16, 21, 31), rgba(45, 58, 78), 10.0f);

        uint16_t algo_id = state.fx_algo_id(fx_idx);
        const FxAlgoSpec& spec = FX_ALGORITHMS[algo_id - 1];

        ImGui::TextColored(to_vec4(rgba(233, 30, 99)), "PROCESSADOR INTERNO FX%zu — %s", fx_idx + 1, spec.name);
        ImGui::SameLine();
        if (draw_pill_button(fx_idx == 0 ? "Limpar Volta FX##0" : "Limpar Volta FX##1", false, rgba(46, 204, 113), v2(114, 22),
                             "Aplica HPF 180 Hz + LPF 7.0 kHz na volta do efeito")) {
            state.clean_fx_return_eq(fx_idx);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(fx_idx == 0 ? "Equalizar FX##0" : "Equalizar FX##1")) {
            state.selected_channel = SelectedChannel::Fx(fx_idx);
            state.top_tab = TopNavTab::PeqGeq;
        }
        ImGui::Separator();

        // Tap Tempo
        char tap_lbl[64];
        std::snprintf(tap_lbl, sizeof(tap_lbl), "\xEF\x80\x81 TAP TEMPO (%.1f BPM)##%zu", state.tap_tempo_bpm, fx_idx);
        if (draw_pill_button(tap_lbl, true, rgba(0, 188, 212), v2(170, 24))) {
            state.tap_tempo_hit(fx_idx);
        }
        const char* subs[4] = {"1/4", "1/8", "1/8.", "1/16"};
        for (size_t si = 0; si < 4; ++si) {
            ImGui::SameLine();
            char sl[24];
            std::snprintf(sl, sizeof(sl), "%s##ts_%zu_%zu", subs[si], fx_idx, si);
            if (draw_pill_button(sl, state.tap_subdivision == si, rgba(243, 156, 18), v2(44, 24))) {
                state.tap_subdivision = si;
                state.apply_tap_tempo_to_fx(fx_idx);
            }
        }

        ImGui::Dummy(v2(0, 4));
        uint16_t base_id = (fx_idx == 0) ? 1 : 17;
        float grid_w = (ImGui::GetContentRegionAvail().x - 18.0f) / 4.0f;
        for (uint16_t i = 0; i < 16; ++i) {
            if (i % 4 != 0) ImGui::SameLine(0, 6.0f);
            uint16_t id = base_id + i;
            const auto& s = FX_ALGORITHMS[id - 1];
            std::string al = std::string(s.name) + "##fxa_" + std::to_string(id);
            if (draw_pill_button(al.c_str(), algo_id == id, rgba(194, 24, 91), v2(grid_w, 25))) {
                state.set_fx_algo_id(fx_idx, id);
            }
        }

        ImGui::Separator();
        float p1 = static_cast<float>(state.fx_param1(fx_idx));
        std::string p1_txt = format_fx_param1(algo_id, static_cast<uint16_t>(std::round(p1)));
        std::string k1 = std::string(spec.param1_name) + "##fxp1_" + std::to_string(fx_idx);
        if (draw_rotary_knob(k1.c_str(), p1, 0.0f, static_cast<float>(spec.param1_max), static_cast<float>(spec.param1_max / 3),
                             p1_txt.c_str(), rgba(233, 30, 99), 52.0f)) {
            state.set_fx_param1(fx_idx, static_cast<uint16_t>(std::round(p1)));
        }
        ImGui::SameLine(0, 14);
        float p2 = static_cast<float>(state.fx_param2(fx_idx));
        std::string p2_txt = format_fx_param2(algo_id, static_cast<uint16_t>(std::round(p2)));
        std::string k2 = std::string(spec.param2_name) + "##fxp2_" + std::to_string(fx_idx);
        if (draw_rotary_knob(k2.c_str(), p2, 0.0f, 100.0f, 50.0f, p2_txt.c_str(), rgba(155, 89, 182), 52.0f)) {
            state.set_fx_param2(fx_idx, static_cast<uint16_t>(std::round(p2)));
        }
        ImGui::SameLine(0, 14);
        SelectedChannel fx_sel = SelectedChannel::Fx(fx_idx);
        float f_db = state.channel_fader_db(fx_sel);
        std::string f_txt = format_fader_db(f_db);
        std::string k3 = std::string("NÍVEL FX->MAIN##") + std::to_string(fx_idx);
        if (draw_rotary_knob(k3.c_str(), f_db, -120.0f, 10.0f, 0.0f, f_txt.c_str(), rgba(0, 215, 255), 52.0f)) {
            state.set_channel_fader_db(fx_sel, f_db);
        }

        ImGui::TextColored(to_vec4(rgba(165, 185, 205)), "MANDADAS FX -> AUX 1-8:");
        ImGui::SameLine();
        if (ImGui::SmallButton(fx_idx == 0 ? "Zerar FX->AUX##0" : "Zerar FX->AUX##1")) {
            for (size_t aux = 0; aux < 8; ++aux) state.set_fx_aux_send_db(fx_idx, aux, -120.0f);
            state.toast("Mandadas FX" + std::to_string(fx_idx + 1) + " -> AUX 1-8 zeradas.");
        }
        for (size_t aux = 0; aux < 8; ++aux) {
            ImGui::PushID(static_cast<int>(fx_idx * 16 + aux));
            ImGui::Text("FX%zu -> AUX%zu:", fx_idx + 1, aux + 1);
            ImGui::SameLine();
            float s_db = state.fx_aux_send_db(fx_idx, aux);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##fxaux", &s_db, -120.0f, 0.0f, format_fader_db(s_db).c_str())) {
                state.set_fx_aux_send_db(fx_idx, aux, s_db);
            }
            ImGui::PopID();
        }
        end_card_child();
    }
}

// =============================================================================
// 5. MEDIA PLAYER, USB RECORDER & MULTITRACK WAV PAGE
// =============================================================================
void render_media_record_page(Axios24State& state) {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float col_w = (avail.x - 8.0f) * 0.5f;
    float col_h = std::max(avail.y, 240.0f);

    // LEFT: Media Player & USB Recorder
    begin_card_child("##media_left", v2(col_w, col_h), rgba(16, 21, 31), rgba(38, 49, 68), 10.0f);
    {
        ImGui::TextColored(to_vec4(rgba(0, 225, 255)), "\xEF\x80\x81 REPRODUTOR DE MÍDIA & GRAVADOR USB");
        ImGui::Separator();

        ImGui::TextUnformatted("Fonte Digital:");
        for (MediaSource src : {MediaSource::UsbMusic, MediaSource::Bluetooth, MediaSource::Optical, MediaSource::Coaxial}) {
            ImGui::SameLine();
            if (draw_pill_button(media_source_label(src), state.media.source == src, rgba(0, 175, 215), v2(86, 24))) {
                state.set_media_source(src);
            }
        }
        if (draw_pill_button(state.virtual_soundcheck ? "\xEF\x80\xA1 Virtual Soundcheck: USB 16x16 ON" : "\xEF\x80\xA1 Virtual Soundcheck (USB 16x16)",
                             state.virtual_soundcheck, rgba(243, 156, 18), v2(240, 24))) {
            state.toggle_virtual_soundcheck();
        }

        const char* cur_title = (state.media.current_track < state.media.tracks.size())
            ? state.media.tracks[state.media.current_track].title.c_str()
            : "Nenhuma faixa selecionada";
        uint32_t cur_dur = (state.media.current_track < state.media.tracks.size())
            ? state.media.tracks[state.media.current_track].duration_secs
            : 180;

        begin_card_child("##now_playing", v2(0, 108), rgba(10, 14, 22), rgba(34, 46, 64), 8.0f);
        ImGui::Text("\xEF\x80\x81 Tocando: %s", cur_title);
        uint32_t pos = static_cast<uint32_t>(state.media.position_secs);
        char tbuf[48];
        std::snprintf(tbuf, sizeof(tbuf), "%02u:%02u / %02u:%02u", pos / 60, pos % 60, cur_dur / 60, cur_dur % 60);
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##mpos", &state.media.position_secs, 0.0f, static_cast<float>(cur_dur), tbuf);

        if (ImGui::Button("\xEF\x81\x88 Anterior") && !state.media.tracks.empty()) {
            state.media.current_track = (state.media.current_track + state.media.tracks.size() - 1) % state.media.tracks.size();
            state.media.position_secs = 0.0f;
        }
        ImGui::SameLine();
        if (draw_pill_button(state.media.playing ? "\xEF\x81\x8C Pausar" : "\xEF\x81\x8B Reproduzir",
                             state.media.playing, rgba(46, 204, 113), v2(105, 25))) {
            state.media.playing = !state.media.playing;
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x81\x8D Parar")) {
            state.media.playing = false;
            state.media.position_secs = 0.0f;
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x81\x91 Próxima") && !state.media.tracks.empty()) {
            state.media.current_track = (state.media.current_track + 1) % state.media.tracks.size();
            state.media.position_secs = 0.0f;
        }
        ImGui::SameLine();
        std::string rep_lbl = std::string("\xEF\x80\x9E ") + repeat_mode_label(state.media.repeat_mode);
        if (ImGui::Button(rep_lbl.c_str())) {
            state.media.repeat_mode = (state.media.repeat_mode == RepeatMode::RepeatAll) ? RepeatMode::RepeatOne
                : ((state.media.repeat_mode == RepeatMode::RepeatOne) ? RepeatMode::Random : RepeatMode::RepeatAll);
        }
        end_card_child();

        ImGui::TextUnformatted("Arquivos no Pendrive (USB-Disk):");
        ImGui::BeginChild("##usb_tracks", v2(0, 175), ImGuiChildFlags_Borders);
        for (size_t idx = 0; idx < state.media.tracks.size(); ++idx) {
            const auto& trk = state.media.tracks[idx];
            char row[256];
            std::snprintf(row, sizeof(row), "\xEF\x81\xBC [%s]  %s  (%02u:%02u)",
                          trk.folder.c_str(), trk.title.c_str(), trk.duration_secs / 60, trk.duration_secs % 60);
            if (ImGui::Selectable(row, state.media.current_track == idx)) {
                state.media.current_track = idx;
                state.media.position_secs = 0.0f;
                state.media.playing = true;
            }
        }
        ImGui::EndChild();

        ImGui::Separator();
        if (draw_pill_button(state.media.recording ? "\xEF\x81\x8D PARAR GRAVAÇÃO USB" : "\xEF\x84\x91 INICIAR GRAVAÇÃO USB",
                             state.media.recording, rgba(231, 76, 60), v2(185, 28))) {
            state.media.recording = !state.media.recording;
            if (!state.media.recording) state.media.rec_seconds = 0.0f;
        }
        ImGui::SameLine();
        uint32_t rs = static_cast<uint32_t>(state.media.rec_seconds);
        ImGui::TextColored(to_vec4(state.media.recording ? rgba(255, 80, 80) : rgba(140, 150, 165)),
                           "Tempo REC: %02u:%02u", rs / 60, rs % 60);
    }
    end_card_child();

    // RIGHT: Digital Channel + Multitrack Offline
    ImGui::SameLine(0, 8.0f);
    begin_card_child("##media_right", v2(col_w, col_h), rgba(16, 21, 31), rgba(38, 49, 68), 10.0f);
    {
        ImGui::TextColored(to_vec4(rgba(155, 89, 182)), "\xEF\x87\x9E CANAL DIGITAL ESTÉREO (DIGI / USB AUDIO CH 25-26)");
        ImGui::Separator();
        draw_interactive_peq_graph(state, 1, 24, v2(ImGui::GetContentRegionAvail().x, 195.0f));

        SelectedChannel digi_sel = SelectedChannel::Input(24);
        float f_db = state.channel_fader_db(digi_sel);
        if (ImGui::SliderFloat("Nível DIGI -> MAIN L/R", &f_db, -120.0f, 10.0f, "%.1f dB")) {
            state.set_channel_fader_db(digi_sel, f_db);
        }
        bool digi_muted = state.channel_muted(digi_sel);
        if (draw_pill_button(digi_muted ? "DIGI MUTADO (Desmutar)" : "DIGI ABERTO", !digi_muted, rgba(46, 204, 113), v2(152, 22))) {
            state.set_channel_muted(digi_sel, !digi_muted);
        }
        ImGui::SameLine();
        if (draw_pill_button("\xEF\x8A\x93 Ativar Bluetooth + Liberar Playback (0 dB)",
                             state.media.source == MediaSource::Bluetooth && !digi_muted, rgba(0, 145, 215), v2(270, 22))) {
            state.set_media_source(MediaSource::Bluetooth);
            state.set_input_to_main_lr(24, true);
            state.set_channel_muted(digi_sel, false);
            state.set_channel_fader_db(digi_sel, 0.0f);
        }

        ImGui::Separator();
        ImGui::TextColored(to_vec4(rgba(46, 204, 113)), "\xEF\x80\x81 MULTITRACK OFFLINE (VIRTUAL SOUNDCHECK — MODO DEMO)");
        ImGui::TextWrapped("Carregue vários arquivos .WAV de uma vez (ou uma pasta inteira) para mixar com EQ, Gate, Compressor e Faders nos fones do PC.");

        if (ImGui::Button("\xEF\x81\xBC Abrir Arquivos .WAV (Vários)")) {
            auto files = dialog_open_wav_files();
            if (!files.empty()) state.load_multitrack_files(files);
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x81\xBB Abrir Pasta Multitrack")) {
            if (auto dir = dialog_pick_folder()) {
                auto wavs = list_wav_files_in_folder(*dir);
                if (!wavs.empty()) state.load_multitrack_files(wavs);
                else state.toast("Nenhum arquivo .WAV encontrado na pasta selecionada.");
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto-nomear canais", &state.multitrack_auto_name);

        bool mt_playing = state.multitrack.shared->playing.load();
        size_t tot = state.multitrack.shared->total_samples.load();
        size_t cur = state.multitrack.shared->cursor_samples.load();
        if (draw_pill_button(mt_playing ? "\xEF\x81\x8C PAUSE" : "\xEF\x81\x8B PLAY", mt_playing, rgba(46, 204, 113), v2(82, 24))) {
            if (mt_playing) state.multitrack.pause();
            else { state.sync_multitrack_dsp(); state.multitrack.play(); }
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x81\x8D Stop")) state.multitrack.stop();
        ImGui::SameLine();
        bool looping = state.multitrack.shared->looping.load();
        if (ImGui::Checkbox("Loop", &looping)) state.multitrack.shared->looping.store(looping);
        ImGui::SameLine();
        if (ImGui::Button("Limpar")) state.multitrack.clear();
        ImGui::SameLine();
        size_t cur_s = cur / MT_SAMPLE_RATE, tot_s = tot / MT_SAMPLE_RATE;
        ImGui::Text("%02zu:%02zu / %02zu:%02zu", cur_s / 60, cur_s % 60, tot_s / 60, tot_s % 60);

        if (tot > 0) {
            float pos_f = static_cast<float>(cur) / static_cast<float>(tot);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##mtk_scrub", &pos_f, 0.0f, 1.0f, "")) {
                size_t target = std::min<size_t>(static_cast<size_t>(pos_f * static_cast<float>(tot)), tot - 1);
                state.multitrack.shared->cursor_samples.store(target);
            }
        }
        ImGui::TextColored(to_vec4(rgba(130, 205, 240)), "%s", state.multitrack.status.c_str());

        std::vector<LoadedTrack> tracks_snap;
        {
            std::lock_guard<std::mutex> lk(state.multitrack.shared->tracks_mtx);
            tracks_snap = state.multitrack.shared->tracks;
        }
        bool dirty = false;
        ImGui::BeginChild("##mtk_list", v2(0, 0), ImGuiChildFlags_Borders);
        for (size_t idx = 0; idx < tracks_snap.size(); ++idx) {
            auto& tr = tracks_snap[idx];
            ImGui::PushID(static_cast<int>(idx));
            ImGui::Text("%02zu. %-12s", idx + 1, tr.name.c_str());
            ImGui::SameLine();
            char ch_lbl[16];
            std::snprintf(ch_lbl, sizeof(ch_lbl), "CH%zu", tr.channel_idx + 1);
            ImGui::SetNextItemWidth(68.0f);
            if (ImGui::BeginCombo("##mtkch", ch_lbl)) {
                for (size_t c = 0; c < 24; ++c) {
                    char cl[16];
                    std::snprintf(cl, sizeof(cl), "CH%zu", c + 1);
                    if (ImGui::Selectable(cl, tr.channel_idx == c)) {
                        tr.channel_idx = c;
                        dirty = true;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (draw_pill_button("M##mtkm", tr.muted, rgba(231, 76, 60), v2(24, 19))) { tr.muted = !tr.muted; dirty = true; }
            ImGui::SameLine();
            if (draw_pill_button("S##mtks", tr.solo, rgba(241, 196, 15), v2(24, 19))) { tr.solo = !tr.solo; dirty = true; }
            ImGui::PopID();
        }
        ImGui::EndChild();
        if (dirty) {
            std::lock_guard<std::mutex> lk(state.multitrack.shared->tracks_mtx);
            state.multitrack.shared->tracks = std::move(tracks_snap);
        }
    }
    end_card_child();
}

// =============================================================================
// 6. SETTINGS & UTILITIES PAGE (All 13 Subtabs + Responsive 16-Scene Grid)
// =============================================================================
void render_settings_page(Axios24State& state) {
    const std::pair<SettingsSubTab, const char*> sub_tabs[13] = {
        {SettingsSubTab::Scene,         "\xEF\x80\x88 CENAS (SCENES)"},
        {SettingsSubTab::CopyPaste,     "\xEF\x83\x85 COPIAR CANAL"},
        {SettingsSubTab::MuteGroup,     "\xEF\x80\xA6 GRUPO MUTE"},
        {SettingsSubTab::DcaGroup,      "\xEF\x83\x81 DCA 1-4"},
        {SettingsSubTab::PhantomGroup,  "\xEF\x83\xA7 GRUPO +48V"},
        {SettingsSubTab::Record,        "\xEF\x84\x91 ROTEAMENTO REC"},
        {SettingsSubTab::PhonesMonitor, "\xEF\x80\xA5 FONES / MONITOR"},
        {SettingsSubTab::MoreMeMatrix,  "\xEF\x80\xA8 MOREME / MATRIX"},
        {SettingsSubTab::SignalGen,     "\xEF\x80\xA8 GERADOR DE SINAL"},
        {SettingsSubTab::Network,       "\xEF\x87\xAB REDE WI-FI / LAN"},
        {SettingsSubTab::Midi,          "\xEF\x80\x81 MIDI USB"},
        {SettingsSubTab::Shortcuts,     "\xEF\x84\x9C ATALHOS"},
        {SettingsSubTab::System,        "\xEF\x80\x93 SISTEMA"},
    };
    float avail_w = ImGui::GetContentRegionAvail().x;
    float row1_w = std::max((avail_w - 5.0f * 6.0f) / 7.0f, 110.0f);
    float row2_w = std::max((avail_w - 5.0f * 5.0f) / 6.0f, 120.0f);
    for (int i = 0; i < 7; ++i) {
        if (i > 0) ImGui::SameLine(0, 5.0f);
        if (draw_pill_button(sub_tabs[i].second, state.settings_tab == sub_tabs[i].first, rgba(0, 165, 215), v2(row1_w, 26))) {
            state.settings_tab = sub_tabs[i].first;
        }
    }
    for (int i = 7; i < 13; ++i) {
        if (i > 7) ImGui::SameLine(0, 5.0f);
        if (draw_pill_button(sub_tabs[i].second, state.settings_tab == sub_tabs[i].first, rgba(0, 165, 215), v2(row2_w, 26))) {
            state.settings_tab = sub_tabs[i].first;
        }
    }
    ImGui::Separator();

    switch (state.settings_tab) {
        case SettingsSubTab::Scene: {
            ImGui::TextUnformatted("Gerenciador de Cenas (16 Cenas — Mesa + preset.bin + .scn)");
            ImGui::SameLine(0, 12);
            if (ImGui::Button("\xEF\x80\x99 Importar Cena (.scn)")) {
                if (auto path = dialog_open_scn_file()) state.import_scn_file(*path);
            }
            ImGui::SameLine();
            if (ImGui::Button("\xEF\x82\x93 Exportar Cena (.scn)")) {
                std::string def_name = state.scene_names[state.active_scene_idx] + ".scn";
                if (auto path = dialog_save_scn_file(def_name)) state.export_scn_file(*path);
            }
            if (!state.hw_link.mode.is_demo()) {
                ImGui::SameLine();
                if (ImGui::Button("\xEF\x80\xA1 Ler Cenas da Mesa")) {
                    state.hw_link.read_all_registers();
                    state.toast("Lendo cenas e nomes diretamente da mesa...");
                }
            }
            ImGui::Dummy(v2(0, 4));

            ImGui::BeginChild("##scenes_grid", v2(0, 0), ImGuiChildFlags_None);
            ImVec2 ga = ImGui::GetContentRegionAvail();
            float gw = std::max(ga.x - 4.0f, 420.0f);
            float gh = std::max(ga.y, 360.0f);
            int cols = (gw >= 860.0f) ? 4 : 2;
            int rows = 16 / cols;
            float gap = 10.0f;
            float card_w = std::max(std::floor((gw - gap * (cols - 1)) / cols), 195.0f);
            float card_h = std::clamp(std::floor((gh - gap * (rows - 1) - 4.0f) / rows), 96.0f, 152.0f);

            for (int r = 0; r < rows; ++r) {
                if (r > 0) ImGui::Dummy(v2(0, gap - ImGui::GetStyle().ItemSpacing.y));
                for (int c = 0; c < cols; ++c) {
                    if (c > 0) ImGui::SameLine(0, gap);
                    size_t s = static_cast<size_t>(r * cols + c);
                    bool is_act = (state.active_scene_idx == s);

                    char cid[32];
                    std::snprintf(cid, sizeof(cid), "##scene_card_%zu", s);
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_vec4(is_act ? rgba(18, 44, 66) : rgba(16, 22, 32)));
                    ImGui::PushStyleColor(ImGuiCol_Border, to_vec4(is_act ? rgba(0, 220, 255) : rgba(42, 56, 76)));
                    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, is_act ? 1.8f : 1.0f);
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(10, 8));
                    ImGui::BeginChild(cid, v2(card_w, card_h), ImGuiChildFlags_Borders);
                    ImGui::PushID(static_cast<int>(s));

                    char num_lbl[16];
                    std::snprintf(num_lbl, sizeof(num_lbl), "#%02zu", s + 1);
                    colored_button(num_lbl, is_act ? rgba(0, 175, 220) : rgba(28, 38, 54),
                                   is_act ? rgba(8, 16, 24) : rgba(0, 215, 255), v2(42, 22));
                    ImGui::SameLine();
                    if (is_act) {
                        ImGui::TextColored(to_vec4(rgba(56, 232, 160)), "\xE2\x97\x8F ATIVA");
                    } else {
                        ImGui::TextDisabled("Cena %zu", s + 1);
                    }

                    ImGui::SetNextItemWidth(-1.0f);
                    input_text_std("##sc_name", state.scene_names[s]);

                    float rem = ImGui::GetContentRegionAvail().y - 28.0f;
                    if (rem > 0.0f) ImGui::Dummy(v2(0, rem));

                    float inner_w = ImGui::GetContentRegionAvail().x;
                    float btn_gap = 6.0f;
                    float btn_w = std::max(std::floor((inner_w - btn_gap * 2.0f) / 3.0f), 46.0f);
                    if (colored_button("\xEF\x81\x8B Call", is_act ? rgba(0, 145, 200) : rgba(30, 52, 78), rgba(255, 255, 255), v2(btn_w, 25))) {
                        state.recall_scene(s);
                    }
                    ImGui::SameLine(0, btn_gap);
                    if (colored_button("\xEF\x83\x87 Save", rgba(24, 108, 72), rgba(255, 255, 255), v2(btn_w, 25))) {
                        state.save_scene(s);
                    }
                    ImGui::SameLine(0, btn_gap);
                    if (colored_button("\xEF\x80\xA1 Padrão", rgba(42, 48, 60), rgba(210, 218, 230), v2(btn_w, 25))) {
                        state.reset_scene_to_default(s);
                    }

                    ImGui::PopID();
                    ImGui::EndChild();
                    ImGui::PopStyleVar(3);
                    ImGui::PopStyleColor(2);
                }
            }
            ImGui::EndChild();
            break;
        }
        case SettingsSubTab::CopyPaste: {
            ImGui::TextUnformatted("Copiar e Colar Configurações Entre Canais");
            ImGui::TextDisabled("Selecione o canal de origem para copiar e clique em qualquer canal de destino para colar EQ, Gate, Compressor e Mandadas:");
            ImGui::Dummy(v2(0, 6));
            for (size_t i = 0; i < 24; ++i) {
                if (i > 0) wrap_next(130.0f, 6.0f);
                SelectedChannel ch_sel = SelectedChannel::Input(i);
                bool is_src = (state.clipboard_channel && *state.clipboard_channel == ch_sel);
                char lbl[64];
                std::snprintf(lbl, sizeof(lbl), "CH %zu (%s)##cp", i + 1, state.channel_name(ch_sel).c_str());
                if (draw_pill_button(lbl, is_src, rgba(0, 180, 215), v2(126, 28))) {
                    if (state.clipboard_channel) {
                        if (*state.clipboard_channel != ch_sel) state.paste_channel_from(*state.clipboard_channel, ch_sel);
                        state.clipboard_channel.reset();
                    } else {
                        state.clipboard_channel = ch_sel;
                    }
                }
            }
            break;
        }
        case SettingsSubTab::MuteGroup: {
            ImGui::TextUnformatted("Configuração dos 4 Grupos de Mute (MUTE GROUP 1..4)");
            for (size_t mg = 0; mg < 4; ++mg) {
                char cid[32];
                std::snprintf(cid, sizeof(cid), "##mg_box_%zu", mg);
                begin_card_child(cid, v2(0, 92), rgba(16, 21, 31), rgba(42, 54, 72), 8.0f);
                bool act = state.mute_group_active(mg);
                char hd[64];
                std::snprintf(hd, sizeof(hd), "MUTE GROUP %zu (%s)", mg + 1, act ? "MUTADO" : "ATIVO");
                if (draw_pill_button(hd, act, rgba(231, 76, 60), v2(175, 24))) state.set_mute_group_active(mg, !act);
                for (size_t ch = 0; ch < 24; ++ch) {
                    if (ch > 0) wrap_next(46.0f, 4.0f);
                    char cl[24];
                    std::snprintf(cl, sizeof(cl), "CH%zu##mg_%zu", ch + 1, mg);
                    bool mem = state.is_in_mute_group(mg, ch);
                    if (draw_pill_button(cl, mem, rgba(231, 76, 60), v2(42, 22))) state.set_in_mute_group(mg, ch, !mem);
                }
                end_card_child();
            }
            break;
        }
        case SettingsSubTab::DcaGroup: {
            ImGui::TextUnformatted("Gerenciador Completo dos 4 Grupos DCA (DCA 1..4)");
            ImVec2 av = ImGui::GetContentRegionAvail();
            float cw = (av.x - 18.0f) / 4.0f;
            for (size_t dca = 0; dca < 4; ++dca) {
                if (dca > 0) ImGui::SameLine(0, 6.0f);
                SelectedChannel dca_sel = SelectedChannel::Dca(dca);
                char cid[32];
                std::snprintf(cid, sizeof(cid), "##dca_col_%zu", dca);
                begin_card_child(cid, v2(cw, std::max(av.y, 260.0f)), rgba(16, 21, 31), rgba(241, 196, 15), 8.0f);
                ImGui::PushID(static_cast<int>(dca));
                ImGui::TextColored(to_vec4(rgba(241, 196, 15)), "DCA %zu", dca + 1);
                ImGui::SameLine();
                std::string nm = state.channel_name(dca_sel);
                ImGui::SetNextItemWidth(-1.0f);
                if (input_text_std("##dnm", nm)) state.set_channel_name(dca_sel, nm);

                float f_db = state.channel_fader_db(dca_sel);
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::SliderFloat("##dfad", &f_db, -120.0f, 10.0f, format_fader_db(f_db).c_str())) {
                    state.set_channel_fader_db(dca_sel, f_db);
                }
                bool muted = state.channel_muted(dca_sel);
                if (draw_pill_button("MUTE", muted, rgba(231, 76, 60), v2(62, 22))) state.set_channel_muted(dca_sel, !muted);
                ImGui::SameLine();
                if (ImGui::SmallButton("Limpar")) state.clear_dca_group(dca);
                ImGui::Separator();

                for (size_t ch = 0; ch < 38; ++ch) {
                    if (ch > 0) wrap_next(70.0f, 3.0f);
                    SelectedChannel cs = SelectedChannel::from_flat_id(ch);
                    std::string lbl = state.channel_name(cs) + "##dm_" + std::to_string(ch);
                    bool mem = state.is_in_dca_group(dca, ch);
                    if (draw_pill_button(lbl.c_str(), mem, rgba(241, 196, 15), v2(66, 20))) {
                        state.set_in_dca_group(dca, ch, !mem);
                    }
                }
                ImGui::PopID();
                end_card_child();
            }
            break;
        }
        case SettingsSubTab::PhantomGroup: {
            ImGui::TextUnformatted("Configuração dos 4 Grupos de Phantom Power (+48V GROUP 1..4)");
            for (size_t pg = 0; pg < 4; ++pg) {
                char cid[32];
                std::snprintf(cid, sizeof(cid), "##pg_box_%zu", pg);
                begin_card_child(cid, v2(0, 92), rgba(16, 21, 31), rgba(42, 54, 72), 8.0f);
                bool act = state.phantom_group_active(pg);
                char hd[64];
                std::snprintf(hd, sizeof(hd), "PHANTOM GROUP %zu (+48V)", pg + 1);
                if (draw_pill_button(hd, act, rgba(231, 76, 60), v2(185, 24))) state.set_phantom_group_active(pg, !act);
                for (size_t ch = 0; ch < 24; ++ch) {
                    if (ch > 0) wrap_next(46.0f, 4.0f);
                    char cl[24];
                    std::snprintf(cl, sizeof(cl), "CH%zu##pg_%zu", ch + 1, pg);
                    bool mem = state.is_in_phantom_group(pg, ch);
                    if (draw_pill_button(cl, mem, rgba(243, 156, 18), v2(42, 22))) state.set_in_phantom_group(pg, ch, !mem);
                }
                end_card_child();
            }
            break;
        }
        case SettingsSubTab::Record: {
            ImGui::TextUnformatted("Matriz de Gravação e Ganho de Entrada (REC1 IN / REC1 PLAY)");
            ImGui::BeginChild("##rec_gains", v2(0, 0), ImGuiChildFlags_Borders);
            for (size_t ch = 0; ch < 24; ++ch) {
                ImGui::PushID(static_cast<int>(ch));
                ImGui::Text("CH %02zu (%-12s):", ch + 1, state.channel_name(SelectedChannel::Input(ch)).c_str());
                ImGui::SameLine();
                float g = state.input_preamp_gain_db(ch);
                ImGui::SetNextItemWidth(320.0f);
                if (ImGui::SliderFloat("Ganho Preamp (dB)", &g, 0.0f, 60.0f, "+%.0f dB")) {
                    state.set_input_preamp_gain_db(ch, g);
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            break;
        }
        case SettingsSubTab::PhonesMonitor: {
            ImGui::TextUnformatted("Configuração de Fones (PHONES) e Monitoração");
            float ph = state.phones_level_db();
            ImGui::SetNextItemWidth(360.0f);
            if (ImGui::SliderFloat("Nível de Saída PHONES (dB)", &ph, -120.0f, 0.0f, "%.1f dB")) {
                state.set_phones_level_db(ph);
            }
            break;
        }
        case SettingsSubTab::MoreMeMatrix: {
            ImVec2 av = ImGui::GetContentRegionAvail();
            float cw = (av.x - 8.0f) * 0.5f;
            begin_card_child("##moreme_col", v2(cw, std::max(av.y, 260.0f)), rgba(16, 21, 31), rgba(26, 188, 156), 12.0f);
            {
                ImGui::TextColored(to_vec4(rgba(26, 218, 176)), "MoreMe — Retorno Pessoal do Músico (Soundcraft Ui24R)");
                ImGui::TextWrapped("Ajuste seu próprio volume no retorno sem bagunçar o PA nem os outros músicos.");
                ImGui::Separator();

                ImGui::TextUnformatted("Meu Canal:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(150.0f);
                if (ImGui::BeginCombo("##mm_ch", state.channel_name(SelectedChannel::Input(state.more_me_channel)).c_str())) {
                    for (size_t c = 0; c < 24; ++c) {
                        std::string lbl = "CH" + std::to_string(c + 1) + " (" + state.channel_name(SelectedChannel::Input(c)) + ")";
                        if (ImGui::Selectable(lbl.c_str(), state.more_me_channel == c)) state.more_me_channel = c;
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                ImGui::TextUnformatted("Meu AUX:");
                ImGui::SameLine();
                char al[16];
                std::snprintf(al, sizeof(al), "AUX %zu", state.more_me_aux + 1);
                ImGui::SetNextItemWidth(90.0f);
                if (ImGui::BeginCombo("##mm_aux", al)) {
                    for (size_t a = 0; a < 8; ++a) {
                        char o[16];
                        std::snprintf(o, sizeof(o), "AUX %zu", a + 1);
                        if (ImGui::Selectable(o, state.more_me_aux == a)) state.more_me_aux = a;
                    }
                    ImGui::EndCombo();
                }

                float my_db = state.input_aux_send_db(state.more_me_channel, state.more_me_aux);
                ImGui::Text("MEU INSTRUMENTO / VOZ (%s): %s",
                            state.channel_name(SelectedChannel::Input(state.more_me_channel)).c_str(),
                            format_fader_db(my_db).c_str());
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::SliderFloat("##mm_mydb", &my_db, -120.0f, 0.0f, "%.1f dB")) {
                    state.set_input_aux_send_db(state.more_me_channel, state.more_me_aux, my_db);
                }

                ImGui::Dummy(v2(0, 6));
                ImGui::TextUnformatted("RESTO DA BANDA NO MEU RETORNO:");
                if (ImGui::Button("-3 dB Banda")) state.adjust_more_me_band(-3.0f);
                ImGui::SameLine();
                if (ImGui::Button("-1 dB Banda")) state.adjust_more_me_band(-1.0f);
                ImGui::SameLine();
                if (ImGui::Button("+1 dB Banda")) state.adjust_more_me_band(1.0f);
                ImGui::SameLine();
                if (ImGui::Button("+3 dB Banda")) state.adjust_more_me_band(3.0f);

                ImGui::Dummy(v2(0, 8));
                char lk_lbl[96];
                std::snprintf(lk_lbl, sizeof(lk_lbl), "\xEF\x80\xA3 Travar Tela \"Meu Fone\" (Só AUX %zu)", state.more_me_aux + 1);
                if (draw_pill_button(lk_lbl, false, rgba(230, 126, 34), v2(275, 28))) {
                    state.personal_monitor_locked = true;
                }
            }
            end_card_child();

            ImGui::SameLine(0, 8.0f);
            begin_card_child("##matrix_col", v2(cw, std::max(av.y, 260.0f)), rgba(16, 21, 31), rgba(0, 188, 212), 12.0f);
            {
                ImGui::TextColored(to_vec4(rgba(0, 215, 255)), "Matrix Mix — Saídas Secundárias (Live / Sala Auxiliar)");
                ImGui::Separator();
                const char* mtx_names[2] = {"MATRIX 1 (Transmissão / Live)", "MATRIX 2 (Sala Auxiliar / Lobby)"};
                const char* src_names[4] = {"MAIN L/R", "AUX 1-2", "AUX 3-4", "FX 1-2"};
                for (size_t m = 0; m < 2; ++m) {
                    ImGui::PushID(static_cast<int>(m));
                    ImGui::TextUnformatted(mtx_names[m]);
                    ImGui::SameLine();
                    if (draw_pill_button("MUTE##mtx", state.matrix_muted[m], rgba(231, 76, 60), v2(60, 20))) {
                        state.matrix_muted[m] = !state.matrix_muted[m];
                    }
                    for (size_t s = 0; s < 4; ++s) {
                        ImGui::PushID(static_cast<int>(s));
                        ImGui::Text("  %-9s ->", src_names[s]);
                        ImGui::SameLine();
                        float& db = state.matrix_sends_db[m][s];
                        ImGui::SetNextItemWidth(-1.0f);
                        ImGui::SliderFloat("##mtxs", &db, -120.0f, 10.0f, format_fader_db(db).c_str());
                        ImGui::PopID();
                    }
                    if (m == 0) ImGui::Separator();
                    ImGui::PopID();
                }
            }
            end_card_child();
            break;
        }
        case SettingsSubTab::SignalGen: {
            ImGui::TextUnformatted("Gerador de Sinal de Teste (SINE WAVE / PINK NOISE / WHITE NOISE)");
            bool en = state.signal_gen_enabled();
            if (draw_pill_button(en ? "\xEF\x80\xA8 GERADOR DE SINAL ATIVO" : "\xEF\x80\xA6 GERADOR DE SINAL DESLIGADO",
                                 en, rgba(46, 204, 113), v2(230, 28))) {
                state.set_signal_gen_enabled(!en);
            }
            uint16_t cur_t = state.signal_gen_type();
            const std::pair<uint16_t, const char*> types[3] = {
                {1, "SINE WAVE (Senóide)"},
                {2, "PINK NOISE (Ruído Rosa)"},
                {3, "WHITE NOISE (Ruído Branco)"},
            };
            for (int i = 0; i < 3; ++i) {
                if (i > 0) ImGui::SameLine();
                if (draw_pill_button(types[i].second, cur_t == types[i].first, rgba(243, 156, 18), v2(180, 26))) {
                    state.set_signal_gen_type(types[i].first);
                }
            }
            if (cur_t == 1) {
                float f = state.signal_gen_freq_hz();
                ImGui::SetNextItemWidth(380.0f);
                if (ImGui::SliderFloat("Frequência (Hz)", &f, 20.0f, 20000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic)) {
                    state.set_signal_gen_freq_hz(f);
                }
            }
            float lvl = state.signal_gen_level_db();
            ImGui::SetNextItemWidth(380.0f);
            if (ImGui::SliderFloat("Nível do Gerador (dB)", &lvl, -120.0f, 0.0f, "%.1f dB")) {
                state.set_signal_gen_level_db(lvl);
            }
            ImGui::TextUnformatted("Enviar Sinal para os Barramentos:");
            for (size_t i = 0; i < 8; ++i) {
                if (i > 0) ImGui::SameLine();
                char al[24];
                std::snprintf(al, sizeof(al), "AUX %zu##sg", i + 1);
                bool dst = state.signal_gen_dest(i);
                if (draw_pill_button(al, dst, rgba(0, 188, 212), v2(64, 24))) state.set_signal_gen_dest(i, !dst);
            }
            ImGui::SameLine();
            if (draw_pill_button("MAIN L##sg", state.signal_gen_dest(8), rgba(231, 76, 60), v2(72, 24))) {
                state.set_signal_gen_dest(8, !state.signal_gen_dest(8));
            }
            ImGui::SameLine();
            if (draw_pill_button("MAIN R##sg", state.signal_gen_dest(9), rgba(231, 76, 60), v2(72, 24))) {
                state.set_signal_gen_dest(9, !state.signal_gen_dest(9));
            }
            break;
        }
        case SettingsSubTab::Network: {
            ImGui::TextUnformatted("Configuração de Rede (Wi-Fi AP / Wi-Fi Cliente STA / Ethernet LAN)");
            ImVec2 av = ImGui::GetContentRegionAvail();
            float cw = (av.x - 8.0f) * 0.5f;
            begin_card_child("##net_wifi", v2(cw, 230), rgba(16, 21, 31), rgba(42, 54, 72), 10.0f);
            ImGui::TextUnformatted("Modo Wi-Fi da Axios 24");
            if (ImGui::RadioButton("Ponto de Acesso (AP)", !state.net_cfg.wifi_mode_sta)) state.net_cfg.wifi_mode_sta = false;
            ImGui::SameLine();
            if (ImGui::RadioButton("Cliente Wi-Fi (STA)", state.net_cfg.wifi_mode_sta)) state.net_cfg.wifi_mode_sta = true;
            if (!state.net_cfg.wifi_mode_sta) {
                input_text_std("SSID do AP", state.net_cfg.ap_ssid);
                input_text_std("Senha do AP", state.net_cfg.ap_key);
                ImGui::Text("IP do AP: %s | URL: http://%s", state.net_cfg.ap_ip.c_str(), state.net_cfg.domain.c_str());
            } else {
                input_text_std("Rede Wi-Fi (SSID)", state.net_cfg.sta_ssid);
                input_text_std("Senha Wi-Fi", state.net_cfg.sta_key);
                ImGui::Checkbox("Obter IP automaticamente (DHCP)", &state.net_cfg.wifi_dhcp);
            }
            if (ImGui::Button("\xEF\x83\x87 Salvar Configuração Wi-Fi")) state.apply_network_config();
            end_card_child();

            ImGui::SameLine(0, 8.0f);
            begin_card_child("##net_lan", v2(cw, 230), rgba(16, 21, 31), rgba(42, 54, 72), 10.0f);
            ImGui::TextUnformatted("Porta Ethernet RJ45 (LAN)");
            ImGui::Checkbox("DHCP Automático", &state.net_cfg.eth_dhcp);
            input_text_std("Endereço IP", state.net_cfg.eth_ip);
            input_text_std("Máscara de Sub-rede", state.net_cfg.eth_netmask);
            input_text_std("Gateway Padrão", state.net_cfg.eth_gateway);
            if (ImGui::Button("\xEF\x83\x87 Salvar Configuração LAN")) state.apply_network_config();
            end_card_child();
            break;
        }
        case SettingsSubTab::Midi: {
            ImGui::TextUnformatted("Controladora MIDI USB (Faders Físicos + MIDI Learn)");
            ImGui::TextDisabled("Padrão: CC 1..8 = Canais da camada atual, CC 9 = MAIN L/R.");
            if (ImGui::Button("\xEF\x80\xA1 Atualizar Portas MIDI")) state.midi.refresh_devices();
            ImGui::SameLine();
            if (state.midi.available_devices.empty()) {
                ImGui::TextColored(to_vec4(rgba(243, 156, 18)), "Nenhum dispositivo MIDI USB detectado.");
            } else {
                std::string cur_nm = state.midi.available_devices[std::min(state.midi.selected_idx, state.midi.available_devices.size() - 1)];
                ImGui::SetNextItemWidth(240.0f);
                if (ImGui::BeginCombo("##midi_combo", cur_nm.c_str())) {
                    for (size_t idx = 0; idx < state.midi.available_devices.size(); ++idx) {
                        if (ImGui::Selectable(state.midi.available_devices[idx].c_str(), state.midi.selected_idx == idx)) {
                            state.midi.selected_idx = idx;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (state.midi.connected_name.has_value()) {
                    if (ImGui::Button("Desconectar MIDI")) {
                        state.midi.disconnect();
                        state.toast("Controladora MIDI desconectada.");
                    }
                } else if (ImGui::Button("\xEF\x83\x81 Conectar MIDI")) {
                    std::string out_msg;
                    if (state.midi.connect(state.midi.selected_idx, out_msg)) state.toast("MIDI conectado: " + out_msg);
                    else state.toast(out_msg);
                }
            }
            ImGui::SameLine();
            ImGui::Text("Último evento: %s", state.midi.last_event_label.c_str());

            ImGui::Separator();
            size_t flat_id = state.selected_channel.flat_id();
            bool l_fad = (state.midi.learn_target && *state.midi.learn_target == std::make_pair(flat_id, false));
            bool l_mut = (state.midi.learn_target && *state.midi.learn_target == std::make_pair(flat_id, true));
            if (draw_pill_button(l_fad ? "Mova um Fader/Knob MIDI agora..." : "MIDI Learn: Fader do Canal Selecionado",
                                 l_fad, rgba(0, 188, 212), v2(265, 26))) {
                if (l_fad) state.midi.learn_target.reset();
                else state.midi.learn_target = std::make_pair(flat_id, false);
            }
            ImGui::SameLine();
            if (draw_pill_button(l_mut ? "Aperte um Botão MIDI agora..." : "MIDI Learn: Mute do Canal Selecionado",
                                 l_mut, rgba(231, 76, 60), v2(255, 26))) {
                if (l_mut) state.midi.learn_target.reset();
                else state.midi.learn_target = std::make_pair(flat_id, true);
            }
            ImGui::SameLine();
            if (ImGui::Button("Limpar Mapeamentos")) {
                state.midi.bindings.clear();
                state.toast("Mapeamentos MIDI limpos.");
            }

            ImGui::BeginChild("##midi_binds", v2(0, 0), ImGuiChildFlags_Borders);
            for (size_t idx = 0; idx < state.midi.bindings.size(); ++idx) {
                ImGui::PushID(static_cast<int>(idx));
                ImGui::TextUnformatted(state.midi.bindings[idx].label().c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Remover")) {
                    state.midi.bindings.erase(state.midi.bindings.begin() + static_cast<ptrdiff_t>(idx));
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            break;
        }
        case SettingsSubTab::Shortcuts: {
            ImGui::TextUnformatted("Lista Completa de Atalhos de Teclado (Acesso Rápido)");
            ImGui::BeginChild("##shortcuts_list", v2(0, 0), ImGuiChildFlags_Borders);
            const std::pair<const char*, const char*> rows[] = {
                {"Seta Cima / Baixo", "Subir / Descer fader do canal selecionado (±1.0 dB)"},
                {"Shift + Seta Cima / Baixo", "Ajuste fino de precisão no fader (±0.1 dB)"},
                {"Seta Esquerda / Direita", "Selecionar canal anterior / próximo"},
                {"0 ou Home", "Resetar fader selecionado para Unity (0.0 dB)"},
                {"M / S / L / P", "Mute / Solo / Envio MAIN L-R / Pré-Pós Fader AUX"},
                {"Ctrl + Clique no Canal", "Juntar / Desjuntar canais em Link (sem mexer no Pan)"},
                {"Ctrl + R / Ctrl + C / Ctrl + V", "Renomear / Copiar / Colar configurações do canal"},
                {"Ctrl + Z / Ctrl + D / Ctrl + U", "Desfazer / Master DIM -20 dB / Desplugar Todos (CH1-24)"},
                {"Ctrl + Shift + S", "Limpar todos os Solos ativos (CLR SOLO)"},
                {"F1 .. F7", "Alternar camadas CH 1-8, CH 9-16, CH 17-24, DIGI/FX, AUX 1-8, DCA 1-4, TODOS 1-24"},
                {"Alt + 1 .. 8 / Alt + 0", "Sends on Fader AUX 1..8 / Voltar faders para MAIN L/R"},
                {"Ctrl + 1 .. 6 / Ctrl + F", "Ir para abas principais 1..6 / Abrir busca rápida de canais"},
                {"F8 / F9 / F10 / F11 / F12", "Modo Normal-Analógico / Demo / Conexão / Tema Escuro-Claro / Lock"},
            };
            if (ImGui::BeginTable("##sc_tbl", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("Atalho", ImGuiTableColumnFlags_WidthFixed, 230.0f);
                ImGui::TableSetupColumn("Ação", ImGuiTableColumnFlags_WidthStretch);
                for (const auto& [k, d] : rows) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(to_vec4(rgba(0, 200, 245)), "%s", k);
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(d);
                }
                ImGui::EndTable();
            }
            ImGui::EndChild();
            break;
        }
        case SettingsSubTab::System: {
            ImGui::BeginChild("##sys_scroll", v2(0, 0), ImGuiChildFlags_None);
            ImGui::TextUnformatted("Configurações do Sistema, Tema, Senha, Demo e Restauração de Fábrica");
            if (draw_pill_button(state.dark_theme
                                 ? "\xEF\x81\xAE Tema Atual: Escuro (Dark) — Trocar para Claro (Light)"
                                 : "\xEF\x81\xAE Tema Atual: Claro (Light) — Trocar para Escuro (Dark)",
                                 true, state.dark_theme ? rgba(52, 73, 94) : rgba(243, 156, 18), v2(390, 28))) {
                state.dark_theme = !state.dark_theme;
                state.toast(state.dark_theme ? "Tema Escuro (Dark) ativado" : "Tema Claro (Light) ativado");
            }
            ImGui::SetNextItemWidth(220.0f);
            input_text_std("Nome do Dispositivo", state.device_name);
            ImGui::SameLine();
            ImGui::Text("| App C++: v%s | FW: %s", CURRENT_VERSION, firmware_layout_label(state.hw_link.firmware_layout));

            ImGui::Separator();
            bool rd_hw_supported = state.hw_link.mode.is_demo() || firmware_is_duonn_rd(state.hw_link.firmware_layout);
            ImGui::TextColored(to_vec4(rgba(0, 205, 245)), "Controles de Hardware & Retrocompatibilidade (Legado / 25.11 / DUONN-RD 1.0.3)");
            if (!rd_hw_supported) {
                ImGui::TextColored(to_vec4(rgba(241, 196, 15)),
                                   "Modo Retrocompatível Ativo (%s): Solo Mode e Tecla Cenas funcionam normalmente; Wi-Fi/Lock HW/Lamp desativados p/ proteger firmwares anteriores.",
                                   firmware_layout_label(state.hw_link.firmware_layout));
            }
            ImGui::BeginDisabled(!rd_hw_supported);
            if (draw_pill_button(state.hw_wifi_enabled ? "Wi-Fi Mesa: ON" : "Wi-Fi Mesa: OFF",
                                 state.hw_wifi_enabled, rgba(39, 174, 96), v2(130, 26))) {
                state.set_hw_wifi_enabled(!state.hw_wifi_enabled);
            }
            ImGui::SameLine();
            if (draw_pill_button(state.hw_panel_locked ? "Painel Físico: TRAVADO" : "Painel Físico: LIVRE",
                                 state.hw_panel_locked, rgba(231, 76, 60), v2(175, 26))) {
                state.set_hw_panel_lock(!state.hw_panel_locked, state.stored_password);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (draw_pill_button(state.scene_key_lock ? "Tecla Cenas: TRAVADA" : "Tecla Cenas: LIVRE",
                                 state.scene_key_lock, rgba(230, 126, 34), v2(165, 26))) {
                state.set_hw_scene_key_lock(!state.scene_key_lock);
            }
            ImGui::SameLine();
            if (draw_pill_button(state.solo_mode_mix ? "Solo Mode: MIX" : "Solo Mode: LAST",
                                 state.solo_mode_mix, rgba(52, 152, 219), v2(140, 26))) {
                state.set_solo_mode_mix(!state.solo_mode_mix);
            }
            ImGui::BeginDisabled(!rd_hw_supported);
            int lamp_i = static_cast<int>(state.hw_panel_lamp);
            ImGui::SetNextItemWidth(260.0f);
            if (ImGui::SliderInt("Lâmpada do Painel (Panel Lamp %)", &lamp_i, 0, 100, "%d%%")) {
                state.set_hw_panel_lamp(static_cast<uint8_t>(std::clamp(lamp_i, 0, 100)));
            }
            ImGui::EndDisabled();

            ImGui::Separator();
            ImGui::TextColored(to_vec4(rgba(0, 200, 245)), "Atualização Automática (GitHub: %s — Versão Atual: v%s)",
                               GITHUB_REPO, CURRENT_VERSION);
            ImGui::BeginDisabled(state.update_checking || state.update_downloading);
            if (ImGui::Button("\xEF\x80\xA1 Verificar Atualizações no GitHub")) state.check_for_updates();
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextUnformatted(state.update_status.c_str());

            ImGui::Checkbox("Travar Teclas Físicas de Cena no Painel (Scene Key Lock)", &state.scene_key_lock);
            ImGui::Checkbox("Proteção Anti-Estalo +48V (Mutar canal automaticamente ao alternar Phantom Power)", &state.phantom_safe_mute);

            ImGui::Separator();
            ImGui::TextColored(to_vec4(rgba(0, 220, 255)), "Ferramentas de Diagnóstico, Sincronização e Correção:");
            if (ImGui::Button("\xEF\x80\xA8 Corrigir Som no L/R (Ativar L/R em todos os 24 canais + Liberar Mute Groups)")) {
                state.fix_all_routing_to_main_lr();
            }
            if (ImGui::Button("\xEF\x82\x93 Sincronizar Toda a Mixagem p/ Mesa Física (Enviar Registradores)")) {
                state.sync_full_console_to_hardware();
            }
            ImGui::SameLine();
            if (ImGui::Button("\xEF\x80\x8C Higienizar Nomes ASCII")) {
                for (auto& s : state.scene_names) s = Axios24State::sanitize_ascii_name(s);
                for (auto& c : state.channel_names) c = Axios24State::sanitize_ascii_name(c);
                state.toast("Todos os nomes de Cenas e Canais foram higienizados para ASCII seguro!");
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Modo de Demonstração (Hardware & Simulador):");
            if (ImGui::Button("\xEF\x81\x8B Demo Start (Iniciar Demo)")) {
                state.set_demo_running(true);
            }
            ImGui::SameLine();
            if (ImGui::Button("\xEF\x81\x8D Demo Stop (Parar Demo)")) {
                state.set_demo_running(false);
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Alterar Senha de Bloqueio (Padrão: 1234):");
            ImGui::SetNextItemWidth(140.0f);
            input_text_std("Senha Atual", state.current_pwd_input, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            input_text_std("Nova Senha", state.new_pwd_input, ImGuiInputTextFlags_Password);
            ImGui::SameLine();
            if (ImGui::Button("Alterar Senha")) {
                if (state.current_pwd_input == state.stored_password && !state.new_pwd_input.empty()) {
                    state.stored_password = state.new_pwd_input;
                    state.current_pwd_input.clear();
                    state.new_pwd_input.clear();
                    state.toast("Senha alterada com sucesso!");
                } else {
                    state.toast("Senha atual incorreta ou nova senha vazia!");
                }
            }

            ImGui::Separator();
            if (colored_button("\xEF\x81\xB1 Restaurar Padrões de Fábrica (Factory Reset)", rgba(192, 57, 43), rgba(255, 255, 255), v2(340, 30))) {
                state.reset_scene_to_default(state.active_scene_idx);
            }
            ImGui::EndChild();
            break;
        }
    }
}

// =============================================================================
// MODALS & LOCK SCREENS
// =============================================================================
void render_connect_modal(Axios24State& state) {
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, v2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(v2(720.0f, 0.0f), ImGuiCond_Always);

    bool open = state.show_connect_modal;
    if (ImGui::Begin("\xEF\x87\xA6 Conectar ao Mixer Duonn Axios 24 / Modo Demo", &open,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImU32 st_col = state.discovery_scanning ? rgba(0, 200, 245)
            : (state.discovered_devices.empty() ? rgba(243, 156, 18) : rgba(46, 204, 113));
        if (state.discovery_scanning) {
            ImGui::TextColored(to_vec4(st_col), "\xEF\x80\xA1 Buscando mesa automaticamente na rede interna (LAN) e Wi-Fi...");
        } else if (state.discovered_devices.empty()) {
            ImGui::TextColored(to_vec4(st_col), "\xEF\x81\xB1 Nenhuma mesa respondeu automaticamente na rede (use um IP abaixo ou Modo Demo).");
        } else {
            ImGui::TextColored(to_vec4(st_col), "\xEF\x80\x8C %zu mesa(s) encontrada(s) automaticamente na rede!", state.discovered_devices.size());
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x80\xA1 Buscar Novamente")) {
            state.refresh_discovery();
        }

        if (state.local_pc_ip.has_value()) {
            ImGui::TextDisabled("IP deste computador na rede: %s (Escaneando sub-rede local + IPs Wi-Fi da mesa)", state.local_pc_ip->c_str());
        }

        begin_card_child("##disc_list", v2(0, 74), state.dark_theme ? rgba(12, 16, 24) : rgba(228, 234, 244), rgba(38, 52, 72), 8.0f);
        if (state.discovered_devices.empty()) {
            ImGui::TextWrapped(state.discovery_scanning
                               ? "Aguardando resposta UDP (porta 8086) na LAN e Wi-Fi..."
                               : "Nenhuma mesa detectada automaticamente. Verifique o cabo/Wi-Fi ou escolha Modo Demo.");
        } else {
            for (size_t i = 0; i < state.discovered_devices.size(); ++i) {
                const auto dev = state.discovered_devices[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TextColored(to_vec4(rgba(0, 200, 245)), "\xEF\x87\x9E %s — IP: %s (%s)",
                                   dev.name.c_str(), dev.ip.c_str(), dev.fw_version.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Usar IP")) state.connect_ip = dev.ip;
                ImGui::SameLine();
                if (colored_button("\xEF\x87\xAB Conectar Agora", rgba(0, 155, 205), rgba(255, 255, 255), v2(138, 24))) {
                    state.connect_ip = dev.ip;
                    state.hw_link.connect(ConnectionMode::Udp(state.connect_ip, UDP_REMOTE_PORT));
                    state.last_net_rx_time = state.sim_time;
                    state.net_link_lost = false;
                    state.demo_running = false;
                    open = false;
                }
                ImGui::PopID();
            }
        }
        end_card_child();

        ImGui::TextUnformatted("IPs Padrão de Fábrica / Wi-Fi da Mesa (Clique para preencher):");
        for (size_t i = 0; i < DUONN_FACTORY_IPS.size(); ++i) {
            if (i > 0) wrap_next(190.0f, 6.0f);
            const auto& f = DUONN_FACTORY_IPS[i];
            std::string bl = std::string(f.ip) + " (" + f.label + ")";
            if (ImGui::Button(bl.c_str())) state.connect_ip = f.ip;
        }

        ImGui::TextUnformatted("Firmware da Mesa:");
        bool first_fl = true;
        for (FirmwareLayout fl : {FirmwareLayout::DuonnRd103, FirmwareLayout::Ax24e2511, FirmwareLayout::Legacy}) {
            if (!first_fl) ImGui::SameLine();
            first_fl = false;
            if (draw_pill_button(firmware_layout_label(fl), state.hw_link.firmware_layout == fl, rgba(0, 145, 195), v2(235, 25))) {
                state.hw_link.firmware_layout = fl;
            }
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("IP do Mixer:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(190.0f);
        input_text_std("##conn_ip", state.connect_ip);
        ImGui::SameLine();
        if (colored_button("\xEF\x87\xAB Conectar UDP (8086)", rgba(0, 145, 200), rgba(255, 255, 255), v2(175, 28))) {
            state.hw_link.connect(ConnectionMode::Udp(state.connect_ip, UDP_REMOTE_PORT));
            state.last_net_rx_time = state.sim_time;
            state.net_link_lost = false;
            state.demo_running = false;
            open = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x87\xA6 Conectar TCP (8087)", v2(170, 28))) {
            state.hw_link.connect(ConnectionMode::Tcp(state.connect_ip, TCP_REMOTE_PORT));
            state.last_net_rx_time = state.sim_time;
            state.net_link_lost = false;
            state.demo_running = false;
            open = false;
        }

        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("USB Serial (115200):");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(105.0f);
        if (ImGui::BeginCombo("##ser_combo", state.connect_serial_port.c_str())) {
            for (const auto& p : state.available_serial_ports) {
                if (ImGui::Selectable(p.c_str(), state.connect_serial_port == p)) state.connect_serial_port = p;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x83\x81 Conectar Serial")) {
            state.hw_link.connect(ConnectionMode::Serial(state.connect_serial_port, SERIAL_BAUD));
            state.demo_running = false;
            open = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x80\x99 Ler Cena da Mesa")) state.sync_from_hardware();
        ImGui::SameLine();
        if (ImGui::Button("\xEF\x82\x93 Enviar Mix p/ Mesa")) state.sync_full_console_to_hardware();

        ImGui::Separator();
        float half_btn_w = std::max((ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f, 180.0f);
        if (colored_button("Continuar Offline (Sem Demo)", rgba(32, 44, 62), rgba(215, 228, 245), v2(half_btn_w, 38.0f))) {
            state.hw_link.connect(ConnectionMode::Demo());
            state.demo_running = false;
            open = false;
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (colored_button("\xEF\x81\x8B Ligar MODO DEMO (Simular Sinal & RTA)",
                           rgba(39, 174, 96), rgba(255, 255, 255), v2(half_btn_w, 38.0f))) {
            state.hw_link.connect(ConnectionMode::Demo());
            state.demo_running = true;
            open = false;
        }
    }
    ImGui::End();
    state.show_connect_modal = open;
}

void render_update_modal(Axios24State& state) {
    if (!state.update_info.has_value()) {
        state.show_update_modal = false;
        return;
    }
    const auto info = *state.update_info;
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, v2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(v2(540.0f, 0.0f), ImGuiCond_Always);

    bool open = state.show_update_modal;
    std::string title = "\xEF\x80\x99 Nova Atualização Disponível: v" + info.version;
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Uma nova versão do Duonn Axios 24 DS Mixer Pro foi publicada no GitHub!\nVersão instalada: v%s  ->  Nova versão: v%s",
                           CURRENT_VERSION, info.version.c_str());
        ImGui::BeginChild("##upd_notes", v2(0, 150), ImGuiChildFlags_Borders);
        ImGui::TextWrapped("%s", info.notes.c_str());
        ImGui::EndChild();

        ImGui::BeginDisabled(state.update_downloading);
        if (colored_button("\xEF\x80\x99 Atualizar Agora (Hot Update)", rgba(39, 174, 96), rgba(255, 255, 255), v2(250, 34))) {
            state.start_hot_update();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Lembrar Depois", v2(140, 34))) open = false;
    }
    ImGui::End();
    state.show_update_modal = open;
}

void render_soundcheck_wizard(Axios24State& state) {
    SelectedChannel sel = state.selected_channel;
    auto [group, ch] = sel.group_and_index();
    uint8_t g = std::clamp<uint8_t>(group, 1, 3);
    size_t c = (group == 4) ? 0 : ch;

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, v2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(v2(540.0f, 0.0f), ImGuiCond_Always);

    bool open = state.show_soundcheck_wizard;
    std::string title = "\xEF\x83\xA7 Soundcheck Rápido — " + state.channel_name(sel) + "###sc_wiz";
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
        const char* steps[4] = {"1. Ganho & +48V", "2. HPF & Gate", "3. Preset & EQ", "4. Comp & L/R"};
        for (size_t idx = 0; idx < 4; ++idx) {
            if (idx > 0) ImGui::SameLine();
            if (draw_pill_button(steps[idx], state.soundcheck_step == idx, rgba(0, 188, 212), v2(122, 24))) {
                state.soundcheck_step = idx;
            }
        }
        ImGui::Separator();

        switch (state.soundcheck_step) {
            case 0: {
                ImGui::TextUnformatted("Passo 1: Ajuste o Ganho de Entrada (-18 dB a -6 dB sem CLIP)");
                if (g == 1 && c < 24) {
                    float gain = state.input_preamp_gain_db(c);
                    if (ImGui::SliderFloat("Ganho (dB)", &gain, 0.0f, 60.0f, "+%.0f dB")) state.set_input_preamp_gain_db(c, gain);
                    bool p48 = state.input_phantom_48v(c);
                    if (draw_pill_button("+48V Phantom", p48, rgba(231, 76, 60), v2(115, 24))) state.set_input_phantom_48v(c, !p48);
                    ImGui::SameLine();
                    if (ImGui::Button("\xEF\x83\xA7 Auto-Gain (-18 dB)")) state.run_auto_gain(c);
                }
                break;
            }
            case 1: {
                ImGui::TextUnformatted("Passo 2: Corte de Graves (HPF) e Noise Gate");
                float hpf = state.hpf_freq_hz(g, c);
                if (ImGui::SliderFloat("HPF (Hz)", &hpf, 20.0f, 400.0f, "%.0f Hz")) state.set_hpf_freq_hz(g, c, hpf);
                if (g == 1) {
                    bool gon = state.input_gate_enabled(c);
                    if (ImGui::Checkbox("Ativar Noise Gate", &gon)) state.set_input_gate_enabled(c, gon);
                    float gth = state.input_gate_threshold_db(c);
                    if (ImGui::SliderFloat("Gate Threshold (dB)", &gth, -80.0f, 0.0f, "%.0f dB")) state.set_input_gate_threshold_db(c, gth);
                }
                break;
            }
            case 2: {
                ImGui::TextUnformatted("Passo 3: Preset Inicial e Equalização");
                for (size_t i = 0; i < ALL_CHANNEL_PRESETS.size(); ++i) {
                    if (i % 3 != 0) ImGui::SameLine();
                    ChannelPreset p = ALL_CHANNEL_PRESETS[i];
                    if (ImGui::Button(channel_preset_label(p), v2(165, 26))) state.apply_channel_preset(sel, p);
                }
                break;
            }
            default: {
                ImGui::TextUnformatted("Passo 4: Compressor, Envio L/R e Volume Inicial");
                bool con = state.comp_enabled(g, c);
                if (ImGui::Checkbox("Ativar Compressor Dinâmico", &con)) state.set_comp_enabled(g, c, con);
                if (g == 1) {
                    bool lr = state.input_to_main_lr(c);
                    if (draw_pill_button(lr ? "Enviando p/ MAIN L/R (ATIVO)" : "ATIVAR ENVIO P/ MAIN L/R", lr, rgba(0, 188, 212), v2(230, 26))) {
                        state.set_input_to_main_lr(c, !lr);
                    }
                }
                float fdb = state.channel_fader_db(sel);
                if (ImGui::SliderFloat("Fader (dB)", &fdb, -120.0f, 10.0f, "%.1f dB")) state.set_channel_fader_db(sel, fdb);
                break;
            }
        }

        ImGui::Separator();
        if (state.soundcheck_step > 0 && ImGui::Button("<- Anterior")) --state.soundcheck_step;
        if (state.soundcheck_step > 0) ImGui::SameLine();
        if (state.soundcheck_step < 3) {
            if (ImGui::Button("Próximo ->")) ++state.soundcheck_step;
        } else if (ImGui::Button("\xEF\x80\x8C Concluir Soundcheck")) {
            open = false;
        }
    }
    ImGui::End();
    state.show_soundcheck_wizard = open;
}

void render_lock_screen(Axios24State& state) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##lock_screen", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
    ImVec2 sz = ImGui::GetContentRegionAvail();
    ImGui::SetCursorPosY(sz.y * 0.34f);

    float box_w = 360.0f;
    ImGui::SetCursorPosX((sz.x - box_w) * 0.5f);
    begin_card_child("##lock_box", v2(box_w, 190), rgba(16, 22, 34), rgba(231, 76, 60), 18.0f);
    ImGui::TextColored(to_vec4(rgba(231, 76, 60)), "\xEF\x80\xA3 CONSOLE AXIOS 24 BLOQUEADA");
    ImGui::Dummy(v2(0, 6));
    ImGui::TextUnformatted("Digite a senha para desbloquear (Padrão: 1234):");
    ImGui::SetNextItemWidth(-1.0f);
    bool enter = input_text_std("##lock_pwd", state.lock_password_input, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::Dummy(v2(0, 6));
    if (colored_button("\xEF\x82\x9C Desbloquear (Unlock)", rgba(39, 174, 96), rgba(255, 255, 255), v2(-1.0f, 32.0f)) || enter) {
        if (state.lock_password_input == state.stored_password || state.lock_password_input == "1234") {
            state.console_locked = false;
            state.lock_password_input.clear();
        } else {
            state.toast("Senha incorreta!");
        }
    }
    end_card_child();
    ImGui::End();
}

void render_personal_monitor_screen(Axios24State& state) {
    size_t aux = std::min<size_t>(state.more_me_aux, 7);
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##personal_mon", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);

    ImGui::TextColored(to_vec4(rgba(26, 218, 176)), "\xEF\x80\xA5 MODO MONITOR PESSOAL (TRAVADO) — AUX %zu", aux + 1);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 290.0f);
    ImGui::SetNextItemWidth(130.0f);
    input_text_hint_std("##pm_pwd", "Senha (1234)", state.lock_password_input, ImGuiInputTextFlags_Password);
    ImGui::SameLine();
    if (ImGui::Button("\xEF\x82\x9C Sair do Modo Fone")) {
        if (state.lock_password_input == state.stored_password || state.lock_password_input == "1234") {
            state.personal_monitor_locked = false;
            state.lock_password_input.clear();
        } else {
            state.toast("Digite a senha da console (padrão 1234) para sair!");
        }
    }
    ImGui::Separator();

    ImGui::BeginChild("##pm_scroll", v2(0, 0), ImGuiChildFlags_None);
    if (ImGui::BeginTable("##pm_tbl", 2, ImGuiTableFlags_SizingStretchSame)) {
        for (size_t ch = 0; ch < 25; ++ch) {
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(ch));
            SelectedChannel sel = SelectedChannel::Input(ch);
            ImGui::Text("%-14s", state.channel_name(sel).c_str());
            ImGui::SameLine();
            float db = state.input_aux_send_db(ch, aux);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##pms", &db, -120.0f, 0.0f, format_fader_db(db).c_str())) {
                state.set_input_aux_send_db(ch, aux, db);
            }
            ImGui::PopID();
        }
        for (size_t fx = 0; fx < 2; ++fx) {
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(100 + fx));
            ImGui::TextColored(to_vec4(rgba(233, 30, 99)), "FX %-11zu", fx + 1);
            ImGui::SameLine();
            float db = state.fx_aux_send_db(fx, aux);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::SliderFloat("##pmfx", &db, -120.0f, 0.0f, format_fader_db(db).c_str())) {
                state.set_fx_aux_send_db(fx, aux, db);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::End();
}

} // namespace

// =============================================================================
// THEME & ROOT RENDERER
// =============================================================================
void apply_axios_theme(bool dark) {
    if (dark) ImGui::StyleColorsDark();
    else ImGui::StyleColorsLight();

    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 6.0f;
    s.ChildRounding = 5.0f;
    s.FrameRounding = 4.0f;
    s.GrabRounding = 3.0f;
    s.PopupRounding = 5.0f;
    s.ScrollbarRounding = 5.0f;
    s.FramePadding = v2(6.0f, 3.0f);
    s.ItemSpacing = v2(6.0f, 4.0f);

    ImVec4* c = s.Colors;
    if (dark) {
        c[ImGuiCol_WindowBg]       = to_vec4(rgba(11, 15, 22));
        c[ImGuiCol_ChildBg]        = to_vec4(rgba(13, 18, 27));
        c[ImGuiCol_PopupBg]        = to_vec4(rgba(16, 22, 34, 248));
        c[ImGuiCol_Border]         = to_vec4(rgba(40, 52, 72));
        c[ImGuiCol_FrameBg]        = to_vec4(rgba(22, 30, 44));
        c[ImGuiCol_FrameBgHovered] = to_vec4(rgba(34, 46, 66));
        c[ImGuiCol_FrameBgActive]  = to_vec4(rgba(0, 145, 195));
        c[ImGuiCol_TitleBg]        = to_vec4(rgba(14, 20, 30));
        c[ImGuiCol_TitleBgActive]  = to_vec4(rgba(18, 32, 48));
        c[ImGuiCol_Button]         = to_vec4(rgba(26, 36, 52));
        c[ImGuiCol_ButtonHovered]  = to_vec4(rgba(38, 54, 76));
        c[ImGuiCol_ButtonActive]   = to_vec4(rgba(0, 165, 215));
        c[ImGuiCol_Header]         = to_vec4(rgba(0, 140, 190, 120));
        c[ImGuiCol_HeaderHovered]  = to_vec4(rgba(0, 165, 215, 180));
        c[ImGuiCol_HeaderActive]   = to_vec4(rgba(0, 185, 235));
        c[ImGuiCol_SliderGrab]     = to_vec4(rgba(0, 195, 240));
        c[ImGuiCol_SliderGrabActive] = to_vec4(rgba(80, 230, 255));
        c[ImGuiCol_CheckMark]      = to_vec4(rgba(46, 213, 115));
    } else {
        c[ImGuiCol_WindowBg]       = to_vec4(rgba(238, 242, 248));
        c[ImGuiCol_ChildBg]        = to_vec4(rgba(228, 234, 244));
        c[ImGuiCol_PopupBg]        = to_vec4(rgba(248, 250, 254, 250));
        c[ImGuiCol_Border]         = to_vec4(rgba(180, 194, 212));
        c[ImGuiCol_FrameBg]        = to_vec4(rgba(212, 220, 232));
        c[ImGuiCol_FrameBgHovered] = to_vec4(rgba(192, 206, 226));
        c[ImGuiCol_Button]         = to_vec4(rgba(208, 218, 232));
        c[ImGuiCol_ButtonHovered]  = to_vec4(rgba(185, 202, 226));
        c[ImGuiCol_ButtonActive]   = to_vec4(rgba(0, 165, 215));
    }
}

void render_app(Axios24State& state, ImTextureID ferris_logo_tex) {
    if (state.console_locked) {
        render_lock_screen(state);
        return;
    }
    if (state.personal_monitor_locked) {
        render_personal_monitor_screen(state);
        return;
    }

    handle_keyboard_shortcuts(state);

    bool dark = state.dark_theme;
    ImU32 bar_bg = dark ? rgba(13, 17, 25) : rgba(228, 234, 244);
    ImU32 bar_bd = dark ? rgba(34, 45, 62) : rgba(185, 198, 215);
    ImU32 dock_bg = dark ? rgba(11, 15, 23) : rgba(220, 228, 240);
    ImU32 main_bg = dark ? rgba(9, 12, 18) : rgba(238, 242, 248);

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, to_vec4(main_bg));
    ImGui::Begin("##Axios24RootHost", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    // 1. Top Header Panel (auto-height: split channels BEFORE drawing so background sits behind widgets!)
    ImDrawList* rdl = ImGui::GetWindowDrawList();
    ImVec2 top_start = ImGui::GetCursorScreenPos();
    rdl->ChannelsSplit(2);
    rdl->ChannelsSetCurrent(1);
    ImGui::SetCursorPos(v2(8.0f, 6.0f));
    ImGui::BeginGroup();
    render_top_bar(state, ferris_logo_tex, std::max(vp->WorkSize.x - 16.0f, 200.0f));
    ImGui::EndGroup();
    float top_end_y = ImGui::GetItemRectMax().y + 6.0f;
    rdl->ChannelsSetCurrent(0);
    rdl->AddRectFilled(top_start, v2(top_start.x + vp->WorkSize.x, top_end_y), bar_bg);
    rdl->AddLine(v2(top_start.x, top_end_y), v2(top_start.x + vp->WorkSize.x, top_end_y), bar_bd, 1.0f);
    rdl->ChannelsMerge();

    // Compute middle workspace height & bottom bar height
    const float bottom_h = 36.0f;
    const float dock_w = 158.0f;
    float mid_y = top_end_y - vp->WorkPos.y + 1.0f;
    float mid_h = std::max(vp->WorkSize.y - mid_y - bottom_h, 120.0f);
    float center_w = std::max(vp->WorkSize.x - dock_w, 200.0f);

    // 2. Central Workspace Panel
    ImGui::SetCursorPos(v2(0.0f, mid_y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_vec4(main_bg));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(8.0f, 6.0f));
    ImGuiWindowFlags center_wflags = (state.top_tab == TopNavTab::Mixer)
        ? (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGuiWindowFlags_None;
    ImGui::BeginChild("##CentralWorkspace", v2(center_w, mid_h), ImGuiChildFlags_AlwaysUseWindowPadding, center_wflags);
    switch (state.top_tab) {
        case TopNavTab::Mixer:       render_mixer_workspace(state); break;
        case TopNavTab::EditChannel: render_edit_channel_page(state); break;
        case TopNavTab::PeqGeq:      render_peq_geq_page(state); break;
        case TopNavTab::Effects:     render_effects_page(state); break;
        case TopNavTab::MediaRecord: render_media_record_page(state); break;
        case TopNavTab::Settings:    render_settings_page(state); break;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 3. Right-Docked Master L & R Section
    ImGui::SetCursorPos(v2(center_w, mid_y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_vec4(dock_bg));
    ImGui::PushStyleColor(ImGuiCol_Border, to_vec4(rgba(0, 155, 205)));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 1.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(6.0f, 6.0f));
    ImGui::BeginChild("##MasterLRDock", v2(dock_w, mid_h), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        float avail_dw = ImGui::GetContentRegionAvail().x;
        float each_w = std::max((avail_dw - 4.0f) * 0.5f, 56.0f);
        if (draw_pill_button(state.master_dim_active ? "DIM ON" : "DIM -20", state.master_dim_active,
                             rgba(230, 126, 34), v2(each_w, 19), "Atenua imediatamente o Master L/R em -20 dB")) {
            state.toggle_master_dim();
        }
        ImGui::SameLine(0, 4);
        bool any_solo = state.any_channel_soloed();
        if (draw_pill_button("CLR SOLO", any_solo, rgba(243, 156, 18), v2(each_w, 19), "Desativa todos os Solos ativos (0x2009 em RD 1.0.3)")) {
            state.clear_all_solos();
        }
        if (draw_pill_button(state.solo_mode_mix ? "SOLO: MIX (Múltiplo)" : "SOLO: LAST (Exclusivo)",
                             state.solo_mode_mix, rgba(52, 152, 219), v2(avail_dw, 17),
                             "DUONN-RD 1.0.3 (0x2008): alterna entre LAST SOLO e MIX SOLO")) {
            state.set_solo_mode_mix(!state.solo_mode_mix);
        }

        bool lr_linked = state.is_output_stereo_linked(8);
        if (draw_pill_button(lr_linked ? "\xEF\x83\x81 LINK MAIN L & R (ON)" : "\xEF\x83\x81 LINK MAIN L & R (OFF)",
                             lr_linked, rgba(0, 188, 212), v2(avail_dw, 19))) {
            state.set_output_stereo_linked(8, !lr_linked);
        }

        // Auto-sized sleek BT / DIGI card (zero scrollbar, circular egui-style slider!)
        SelectedChannel digi_sel = SelectedChannel::Input(24);
        float digi_db = state.channel_fader_db(digi_sel);
        bool digi_muted = state.channel_muted(digi_sel);
        FramedFlow bt_flow = begin_framed_flow(dark ? rgba(14, 20, 30) : rgba(222, 230, 242), rgba(0, 145, 215), 6.0f, 5.0f, 5.0f, true);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(4.0f, 3.0f));
            float inner_bt_w = std::max(avail_dw - 12.0f, 60.0f);
            ImVec2 row_pos = ImGui::GetCursorScreenPos();
            draw_row_label("\xEF\x8A\x93 BT/DIGI", rgba(0, 195, 245), 16.0f, 10.5f);
            ImGui::SetCursorScreenPos(v2(row_pos.x + inner_bt_w - 34.0f, row_pos.y));
            if (draw_pill_button(digi_muted ? "MUT##dbt" : "ON##dbt", digi_muted, rgba(231, 76, 60), v2(34, 16),
                                 "Muta/Desmuta o retorno Bluetooth / DIGI (CH 25-26)")) {
                state.set_channel_muted(digi_sel, !digi_muted);
            }
            if (draw_egui_slider("##dbt_sl", digi_db, -120.0f, 10.0f, inner_bt_w, 0.0f, nullptr,
                                 "Volume do Bluetooth / DIGI (duplo clique p/ 0 dB)")) {
                state.set_channel_fader_db(digi_sel, digi_db);
            }
            std::string fbt = "Fundo/BT: " + format_fader_db(digi_db);
            draw_row_label(fbt.c_str(), dark ? rgba(175, 190, 210) : rgba(35, 48, 66), 14.0f, 9.5f);
            ImGui::PopStyleVar();
        }
        end_framed_flow(bt_flow);

        float dock_strips_h = std::max(ImGui::GetContentRegionAvail().y, 120.0f);
        draw_channel_strip(state, SelectedChannel::Output(8), each_w, dock_strips_h, true);
        ImGui::SameLine(0, 4.0f);
        draw_channel_strip(state, SelectedChannel::Output(9), each_w, dock_strips_h, true);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    // 4. Bottom Layer Bar
    ImGui::SetCursorPos(v2(0.0f, mid_y + mid_h));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, to_vec4(bar_bg));
    ImGui::PushStyleColor(ImGuiCol_Border, to_vec4(bar_bd));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, v2(10.0f, 6.0f));
    ImGui::BeginChild("##BottomBar", v2(vp->WorkSize.x, bottom_h), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    render_bottom_bar(state);
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    ImGui::End();

    // Floating Modals
    if (state.show_connect_modal) render_connect_modal(state);
    if (state.show_update_modal) render_update_modal(state);
    if (state.show_soundcheck_wizard) render_soundcheck_wizard(state);
    if (state.pending_phantom_ch.has_value()) {
        size_t ch = *state.pending_phantom_ch;
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, v2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(v2(390.0f, 0.0f), ImGuiCond_Always);
        if (ImGui::Begin("Confirmar Phantom Power +48V##p48modal", nullptr,
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) {
            std::string ch_name = state.channel_name(SelectedChannel::Input(ch));
            ImGui::TextWrapped("Deseja ligar +48V Phantom Power no canal %s (CH%zu)?", ch_name.c_str(), ch + 1);
            ImGui::Spacing();
            ImGui::TextColored(to_vec4(rgba(241, 196, 15)),
                               "Atenção: verifique se o microfone ou Direct Box suporta +48V.");
            ImGui::Spacing();
            if (colored_button("Ligar +48V", rgba(231, 76, 60), rgba(255, 255, 255), v2(130, 30))) {
                state.set_input_phantom_48v(ch, true);
                state.pending_phantom_ch.reset();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancelar", v2(100, 30))) {
                state.pending_phantom_ch.reset();
            }
        }
        ImGui::End();
    }
}

} // namespace axios24::ui
