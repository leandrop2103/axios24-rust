#include "ui_widgets.hpp"
#include "imgui_internal.h"
#include "misc_stdlib.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <vector>

namespace axios24::ui {

const std::array<ImU32, 32> STRIP_PALETTE = {
    rgba(0, 188, 212), rgba(0, 229, 255), rgba(26, 188, 156), rgba(0, 150, 136),
    rgba(52, 152, 219), rgba(33, 150, 243), rgba(41, 128, 185), rgba(63, 81, 181),
    rgba(46, 204, 113), rgba(39, 174, 96), rgba(0, 230, 118), rgba(76, 175, 80),
    rgba(139, 195, 74), rgba(163, 203, 56), rgba(205, 220, 57), rgba(106, 176, 76),
    rgba(241, 196, 15), rgba(255, 215, 0), rgba(243, 156, 18), rgba(230, 126, 34),
    rgba(255, 111, 0), rgba(231, 76, 60), rgba(192, 57, 43), rgba(255, 82, 82),
    rgba(233, 30, 99), rgba(255, 64, 129), rgba(240, 98, 146), rgba(155, 89, 182),
    rgba(142, 68, 173), rgba(124, 77, 255), rgba(15, 17, 22), rgba(245, 248, 252),
};

const std::array<ImU32, 9> EQ_BAND_COLORS = {
    rgba(180, 195, 210), rgba(255, 99, 71), rgba(255, 185, 0), rgba(46, 213, 115),
    rgba(30, 144, 255), rgba(186, 85, 211), rgba(0, 229, 255), rgba(255, 105, 180),
    rgba(180, 195, 210),
};

namespace {
bool g_rename_focus_pending = false;

inline ImVec2 v2(float x, float y) { return ImVec2(x, y); }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline float dist(ImVec2 a, ImVec2 b) {
    float dx = a.x - b.x, dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

void panel_bg(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    dl->AddRectFilled(a, b, rgba(12, 16, 23), 6.0f);
    dl->AddRect(a, b, rgba(42, 54, 72), 6.0f, 0, 1.0f);
}

void fill_to_zero(ImDrawList* dl, const std::vector<ImVec2>& pts, float zero_y, ImU32 col, float eps) {
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        ImVec2 p0 = pts[i], p1 = pts[i + 1];
        if (std::fabs(p0.y - zero_y) > eps || std::fabs(p1.y - zero_y) > eps) {
            ImVec2 quad[4] = {p0, p1, v2(p1.x, zero_y), v2(p0.x, zero_y)};
            // Ensure consistent winding for anti-aliased convex fill
            if (p0.y > zero_y || p1.y > zero_y) {
                ImVec2 q2[4] = {v2(p0.x, zero_y), v2(p1.x, zero_y), p1, p0};
                dl->AddConvexPolyFilled(q2, 4, col);
            } else {
                dl->AddConvexPolyFilled(quad, 4, col);
            }
        }
    }
}
} // namespace

float fs(float egui_size) {
    return std::round(egui_size * 1.15f);
}

ImVec2 calc_text(const char* text, float size) {
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
}

void add_text_aligned(ImDrawList* dl, ImVec2 pos, float align_x, float align_y, const char* text, ImU32 col, float size) {
    ImVec2 ts = calc_text(text, size);
    dl->AddText(ImGui::GetFont(), size, v2(std::floor(pos.x - ts.x * align_x), std::floor(pos.y - ts.y * align_y)), col, text);
}

float consume_wheel_on_hovered_item() {
    if (ImGui::IsItemHovered()) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        return ImGui::GetIO().MouseWheel;
    }
    return 0.0f;
}

std::string format_freq(float freq) {
    char buf[32];
    if (freq < 19.65f || freq >= 20500.0f) return "OFF";
    if (freq >= 1000.0f) std::snprintf(buf, sizeof(buf), "%.2f kHz", freq / 1000.0f);
    else if (freq < 100.0f) std::snprintf(buf, sizeof(buf), "%.1f Hz", freq);
    else std::snprintf(buf, sizeof(buf), "%.0f Hz", freq);
    return buf;
}

std::string format_fader_db(float db) {
    if (db <= -115.0f) return "-\xE2\x88\x9E dB";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%+.1f dB", db);
    return buf;
}

// =============================================================================
// INTERACTIVE PEQ GRAPH
// =============================================================================
bool draw_interactive_peq_graph(Axios24State& state, uint8_t group, size_t ch, ImVec2 size) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##peq_graph", size, ImGuiButtonFlags_MouseButtonLeft);
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    bool activated = ImGui::IsItemActivated();
    float wheel = consume_wheel_on_hovered_item();
    bool changed = false;

    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(a, b, true);
    panel_bg(dl, a, b);

    ImVec2 pa = v2(a.x + 34.0f, a.y + 14.0f);
    ImVec2 pb = v2(b.x - 14.0f, b.y - 22.0f);
    float pw = pb.x - pa.x, ph = pb.y - pa.y;
    if (pw <= 20.0f || ph <= 20.0f) {
        dl->PopClipRect();
        return false;
    }

    const float db_min = -18.0f, db_max = 18.0f;
    auto db_to_y = [&](float db) { return pb.y - (clampf(db, db_min, db_max) - db_min) / (db_max - db_min) * ph; };
    auto y_to_db = [&](float y) { return db_min + clampf((pb.y - y) / ph, 0.0f, 1.0f) * (db_max - db_min); };
    auto freq_to_x = [&](float f) { return pa.x + freq_to_norm_x(f) * pw; };
    auto x_to_freq = [&](float x) { return norm_x_to_freq(clampf((x - pa.x) / pw, 0.0f, 1.0f)); };

    // 1. RTA bars
    if (state.show_rta_on_eq) {
        bool real = state.live_rta.active;
        size_t nb = state.rta_bins_db.size();
        float slot = pw / static_cast<float>(nb);
        float bar_w = std::max(slot, 2.0f);
        for (size_t i = 0; i < nb; ++i) {
            float nh = clampf((state.rta_bins_db[i] + 80.0f) / 80.0f, 0.0f, 1.0f);
            if (nh > 0.02f) {
                float x0 = pa.x + static_cast<float>(i) * slot;
                float yt = pb.y - nh * ph * 0.88f;
                ImVec2 r0 = v2(x0 + 0.5f, yt), r1 = v2(std::min(x0 + bar_w - 0.5f, pb.x), pb.y);
                dl->AddRectFilled(r0, r1, real ? rgba(46, 213, 115, 42) : rgba(0, 195, 255, 34), 1.0f);
                dl->AddLine(v2(r0.x, yt), v2(r1.x, yt), real ? rgba(80, 255, 150, 145) : rgba(0, 230, 255, 110), 1.2f);
            }
        }
        if (state.rta_peak_db > -78.0f) {
            float pk = freq_to_x(state.rta_peak_freq_hz);
            dl->AddLine(v2(pk, pa.y), v2(pk, pb.y), real ? rgba(46, 213, 115, 95) : rgba(255, 200, 50, 65), 1.0f);
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s | PICO: %.0f Hz (%+.1f dB)", real ? "RTA REAL (USB/MIC)" : "RTA DEMO",
                          state.rta_peak_freq_hz, state.rta_peak_db);
            add_text_aligned(dl, v2(pa.x + 6.0f, pa.y + 4.0f), 0, 0, buf, real ? rgba(80, 255, 155) : rgba(160, 200, 230), fs(10.0f));
        }
    }

    // 2. Frequency grid
    const std::pair<float, const char*> grid[10] = {
        {20, "20"}, {50, "50"}, {100, "100"}, {200, "200"}, {500, "500"},
        {1000, "1k"}, {2000, "2k"}, {5000, "5k"}, {10000, "10k"}, {20000, "20k"}};
    for (const auto& [gf, lbl] : grid) {
        float x = freq_to_x(gf);
        bool major = (gf == 100.0f || gf == 1000.0f || gf == 10000.0f);
        dl->AddLine(v2(x, pa.y), v2(x, pb.y), major ? rgba(45, 58, 78) : rgba(26, 34, 48), 1.0f);
        add_text_aligned(dl, v2(x, pb.y + 4.0f), 0.5f, 0.0f, lbl, rgba(130, 148, 170), fs(10.5f));
    }
    // 3. dB grid
    const int dbs[7] = {-15, -12, -6, 0, 6, 12, 15};
    for (int db : dbs) {
        float y = db_to_y(static_cast<float>(db));
        bool z = (db == 0);
        dl->AddLine(v2(pa.x, y), v2(pb.x, y), z ? rgba(80, 105, 135) : rgba(28, 37, 52), z ? 1.5f : 1.0f);
        if (db % 6 == 0) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "%+d", db);
            add_text_aligned(dl, v2(pa.x - 5.0f, y), 1.0f, 0.5f, buf, z ? rgba(200, 220, 240) : rgba(120, 136, 158), fs(10.0f));
        }
    }

    // 4. Curves
    bool eq_on = state.eq_enabled(group, ch);
    size_t band_count = Axios24State::peq_band_count(group);
    float hpf_freq = state.hpf_freq_hz(group, ch);
    auto [hpf_fam, hpf_slope] = state.hpf_family_slope(group, ch);
    auto hpf_st = hpf_lpf_stages(hpf_freq, hpf_fam, hpf_slope, false);
    float lpf_freq = state.lpf_freq_hz(group, ch);
    auto [lpf_fam, lpf_slope] = state.lpf_family_slope(group, ch);
    auto lpf_st = hpf_lpf_stages(lpf_freq, lpf_fam, lpf_slope, true);

    std::vector<BiquadCoeffs> bqs;
    std::vector<PeqBandData> bds;
    for (size_t i = 0; i < band_count; ++i) {
        auto bd = state.peq_band(group, ch, i);
        bds.push_back(bd);
        bqs.push_back(peq_band_biquad(bd.mode, bd.freq_hz, bd.gain_db, bd.q));
    }

    const int N = 180;
    float zero_y = db_to_y(0.0f);
    if (state.show_band_fills) {
        for (size_t bi = 0; bi < bqs.size(); ++bi) {
            bool is_sel = state.selected_eq_band == bi + 1;
            if (std::fabs(bds[bi].gain_db) < 0.08f && !is_sel) continue;
            ImU32 base = EQ_BAND_COLORS[std::min<size_t>(bi + 1, 7)];
            std::vector<ImVec2> pts;
            pts.reserve(N);
            for (int i = 0; i < N; ++i) {
                float nx = static_cast<float>(i) / (N - 1);
                float db = static_cast<float>(bqs[bi].eval_db(norm_x_to_freq(nx)));
                pts.push_back(v2(pa.x + nx * pw, db_to_y(db)));
            }
            fill_to_zero(dl, pts, zero_y, with_alpha(base, is_sel ? 48 : 22), 0.5f);
            dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), with_alpha(base, is_sel ? 200 : 110), 0, is_sel ? 1.8f : 1.1f);
        }
    }

    std::vector<ImVec2> tot;
    tot.reserve(N);
    for (int i = 0; i < N; ++i) {
        float nx = static_cast<float>(i) / (N - 1);
        double f = norm_x_to_freq(nx);
        float sum = 0.0f;
        if (eq_on) {
            sum += eval_stages_db(hpf_st, f);
            sum += eval_stages_db(lpf_st, f);
            for (const auto& bq : bqs) sum += static_cast<float>(bq.eval_db(f));
        }
        tot.push_back(v2(pa.x + nx * pw, db_to_y(sum)));
    }
    fill_to_zero(dl, tot, zero_y, eq_on ? rgba(0, 215, 255, 32) : rgba(120, 130, 145, 18), 0.4f);
    dl->AddPolyline(tot.data(), static_cast<int>(tot.size()), eq_on ? rgba(0, 235, 255) : rgba(110, 120, 135), 0, 2.6f);

    // 5. Nodes
    struct Node { size_t idx; ImVec2 pos; std::string label; ImU32 col; };
    std::vector<Node> nodes;
    nodes.push_back({0, v2(freq_to_x(std::max(hpf_freq, 20.0f)), zero_y), "H", EQ_BAND_COLORS[0]});
    for (size_t bi = 0; bi < bds.size(); ++bi) {
        nodes.push_back({bi + 1, v2(freq_to_x(bds[bi].freq_hz), db_to_y(bds[bi].gain_db)), std::to_string(bi + 1),
                         EQ_BAND_COLORS[std::min<size_t>(bi + 1, 7)]});
    }
    nodes.push_back({band_count + 1, v2(freq_to_x(std::min(lpf_freq, 20000.0f)), zero_y), "L", EQ_BAND_COLORS[8]});

    ImVec2 mp = ImGui::GetIO().MousePos;
    if (activated) {
        float best = 20.0f;
        for (const auto& n : nodes) {
            float d = dist(n.pos, mp);
            if (d < best) {
                best = d;
                state.selected_eq_band = n.idx;
            }
        }
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        size_t sel = state.selected_eq_band;
        if (sel >= 1 && sel <= band_count) {
            auto bd = state.peq_band(group, ch, sel - 1);
            bd.gain_db = 0.0f;
            state.set_peq_band(group, ch, sel - 1, bd);
            changed = true;
        }
    } else if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        size_t sel = state.selected_eq_band;
        float nf = x_to_freq(mp.x);
        float nd = clampf(y_to_db(mp.y), -12.0f, 12.0f);
        if (sel == 0) {
            state.set_hpf_freq_hz(group, ch, clampf(nf, 19.6f, 20000.0f));
            changed = true;
        } else if (sel == band_count + 1) {
            state.set_lpf_freq_hz(group, ch, clampf(nf, 19.7f, 20600.0f));
            changed = true;
        } else if (sel >= 1 && sel <= band_count) {
            auto bd = state.peq_band(group, ch, sel - 1);
            bd.freq_hz = clampf(nf, 20.0f, 20000.0f);
            bd.gain_db = std::round(nd * 10.0f) / 10.0f;
            state.set_peq_band(group, ch, sel - 1, bd);
            changed = true;
        }
    }
    if (std::fabs(wheel) > 0.01f) {
        size_t sel = state.selected_eq_band;
        if (sel >= 1 && sel <= band_count) {
            auto bd = state.peq_band(group, ch, sel - 1);
            bd.q = clampf(bd.q * (wheel > 0 ? 1.08f : 0.92f), 0.60f, 28.08f);
            state.set_peq_band(group, ch, sel - 1, bd);
            changed = true;
        }
    }

    for (const auto& n : nodes) {
        bool is_sel = state.selected_eq_band == n.idx;
        float r = is_sel ? 11.0f : 8.5f;
        if (is_sel) dl->AddCircleFilled(n.pos, r + 4.0f, with_alpha(n.col, 65));
        dl->AddCircleFilled(n.pos, r, n.col);
        dl->AddCircle(n.pos, r, is_sel ? rgba(255, 255, 255) : rgba(20, 25, 35), 0, is_sel ? 2.2f : 1.2f);
        add_text_aligned(dl, n.pos, 0.5f, 0.5f, n.label.c_str(), rgba(12, 16, 22), fs(is_sel ? 11.5f : 10.0f));
    }
    for (const auto& n : nodes) {
        if (state.selected_eq_band != n.idx) continue;
        char buf[128];
        if (n.idx == 0) {
            std::snprintf(buf, sizeof(buf), "HPF: %s (%s %s)", format_freq(hpf_freq).c_str(), filter_family_short(hpf_fam), filter_slope_label(hpf_slope));
        } else if (n.idx == band_count + 1) {
            std::snprintf(buf, sizeof(buf), "LPF: %s (%s %s)", format_freq(lpf_freq).c_str(), filter_family_short(lpf_fam), filter_slope_label(lpf_slope));
        } else {
            const auto& bd = bds[n.idx - 1];
            std::snprintf(buf, sizeof(buf), "B%zu: %s | %+.1fdB | Q:%.2f", n.idx, format_freq(bd.freq_hz).c_str(), bd.gain_db, bd.q);
        }
        ImVec2 ts = calc_text(buf, fs(11.0f));
        ImVec2 c = v2(clampf(n.pos.x, pa.x + 75.0f, pb.x - 75.0f), std::max(n.pos.y - 22.0f, pa.y + 12.0f));
        ImVec2 r0 = v2(c.x - ts.x * 0.5f - 5.0f, c.y - ts.y * 0.5f - 2.0f);
        ImVec2 r1 = v2(c.x + ts.x * 0.5f + 5.0f, c.y + ts.y * 0.5f + 2.0f);
        dl->AddRectFilled(r0, r1, rgba(15, 22, 34, 225), 4.0f);
        dl->AddRect(r0, r1, n.col, 4.0f);
        add_text_aligned(dl, c, 0.5f, 0.5f, buf, rgba(255, 255, 255), fs(11.0f));
    }

    dl->PopClipRect();
    return changed;
}

bool draw_mini_eq_thumbnail(const char* id, const Axios24State& state, uint8_t group, size_t ch, ImVec2 size, const char* tooltip) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, rgba(10, 14, 20), 3.0f);
    dl->AddRect(a, b, hovered ? rgba(0, 210, 255) : rgba(38, 48, 65), 3.0f);
    float mid = (a.y + b.y) * 0.5f;
    dl->AddLine(v2(a.x + 2, mid), v2(b.x - 2, mid), rgba(32, 42, 58), 0.8f);

    bool eq_on = state.eq_enabled(group, ch);
    size_t bc = Axios24State::peq_band_count(group);
    auto [hf, hs] = state.hpf_family_slope(group, ch);
    auto hpf_st = hpf_lpf_stages(state.hpf_freq_hz(group, ch), hf, hs, false);
    auto [lf, ls] = state.lpf_family_slope(group, ch);
    auto lpf_st = hpf_lpf_stages(state.lpf_freq_hz(group, ch), lf, ls, true);
    std::vector<BiquadCoeffs> bqs;
    for (size_t i = 0; i < bc; ++i) {
        auto bd = state.peq_band(group, ch, i);
        bqs.push_back(peq_band_biquad(bd.mode, bd.freq_hz, bd.gain_db, bd.q));
    }
    const int steps = 32;
    float w = std::max(size.x - 4.0f, 4.0f), h = std::max(size.y - 4.0f, 4.0f);
    ImVec2 pts[steps];
    for (int i = 0; i < steps; ++i) {
        float nx = static_cast<float>(i) / (steps - 1);
        double f = norm_x_to_freq(nx);
        float db = 0.0f;
        if (eq_on) {
            db += eval_stages_db(hpf_st, f) + eval_stages_db(lpf_st, f);
            for (const auto& bq : bqs) db += static_cast<float>(bq.eval_db(f));
        }
        float ny = clampf(db, -15.0f, 15.0f) / 30.0f + 0.5f;
        pts[i] = v2(a.x + 2.0f + nx * w, b.y - 2.0f - ny * h);
    }
    dl->AddPolyline(pts, steps, eq_on ? rgba(0, 225, 255) : rgba(90, 100, 115), 0, 1.5f);
    return clicked;
}

void draw_geq_response_graph(const std::array<float, 31>& gains_db, bool enabled, ImVec2 size) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(size);
    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    panel_bg(dl, a, b);
    ImVec2 pa = v2(a.x + 32.0f, a.y + 10.0f), pb = v2(b.x - 12.0f, b.y - 18.0f);
    float pw = pb.x - pa.x, ph = pb.y - pa.y;
    float zero_y = (pa.y + pb.y) * 0.5f;
    auto db_to_y = [&](float db) { return pb.y - (clampf(db, -15.0f, 15.0f) + 15.0f) / 30.0f * ph; };
    for (int db : {-12, -6, 0, 6, 12}) {
        float y = db_to_y(static_cast<float>(db));
        dl->AddLine(v2(pa.x, y), v2(pb.x, y), db == 0 ? rgba(70, 95, 125) : rgba(28, 36, 50), db == 0 ? 1.4f : 0.8f);
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%+d", db);
        add_text_aligned(dl, v2(pa.x - 4.0f, y), 1.0f, 0.5f, buf, rgba(130, 145, 165), fs(9.5f));
    }
    std::vector<BiquadCoeffs> bqs;
    if (enabled) {
        for (size_t i = 0; i < 31; ++i) {
            if (std::fabs(gains_db[i]) > 0.05f) bqs.push_back(peq_band_biquad(PeqBandMode::Peaking, GEQ_FREQS[i], gains_db[i], 4.318f));
        }
    }
    const int steps = 160;
    std::vector<ImVec2> pts;
    pts.reserve(steps);
    for (int i = 0; i < steps; ++i) {
        float nx = static_cast<float>(i) / (steps - 1);
        double f = norm_x_to_freq(nx);
        float db = 0.0f;
        for (const auto& bq : bqs) db += static_cast<float>(bq.eval_db(f));
        pts.push_back(v2(pa.x + nx * pw, db_to_y(db)));
    }
    fill_to_zero(dl, pts, zero_y, enabled ? rgba(46, 213, 115, 34) : rgba(110, 120, 135, 16), 0.4f);
    dl->AddPolyline(pts.data(), steps, enabled ? rgba(46, 213, 115) : rgba(110, 120, 135), 0, 2.2f);
    for (size_t i = 0; i < 31; ++i) {
        float x = pa.x + freq_to_norm_x(GEQ_FREQS[i]) * pw;
        float y = db_to_y(enabled ? gains_db[i] : 0.0f);
        dl->AddCircleFilled(v2(x, y), 3.2f, (std::fabs(gains_db[i]) > 0.1f && enabled) ? rgba(255, 210, 60) : rgba(110, 130, 150));
    }
}

namespace {
struct DynPlot {
    ImVec2 pa, pb;
    float to_x(float db) const { return pa.x + (clampf(db, -80, 0) + 80.0f) / 80.0f * (pb.x - pa.x); }
    float to_y(float db) const { return pb.y - (clampf(db, -80, 0) + 80.0f) / 80.0f * (pb.y - pa.y); }
    float x_to_db(float x) const { return clampf((x - pa.x) / (pb.x - pa.x), 0, 1) * 80.0f - 80.0f; }
};

DynPlot dyn_plot_frame(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    panel_bg(dl, a, b);
    DynPlot p{v2(a.x + 22.0f, a.y + 10.0f), v2(b.x - 10.0f, b.y - 22.0f)};
    for (int db : {-60, -40, -20, 0}) {
        float x = p.to_x(static_cast<float>(db)), y = p.to_y(static_cast<float>(db));
        dl->AddLine(v2(x, p.pa.y), v2(x, p.pb.y), rgba(26, 35, 48), 0.8f);
        dl->AddLine(v2(p.pa.x, y), v2(p.pb.x, y), rgba(26, 35, 48), 0.8f);
    }
    dl->AddLine(v2(p.pa.x, p.pb.y), v2(p.pb.x, p.pa.y), rgba(45, 58, 75), 1.0f);
    return p;
}
} // namespace

bool draw_gate_curve_graph(const char* id, float& threshold_db, bool enabled, float meter, ImVec2 size) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    bool active = ImGui::IsItemActive();
    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DynPlot p = dyn_plot_frame(dl, a, b);
    bool changed = false;
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
        threshold_db = clampf(std::round(p.x_to_db(ImGui::GetIO().MousePos.x)), -80.0f, 0.0f);
        changed = true;
    }
    ImVec2 pts[81];
    for (int i = 0; i <= 80; ++i) {
        float in_db = -80.0f + i;
        pts[i] = v2(p.to_x(in_db), p.to_y(gate_transfer_db(in_db, threshold_db, enabled)));
    }
    ImU32 col = enabled ? rgba(46, 213, 115) : rgba(100, 110, 125);
    dl->AddPolyline(pts, 81, col, 0, 2.4f);
    ImVec2 knee = v2(p.to_x(threshold_db), p.to_y(threshold_db));
    dl->AddCircleFilled(knee, 6.0f, col);
    dl->AddCircle(knee, 6.0f, rgba(255, 255, 255), 0, 1.5f);
    if (meter > -80.0f) {
        dl->AddCircleFilled(v2(p.to_x(meter), p.to_y(gate_transfer_db(meter, threshold_db, enabled))), 4.5f, rgba(255, 220, 60));
    }
    char buf[48];
    std::snprintf(buf, sizeof(buf), "GATE TH: %.0f dB", threshold_db);
    add_text_aligned(dl, v2(p.pa.x + 4, p.pa.y + 4), 0, 0, buf, col, fs(10.5f));
    return changed;
}

bool draw_comp_curve_graph(const char* id, float& threshold_db, float ratio, float gain_db, bool enabled, float meter, ImVec2 size) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    bool active = ImGui::IsItemActive();
    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DynPlot p = dyn_plot_frame(dl, a, b);
    bool changed = false;
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
        threshold_db = clampf(std::round(p.x_to_db(ImGui::GetIO().MousePos.x) * 2.0f) / 2.0f, -80.0f, 0.0f);
        changed = true;
    }
    ImVec2 pts[81];
    for (int i = 0; i <= 80; ++i) {
        float in_db = -80.0f + i;
        pts[i] = v2(p.to_x(in_db), p.to_y(comp_transfer_db(in_db, threshold_db, ratio, gain_db, enabled)));
    }
    ImU32 col = enabled ? rgba(255, 175, 0) : rgba(100, 110, 125);
    dl->AddPolyline(pts, 81, col, 0, 2.4f);
    ImVec2 knee = v2(p.to_x(threshold_db), p.to_y(comp_transfer_db(threshold_db, threshold_db, ratio, gain_db, enabled)));
    dl->AddCircleFilled(knee, 6.0f, col);
    dl->AddCircle(knee, 6.0f, rgba(255, 255, 255), 0, 1.5f);
    if (meter > -80.0f) {
        dl->AddCircleFilled(v2(p.to_x(meter), p.to_y(comp_transfer_db(meter, threshold_db, ratio, gain_db, enabled))), 4.5f, rgba(0, 235, 255));
    }
    float gr = (enabled && meter > threshold_db) ? clampf((meter - threshold_db) * (1.0f - 1.0f / std::max(ratio, 1.0f)), 0, 20) : 0.0f;
    if (gr > 0.05f) {
        float gh = gr / 20.0f * (p.pb.y - p.pa.y);
        dl->AddRectFilled(v2(p.pb.x - 8.0f, p.pa.y), v2(p.pb.x - 2.0f, p.pa.y + gh), rgba(231, 76, 60), 2.0f);
    }
    char buf[64];
    if (gr > 0.1f) std::snprintf(buf, sizeof(buf), "COMP %.1f:1 | GR -%.1fdB", ratio, gr);
    else std::snprintf(buf, sizeof(buf), "COMP %.1f:1 | TH:%.1fdB", ratio, threshold_db);
    add_text_aligned(dl, v2(p.pa.x + 4, p.pa.y + 4), 0, 0, buf, col, fs(10.5f));
    return changed;
}

bool draw_rotary_knob(const char* id_label, float& val, float min, float max, float default_val,
                      const char* value_text, ImU32 accent, float diameter, const char* tooltip) {
    ImVec2 size = v2(diameter + 18.0f, diameter + 30.0f);
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::PushID(id_label);
    ImGui::InvisibleButton("##knob", size);
    ImGui::PopID();
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    float wheel = consume_wheel_on_hovered_item();
    bool changed = false;
    ImGuiIO& io = ImGui::GetIO();
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        val = default_val;
        changed = true;
    } else if (active && std::fabs(io.MouseDelta.y) > 0.0f) {
        float d = -io.MouseDelta.y * 0.0065f * (max - min);
        val = clampf(val + d, min, max);
        changed = true;
    }
    if (std::fabs(wheel) > 0.01f) {
        float mult = io.KeyShift ? 0.003f : 0.015f;
        val = clampf(val + (max - min) * mult * (wheel > 0 ? 1.0f : -1.0f), min, max);
        changed = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cx = a.x + size.x * 0.5f;
    ImVec2 c = v2(cx, a.y + 13.0f + diameter * 0.5f);
    float r = diameter * 0.44f;
    const char* lbl_end = ImGui::FindRenderedTextEnd(id_label);
    std::string lbl(id_label, lbl_end);
    add_text_aligned(dl, v2(cx, a.y + 1.0f), 0.5f, 0.0f, lbl.c_str(), rgba(165, 180, 200), fs(10.0f));

    const float start = IM_PI * 0.75f, sweep = IM_PI * 1.5f;
    float norm = clampf((val - min) / (max - min), 0.0f, 1.0f);
    dl->PathArcTo(c, r + 3.0f, start, start + sweep, 24);
    dl->PathStroke(rgba(30, 38, 52), 0, 2.5f);
    if (norm > 0.001f) {
        dl->PathArcTo(c, r + 3.0f, start, start + norm * sweep, std::max(2, static_cast<int>(norm * 24)));
        dl->PathStroke(accent, 0, 2.8f);
    }
    dl->AddCircleFilled(c, r, rgba(26, 33, 46));
    dl->AddCircle(c, r, (hovered || active) ? accent : rgba(65, 80, 105), 0, 1.2f);
    float ang = start + norm * sweep;
    dl->AddLine(v2(c.x + std::cos(ang) * r * 0.28f, c.y + std::sin(ang) * r * 0.28f),
                v2(c.x + std::cos(ang) * r * 0.88f, c.y + std::sin(ang) * r * 0.88f), accent, 2.2f);
    add_text_aligned(dl, v2(cx, a.y + size.y - 1.0f), 0.5f, 1.0f, value_text, rgba(220, 230, 245), fs(10.0f));
    return changed;
}

float db_to_fader_norm(float db, float max_db) {
    float n;
    if (db <= -119.0f) n = 0.0f;
    else if (db >= -20.0f) n = 0.35f + ((db + 20.0f) / (max_db + 20.0f)) * 0.65f;
    else n = ((db + 120.0f) / 100.0f) * 0.35f;
    return clampf(n, 0.0f, 1.0f);
}

float fader_norm_to_db(float norm, float max_db) {
    float n = clampf(norm, 0.0f, 1.0f);
    if (n <= 0.01f) return -120.0f;
    if (n >= 0.35f) return -20.0f + ((n - 0.35f) / 0.65f) * (max_db + 20.0f);
    return -120.0f + (n / 0.35f) * 100.0f;
}

bool draw_console_fader_and_meter(const char* id, float& db, float max_db, float meter_db, ImU32 accent, float width, float height) {
    float w = std::max(width, 38.0f), h = std::max(height, 36.0f);
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, v2(w, h));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    float wheel = consume_wheel_on_hovered_item();
    bool changed = false;
    ImGuiIO& io = ImGui::GetIO();

    float track_h = std::max(h - 20.0f, 20.0f);
    float track_top = a.y + 10.0f, track_bot = track_top + track_h;

    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        db = 0.0f;
        changed = true;
    } else if (active) {
        float norm = clampf((track_bot - io.MousePos.y) / track_h, 0.0f, 1.0f);
        float nd = std::round(fader_norm_to_db(norm, max_db) * 10.0f) / 10.0f;
        if (nd != db) {
            db = nd;
            changed = true;
        }
    }
    if (std::fabs(wheel) > 0.01f) {
        float sg = wheel > 0 ? 1.0f : -1.0f;
        if (io.KeyShift) db = std::round(clampf(db + sg * 0.1f, -120.0f, max_db) * 10.0f) / 10.0f;
        else db = std::round(fader_norm_to_db(clampf(db_to_fader_norm(db, max_db) + sg * 0.012f, 0, 1), max_db) * 10.0f) / 10.0f;
        changed = true;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    float cx = a.x + w * 0.5f;
    float fx = cx - clampf(w * 0.16f, 7.0f, 16.0f);
    float mx = cx + clampf(w * 0.28f, 13.0f, 26.0f);
    float mw = clampf(w * 0.12f, 6.0f, 10.0f);

    const std::pair<float, const char*> ticks[8] = {
        {10, "+10"}, {5, "+5"}, {0, "0"}, {-5, "-5"}, {-10, "-10"}, {-20, "-20"}, {-40, "-40"}, {-120, "\xE2\x88\x9E"}};
    float th = clampf(w * 0.15f, 7.0f, 13.0f);
    for (const auto& [tdb, tl] : ticks) {
        if (tdb > max_db) continue;
        float y = track_bot - db_to_fader_norm(tdb, max_db) * track_h;
        bool z = std::fabs(tdb) < 0.1f;
        dl->AddLine(v2(fx - th, y), v2(fx + th, y), z ? rgba(0, 210, 255) : rgba(55, 68, 88), z ? 1.5f : 0.8f);
        if (w >= 48.0f) {
            add_text_aligned(dl, v2((fx + mx - mw * 0.5f) * 0.5f + 2.0f, y), 0.5f, 0.5f, tl,
                             z ? rgba(200, 230, 255) : rgba(105, 120, 142), fs(8.5f));
        }
    }
    dl->AddRectFilled(v2(fx - 2.5f, track_top), v2(fx + 2.5f, track_bot), rgba(8, 11, 16), 2.0f);
    dl->AddRect(v2(fx - 2.5f, track_top), v2(fx + 2.5f, track_bot), rgba(38, 48, 65), 2.0f);
    float norm = db_to_fader_norm(db, max_db);
    float cap_y = track_bot - norm * track_h;
    if (norm > 0.01f) dl->AddRectFilled(v2(fx - 1.5f, cap_y), v2(fx + 1.5f, track_bot), accent, 1.0f);

    float cap_w = clampf(w * 0.38f, 20.0f, 30.0f), cap_h = clampf(track_h * 0.16f, 18.0f, 30.0f);
    ImVec2 c0 = v2(fx - cap_w * 0.5f, cap_y - cap_h * 0.5f), c1 = v2(fx + cap_w * 0.5f, cap_y + cap_h * 0.5f);
    dl->AddRectFilled(c0, c1, rgba(48, 58, 74), 4.0f);
    dl->AddRectFilled(v2(c0.x + 2, c0.y + 3), v2(c1.x - 2, c1.y - 3), rgba(32, 40, 54), 2.0f);
    dl->AddRect(c0, c1, (hovered || active) ? accent : rgba(110, 125, 148), 4.0f, 0, 1.2f);
    for (float dy : {-5.0f, -2.5f, 2.5f, 5.0f}) {
        if (std::fabs(dy) < cap_h * 0.4f) dl->AddLine(v2(c0.x + 4, cap_y + dy), v2(c1.x - 4, cap_y + dy), rgba(72, 85, 105), 1.0f);
    }
    dl->AddLine(v2(c0.x + 2, cap_y), v2(c1.x - 2, cap_y), rgba(255, 255, 255), 2.2f);

    int segs = track_h < 90.0f ? 16 : 24;
    float gap = 1.4f;
    float seg_h = std::max((track_h - (segs - 1) * gap) / segs, 1.5f);
    float mn = clampf((meter_db + 65.0f) / 68.0f, 0.0f, 1.0f);
    int lit = static_cast<int>(std::round(mn * segs));
    int red_t = segs * 22 / 24, yel_t = segs * 17 / 24;
    for (int s = 0; s < segs; ++s) {
        float top = track_bot - (s + 1) * seg_h - s * gap;
        bool on = s < lit;
        ImU32 col;
        if (s >= red_t) col = on ? rgba(255, 56, 56) : rgba(48, 18, 22);
        else if (s >= yel_t) col = on ? rgba(255, 205, 35) : rgba(46, 40, 16);
        else col = on ? rgba(38, 222, 129) : rgba(16, 38, 28);
        dl->AddRectFilled(v2(mx - mw * 0.5f, top), v2(mx + mw * 0.5f, top + seg_h), col, 1.0f);
    }
    return changed;
}

bool draw_pill_button(const char* label, bool active, ImU32 active_bg, ImVec2 size, const char* tooltip) {
    ImU32 text_col = active ? rgba(255, 255, 255) : rgba(185, 198, 215);
    float fsz = fs(10.5f);
    const char* end = ImGui::FindRenderedTextEnd(label);
    std::string vis(label, end);
    ImVec2 ts = calc_text(vis.c_str(), fsz);
    ImVec2 final_size = size;
    if (size.x <= 0.0f) final_size.x = ts.x + 14.0f;
    else if (size.x >= 60.0f) final_size.x = std::max(size.x, ts.x + 12.0f);
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(label, final_size);
    bool hovered = ImGui::IsItemHovered();
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);
    ImVec2 b = v2(a.x + final_size.x, a.y + final_size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 bg = active ? active_bg : (hovered ? rgba(42, 54, 72) : rgba(24, 31, 44));
    ImU32 border = active ? rgba(255, 255, 255) : (hovered ? active_bg : rgba(55, 68, 88));
    dl->AddRectFilled(a, b, bg, 4.0f);
    dl->AddRect(a, b, border, 4.0f, 0, 1.0f);
    dl->PushClipRect(v2(a.x + 1.5f, a.y + 1.0f), v2(b.x - 1.5f, b.y - 1.0f), true);
    add_text_aligned(dl, v2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 0.5f, 0.5f, vis.c_str(), text_col, fsz);
    dl->PopClipRect();
    return clicked;
}

bool draw_egui_slider(const char* id, float& val, float min_v, float max_v, float width, float reset_val,
                      const char* right_text, const char* tooltip, float height) {
    float fsz = fs(10.0f);
    ImVec2 rts = right_text ? calc_text(right_text, fsz) : v2(0.0f, 0.0f);
    float text_gap = (right_text && rts.x > 0.0f) ? 6.0f : 0.0f;
    float total_w = std::max(width, 36.0f);
    float rail_w = std::max(total_w - rts.x - text_gap, 28.0f);
    float h = std::max(height, 14.0f);

    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, v2(rail_w + text_gap + rts.x, h));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    float wheel = consume_wheel_on_hovered_item();
    if (tooltip) ImGui::SetItemTooltip("%s", tooltip);

    bool changed = false;
    float pad_r = 7.0f;
    float x0 = a.x + pad_r;
    float x1 = a.x + rail_w - pad_r;
    float span = std::max(x1 - x0, 4.0f);
    float range = (max_v > min_v) ? (max_v - min_v) : 1.0f;

    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        val = clampf(reset_val, min_v, max_v);
        changed = true;
    } else if (active && (ImGui::IsMouseDown(ImGuiMouseButton_Left))) {
        float t = clampf((ImGui::GetIO().MousePos.x - x0) / span, 0.0f, 1.0f);
        float nv = min_v + t * range;
        if (std::fabs(nv - val) > 0.001f) {
            val = nv;
            changed = true;
        }
    } else if (std::fabs(wheel) > 0.01f) {
        float step = range * 0.025f;
        val = clampf(val + (wheel > 0.0f ? step : -step), min_v, max_v);
        changed = true;
    }

    float t = clampf((val - min_v) / range, 0.0f, 1.0f);
    float cy = std::floor(a.y + h * 0.5f) + 0.5f;
    float tx = x0 + t * span;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Thin rounded rail (egui style)
    dl->AddRectFilled(v2(x0 - 3.0f, cy - 2.5f), v2(x1 + 3.0f, cy + 2.5f), rgba(22, 29, 42), 2.5f);
    if (tx > x0 + 1.0f) {
        dl->AddRectFilled(v2(x0 - 3.0f, cy - 2.5f), v2(tx, cy + 2.5f), rgba(0, 150, 205, 110), 2.5f);
    }
    float r = (active || hovered) ? 7.0f : 6.2f;
    ImU32 knob_fill = active ? rgba(44, 62, 86) : (hovered ? rgba(36, 48, 68) : rgba(24, 32, 46));
    ImU32 knob_border = active ? rgba(0, 225, 255) : (hovered ? rgba(215, 230, 248) : rgba(155, 175, 200));
    dl->AddCircleFilled(v2(tx, cy), r, knob_fill, 20);
    dl->AddCircle(v2(tx, cy), r, knob_border, 20, 1.4f);

    if (right_text && rts.x > 0.0f) {
        add_text_aligned(dl, v2(a.x + rail_w + text_gap, a.y + h * 0.5f), 0.0f, 0.5f, right_text, rgba(190, 205, 225), fsz);
    }
    return changed;
}

void draw_vsep(float row_height, bool dark) {
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(v2(5.0f, row_height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float x = std::floor(a.x + 2.0f) + 0.5f;
    dl->AddLine(v2(x, a.y + 2.0f), v2(x, a.y + row_height - 2.0f), dark ? rgba(52, 66, 88) : rgba(175, 190, 210), 1.0f);
}

void draw_row_label(const char* text, ImU32 col, float row_height, float font_pt) {
    float fsz = fs(font_pt);
    ImVec2 ts = calc_text(text, fsz);
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::Dummy(v2(ts.x, row_height));
    add_text_aligned(ImGui::GetWindowDrawList(), v2(a.x, a.y + row_height * 0.5f), 0.0f, 0.5f, text, col, fsz);
}

bool draw_horizontal_gain_bar(const char* id, float& gain_db, float width, bool text_is_light) {
    ImVec2 size = v2(std::max(width, 32.0f), 14.0f);
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    ImGui::SetItemTooltip("Ganho do Pré-Amplificador (0 a +60 dB): Arraste na horizontal para ajustar a sensibilidade. Duplo clique zera (0 dB)");
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    float wheel = consume_wheel_on_hovered_item();
    bool changed = false;
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        gain_db = 0.0f;
        changed = true;
    } else if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
        gain_db = std::round(clampf((ImGui::GetIO().MousePos.x - a.x) / size.x, 0, 1) * 60.0f);
        changed = true;
    } else if (std::fabs(wheel) > 0.01f) {
        gain_db = clampf(gain_db + (wheel > 0 ? 1.0f : -1.0f), 0.0f, 60.0f);
        changed = true;
    }
    ImVec2 b = v2(a.x + size.x, a.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, rgba(12, 16, 24), 3.0f);
    float n = clampf(gain_db / 60.0f, 0, 1);
    if (n > 0.005f) {
        ImU32 fc = gain_db >= 48.0f ? rgba(231, 76, 60) : (gain_db >= 32.0f ? rgba(230, 126, 34) : rgba(211, 84, 0));
        dl->AddRectFilled(a, v2(a.x + size.x * n, b.y), fc, 3.0f);
    }
    dl->AddRect(a, b, hovered ? rgba(255, 160, 60) : rgba(48, 60, 78), 3.0f);
    char buf[32];
    if (width < 62.0f) std::snprintf(buf, sizeof(buf), "G +%.0f", gain_db);
    else std::snprintf(buf, sizeof(buf), "GAIN +%.0fdB", gain_db);
    add_text_aligned(dl, v2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 0.5f, 0.5f, buf,
                     (text_is_light || n > 0.35f) ? rgba(255, 255, 255) : rgba(220, 230, 245), fs(9.5f));
    return changed;
}

void draw_color_palette_grid(Axios24State& state, SelectedChannel sel, int cols, float swatch) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    int c = std::max(cols, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, v2(3, 3));
    for (int i = 0; i < 32; ++i) {
        if (i % c != 0) ImGui::SameLine();
        ImGui::PushID(i);
        ImVec2 a = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##sw", v2(swatch, swatch))) {
            state.set_channel_color_idx(sel, static_cast<uint8_t>(i));
        }
        ImGui::PopID();
        ImVec2 b = v2(a.x + swatch, a.y + swatch);
        dl->AddRectFilled(a, b, STRIP_PALETTE[i], 3.0f);
        if (state.channel_color_idx(sel) == i) {
            dl->AddRect(a, b, state.dark_theme ? rgba(255, 255, 255) : rgba(0, 0, 0), 3.0f, 0, 2.0f);
        }
    }
    ImGui::PopStyleVar();
}

void channel_context_menu_body(Axios24State& state, SelectedChannel sel) {
    ImGui::TextUnformatted(("Canal: " + state.channel_name(sel)).c_str());
    ImGui::Separator();
    ImGui::TextUnformatted("Renomear Canal:");
    std::string cur = state.channel_name(sel);
    ImGui::SetNextItemWidth(200.0f);
    if (input_text_std("##ctx_rename", cur)) {
        state.set_channel_name(sel, cur);
    }
    ImGui::Dummy(v2(0, 2));
    ImGui::TextUnformatted("Cor do Canal (32 cores):");
    draw_color_palette_grid(state, sel, 8, 17.0f);

    auto [group, ch] = sel.group_and_index();
    if ((group == 1 && ch < 24) || (group == 3 && ch < 10)) {
        ImGui::Separator();
        ImGui::TextUnformatted("Link de Canais (Sem mexer no Pan):");
        size_t pa = (ch / 2) * 2;
        bool is_st = (group == 1) ? state.is_input_stereo_linked(ch) : state.is_output_stereo_linked(ch);
        char lbl[96];
        if (group == 1) std::snprintf(lbl, sizeof(lbl), "\xEF\x83\x81 Link Par CH%zu+%zu (%s)", pa + 1, pa + 2, is_st ? "ON" : "OFF");
        else if (ch >= 8) std::snprintf(lbl, sizeof(lbl), "\xEF\x83\x81 Link MAIN L & R (%s)", is_st ? "ON" : "OFF");
        else std::snprintf(lbl, sizeof(lbl), "\xEF\x83\x81 Link AUX%zu+%zu (%s)", pa + 1, pa + 2, is_st ? "ON" : "OFF");
        if (ImGui::Button(lbl)) {
            if (group == 1) state.set_input_stereo_linked(ch, !is_st);
            else state.set_output_stereo_linked(ch, !is_st);
        }
        if (group == 1 && ch < 24) {
            uint8_t cg = state.input_custom_link_group(ch);
            ImGui::TextUnformatted("Juntar:");
            for (uint8_t g = 0; g <= 4; ++g) {
                ImGui::SameLine();
                char gl[8];
                if (g == 0) std::snprintf(gl, sizeof(gl), "Off");
                else std::snprintf(gl, sizeof(gl), "%c", 'A' + g - 1);
                ImGui::PushID(g);
                if (ImGui::Selectable(gl, cg == g, ImGuiSelectableFlags_NoAutoClosePopups, v2(26, 0))) {
                    state.set_input_custom_link_group(ch, g);
                }
                ImGui::PopID();
            }
        }
    }
    if (group == 1 && state.sends_on_fader.kind == SendsOnFaderKind::Aux) {
        size_t aux = state.sends_on_fader.idx;
        ImGui::Separator();
        bool pre = state.input_aux_pre_fader(ch, aux);
        char bl[64];
        std::snprintf(bl, sizeof(bl), pre ? "AUX %zu \xE2\x80\x94 Mudar p/ POST Fader" : "AUX %zu \xE2\x80\x94 Mudar p/ PRE Fader", aux + 1);
        if (ImGui::Button(bl)) {
            state.set_input_aux_pre_fader(ch, aux, !pre);
            ImGui::CloseCurrentPopup();
        }
    }
    size_t flat_id = sel.flat_id();
    if (group != 4) {
        if (flat_id < 38) {
            ImGui::Separator();
            ImGui::TextUnformatted("DCA:");
            for (size_t d = 0; d < 4; ++d) {
                ImGui::SameLine();
                bool mem = state.is_in_dca_group(d, flat_id);
                char dl[8];
                std::snprintf(dl, sizeof(dl), "D%zu", d + 1);
                if (ImGui::Selectable(dl, mem, ImGuiSelectableFlags_NoAutoClosePopups, v2(26, 0))) {
                    state.set_in_dca_group(d, flat_id, !mem);
                }
            }
        }
    } else {
        ImGui::Separator();
        if (ImGui::Button("\xEF\x82\x85 Configurar Canais do DCA")) {
            state.top_tab = TopNavTab::Settings;
            state.settings_tab = SettingsSubTab::DcaGroup;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::Separator();
    if (flat_id < 42) {
        bool safe = state.recall_safe_channels[flat_id];
        if (ImGui::Button(safe ? "\xEF\x80\xA3 Recall Safe: ATIVO (Destravar)" : "\xEF\x82\x9C Recall Safe (Travar na troca de cena)")) {
            state.recall_safe_channels[flat_id] = !safe;
        }
    }
    if (group == 1 && ch < 24) {
        bool am = state.automix_channels[ch];
        if (ImGui::Button(am ? "\xEF\x80\x8C Auto-Mixer (Dugan): ATIVO" : "Auto-Mixer (Dugan): Adicionar")) {
            state.automix_channels[ch] = !am;
            if (!am) state.automix_enabled = true;
        }
    }
    if (ImGui::Button("\xEF\x83\x85 Copiar Canal")) {
        state.clipboard_channel = sel;
        state.toast("Canal " + state.channel_name(sel) + " copiado!");
        ImGui::CloseCurrentPopup();
    }
    if (state.clipboard_channel && *state.clipboard_channel != sel) {
        if (ImGui::Button("\xEF\x83\xAA Colar Canal Aqui")) {
            state.paste_channel_from(*state.clipboard_channel, sel);
            ImGui::CloseCurrentPopup();
        }
    }
}

// =============================================================================
// CHANNEL STRIP
// =============================================================================
void draw_channel_strip(Axios24State& state, SelectedChannel sel, float strip_w, float strip_height, bool is_master) {
    bool is_selected = state.selected_channel == sel;
    ImU32 strip_color = STRIP_PALETTE[state.channel_color_idx(sel) % 32];
    auto [group, ch] = sel.group_and_index();
    size_t flat_id = sel.flat_id();
    bool dark = state.dark_theme;
    ImGuiIO& io = ImGui::GetIO();

    strip_w = std::max(strip_w, 44.0f);
    strip_height = std::max(strip_height, 120.0f);

    ImGui::PushID(static_cast<int>(flat_id + (is_master ? 1000 : 0)));
    ImVec2 ra = ImGui::GetCursorScreenPos();
    ImVec2 rb = v2(ra.x + strip_w, ra.y + strip_height);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImU32 base_bg = is_selected ? (dark ? rgba(22, 30, 44) : rgba(218, 232, 248))
                  : is_master ? (dark ? rgba(16, 24, 36) : rgba(225, 233, 245))
                  : (dark ? rgba(16, 21, 30) : rgba(236, 240, 246));
    float tint = is_master ? 0.16f : (is_selected ? (dark ? 0.34f : 0.38f) : (dark ? 0.24f : 0.28f));
    auto blend = [](int x, int y, float t) { return static_cast<int>(clampf(std::round(x * (1 - t) + y * t), 0, 255)); };
    int br = blend(col_r(base_bg), col_r(strip_color), tint);
    int bgc = blend(col_g(base_bg), col_g(strip_color), tint);
    int bb = blend(col_b(base_bg), col_b(strip_color), tint);
    ImU32 bg_col = rgba(br, bgc, bb);
    int luma = (br * 299 + bgc * 587 + bb * 114) / 1000;
    bool text_light = luma < 145;
    ImU32 border = is_selected ? rgba(0, 225, 255) : is_master ? rgba(0, 140, 180) : (dark ? rgba(48, 60, 78) : rgba(175, 188, 206));
    dl->AddRectFilled(ra, rb, bg_col, 6.0f);
    dl->AddRect(ra, rb, border, 6.0f, 0, is_selected ? 2.0f : 1.0f);
    dl->AddRectFilled(ra, v2(rb.x, ra.y + 6.0f), strip_color, 4.0f, ImDrawFlags_RoundCornersTop);

    float scribble_top = rb.y - 23.0f;
    ImVec2 ia = v2(ra.x + 3.0f, ra.y + 8.0f), ib = v2(rb.x - 3.0f, scribble_top - 2.0f);
    float inner_w = std::max(strip_w - 8.0f, 36.0f);
    float x0 = ra.x + (strip_w - inner_w) * 0.5f;
    float y = ia.y;
    ImGui::PushClipRect(ia, ib, true);
    auto at = [&](float h) {
        ImGui::SetCursorScreenPos(v2(x0, y));
        y += h + 3.0f;
    };

    char badge[16];
    if (sel.kind == SelectedKind::Input && ch < 24) std::snprintf(badge, sizeof(badge), "CH %02zu", ch + 1);
    else if (sel.kind == SelectedKind::Input) std::snprintf(badge, sizeof(badge), "DIGI");
    else if (sel.kind == SelectedKind::Fx) std::snprintf(badge, sizeof(badge), "FX %zu", ch + 1);
    else if (sel.kind == SelectedKind::Output && ch < 8) std::snprintf(badge, sizeof(badge), "AUX %zu", ch + 1);
    else if (sel.kind == SelectedKind::Output && ch == 8) std::snprintf(badge, sizeof(badge), "MAIN L");
    else if (sel.kind == SelectedKind::Output) std::snprintf(badge, sizeof(badge), "MAIN R");
    else std::snprintf(badge, sizeof(badge), "DCA %zu", ch + 1);

    // Header / rename
    at(20.0f);
    if (state.renaming_channel && *state.renaming_channel == sel) {
        ImGui::SetNextItemWidth(inner_w);
        if (g_rename_focus_pending) {
            ImGui::SetKeyboardFocusHere();
            g_rename_focus_pending = false;
        }
        bool enter = input_text_std("##rename", state.rename_buffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        bool deact = ImGui::IsItemDeactivated();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            state.renaming_channel.reset();
        } else if (enter || deact) {
            std::string nn = state.rename_buffer;
            while (!nn.empty() && std::isspace(static_cast<unsigned char>(nn.back()))) nn.pop_back();
            while (!nn.empty() && std::isspace(static_cast<unsigned char>(nn.front()))) nn.erase(nn.begin());
            if (!nn.empty()) state.set_channel_name(sel, nn);
            state.renaming_channel.reset();
        }
    } else {
        const std::string& nm = state.channel_name(sel);
        ImVec2 ha = ImGui::GetCursorScreenPos();
        ImVec2 hb = v2(ha.x + inner_w, ha.y + 20.0f);
        bool clicked = ImGui::InvisibleButton("##hdr", v2(inner_w, 20.0f));
        bool hdr_hov = ImGui::IsItemHovered();
        ImU32 hc = is_selected ? (hdr_hov ? rgba(40, 230, 255) : rgba(0, 220, 255))
                               : (hdr_hov ? rgba(44, 56, 76) : (dark ? rgba(28, 37, 52) : rgba(206, 215, 228)));
        ImU32 tc = is_selected ? rgba(10, 14, 20) : (dark ? rgba(255, 255, 255) : rgba(20, 28, 40));
        dl->AddRectFilled(ha, hb, hc, 4.0f);
        if (!is_selected) {
            dl->AddRect(ha, hb, dark ? rgba(48, 60, 80) : rgba(175, 188, 206), 4.0f, 0, 1.0f);
        }
        dl->PushClipRect(v2(ha.x + 2.0f, ha.y + 1.0f), v2(hb.x - 2.0f, hb.y - 1.0f), true);
        add_text_aligned(dl, v2((ha.x + hb.x) * 0.5f, (ha.y + hb.y) * 0.5f), 0.5f, 0.5f, nm.c_str(), tc, fs(11.0f));
        dl->PopClipRect();
        ImGui::SetItemTooltip("Duplo clique para renomear | Botão direito para mudar cor e opções");
        if (hdr_hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            state.renaming_channel = sel;
            state.rename_buffer = nm;
            g_rename_focus_pending = true;
        } else if (clicked) {
            if (io.KeyCtrl) {
                state.ctrl_link_channel(sel);
            } else {
                state.selected_channel = sel;
                if (state.clipboard_channel && state.settings_tab == SettingsSubTab::CopyPaste) {
                    state.paste_channel_from(*state.clipboard_channel, sel);
                }
            }
        }
        if (ImGui::BeginPopupContextItem("ctx_hdr")) {
            channel_context_menu_body(state, sel);
            ImGui::EndPopup();
        }
    }

    if (!is_master) {
        if (group == 1 && ch < 24 && strip_height >= 160.0f) {
            float g = state.input_preamp_gain_db(ch);
            at(14.0f);
            if (draw_horizontal_gain_bar("##gain", g, inner_w, text_light)) {
                state.set_input_preamp_gain_db(ch, g);
                state.selected_channel = sel;
            }
        }
        if (state.view_mode == ViewMode::Normal) {
            float half = (inner_w - 2.0f) * 0.5f;
            if (group == 1 && ch < 24 && strip_height >= 330.0f) {
                at(16.0f);
                bool p48 = state.input_phantom_48v(ch);
                if (draw_pill_button("48V", p48, rgba(231, 76, 60), v2(half, 16),
                                     "Phantom Power +48V: Alimenta microfones condensadores e Direct Box ativos (com proteção anti-estalo)")) {
                    state.set_input_phantom_48v(ch, !p48);
                }
                ImGui::SameLine(0, 2);
                bool inv = state.input_phase_invert(ch);
                if (draw_pill_button("\xC3\x98##ph", inv, rgba(243, 156, 18), v2(half, 16),
                                     "Inversão de Fase (180°): Corrige cancelamento de áudio entre microfones próximos")) {
                    state.set_input_phase_invert(ch, !inv);
                }
            } else if (group == 3 && strip_height >= 330.0f) {
                at(16.0f);
                bool inv = state.output_phase_invert(ch);
                if (draw_pill_button("\xC3\x98 FASE", inv, rgba(243, 156, 18), v2(inner_w, 16), "Inversão de Fase (180°) desta saída")) {
                    state.set_output_phase_invert(ch, !inv);
                }
            }
            if (group <= 3 && strip_height >= 320.0f) {
                at(28.0f);
                if (draw_mini_eq_thumbnail("##mini_eq", state, group, ch, v2(inner_w, 28),
                                           "Mini Curva de Equalização: Clique para abrir o Equalizador completo (PEQ / RTA)")) {
                    state.selected_channel = sel;
                    state.top_tab = TopNavTab::PeqGeq;
                }
            }
            if (group == 1 && strip_height >= 330.0f) {
                at(16.0f);
                float w3 = (inner_w - 4.0f) / 3.0f;
                bool g_on = state.input_gate_enabled(ch);
                if (draw_pill_button("GT", g_on, rgba(46, 204, 113), v2(w3, 16), "Noise Gate: Corta ruídos e vazamentos abaixo do Threshold")) {
                    state.set_input_gate_enabled(ch, !g_on);
                    state.selected_channel = sel;
                }
                ImGui::SameLine(0, 2);
                bool c_on = state.comp_enabled(1, ch);
                if (draw_pill_button("CP", c_on, rgba(243, 156, 18), v2(w3, 16), "Compressor Dinâmico: Controla picos e mantém o volume mais estável")) {
                    state.set_comp_enabled(1, ch, !c_on);
                    state.selected_channel = sel;
                }
                ImGui::SameLine(0, 2);
                bool e_on = state.eq_enabled(1, ch);
                if (draw_pill_button("EQ", e_on, rgba(0, 188, 212), v2(w3, 16), "Equalizador Paramétrico (PEQ): Liga ou desliga o EQ deste canal")) {
                    state.set_eq_enabled(1, ch, !e_on);
                    state.selected_channel = sel;
                }
            } else if (group == 3 && strip_height >= 330.0f) {
                at(16.0f);
                bool c_on = state.comp_enabled(3, ch);
                if (draw_pill_button("COMP", c_on, rgba(243, 156, 18), v2(half, 16), "Compressor da Saída: Controla picos e protege caixas/fones")) {
                    state.set_comp_enabled(3, ch, !c_on);
                    state.selected_channel = sel;
                }
                ImGui::SameLine(0, 2);
                bool e_on = state.eq_enabled(3, ch);
                if (draw_pill_button("PEQ", e_on, rgba(0, 188, 212), v2(half, 16), "Equalizador Paramétrico (PEQ) desta saída")) {
                    state.set_eq_enabled(3, ch, !e_on);
                    state.selected_channel = sel;
                }
            }
            if (group == 1 && strip_height >= 350.0f) {
                float pan = static_cast<float>(state.input_pan(ch));
                char pt[16];
                if (std::fabs(pan) < 1.0f) std::snprintf(pt, sizeof(pt), "L=R");
                else if (pan < 0) std::snprintf(pt, sizeof(pt), "L%.0f", -pan);
                else std::snprintf(pt, sizeof(pt), "R%.0f", pan);
                float kd = 26.0f;
                ImGui::SetCursorScreenPos(v2(ra.x + (strip_w - (kd + 18.0f)) * 0.5f, y));
                y += kd + 30.0f + 3.0f;
                if (draw_rotary_knob("PAN", pan, -100, 100, 0, pt, strip_color, kd)) {
                    state.set_input_pan(ch, static_cast<int>(std::round(pan)));
                }
            }
        } else {
            float kd = strip_height >= 520.0f ? 26.0f : 22.0f;
            auto knob_at = [&]() {
                ImGui::SetCursorScreenPos(v2(ra.x + (strip_w - (kd + 18.0f)) * 0.5f, y));
                y += kd + 30.0f + 3.0f;
            };
            if (group == 1) {
                if (strip_height >= 280.0f) {
                    float g = state.input_preamp_gain_db(ch);
                    char t[16];
                    std::snprintf(t, sizeof(t), "+%.0fdB", g);
                    knob_at();
                    if (draw_rotary_knob("GAIN", g, 0, 60, 0, t, rgba(231, 76, 60), kd)) state.set_input_preamp_gain_db(ch, g);
                }
                if (strip_height >= 360.0f) {
                    float th = state.comp_threshold_db(1, ch);
                    char t[16];
                    std::snprintf(t, sizeof(t), "%.0fdB", th);
                    knob_at();
                    if (draw_rotary_knob("COMP", th, -60, 0, 0, t, rgba(243, 156, 18), kd)) {
                        state.set_comp_enabled(1, ch, true);
                        state.set_comp_threshold_db(1, ch, th);
                    }
                }
                if (strip_height >= 460.0f) {
                    auto bh = state.peq_band(1, ch, 3);
                    char t[16];
                    std::snprintf(t, sizeof(t), "%+.1f", bh.gain_db);
                    knob_at();
                    if (draw_rotary_knob("EQ HI", bh.gain_db, -12, 12, 0, t, rgba(30, 144, 255), kd)) state.set_peq_band(1, ch, 3, bh);
                    auto bl = state.peq_band(1, ch, 0);
                    std::snprintf(t, sizeof(t), "%+.1f", bl.gain_db);
                    knob_at();
                    if (draw_rotary_knob("EQ LO", bl.gain_db, -12, 12, 0, t, rgba(255, 99, 71), kd)) state.set_peq_band(1, ch, 0, bl);
                }
                if (strip_height >= 520.0f) {
                    float pan = static_cast<float>(state.input_pan(ch));
                    char t[16];
                    if (std::fabs(pan) < 1.0f) std::snprintf(t, sizeof(t), "C");
                    else if (pan < 0) std::snprintf(t, sizeof(t), "L%.0f", -pan);
                    else std::snprintf(t, sizeof(t), "R%.0f", pan);
                    knob_at();
                    if (draw_rotary_knob("PAN", pan, -100, 100, 0, t, strip_color, kd)) state.set_input_pan(ch, static_cast<int>(std::round(pan)));
                }
            } else if (group <= 3 && strip_height >= 220.0f) {
                at(30.0f);
                if (draw_mini_eq_thumbnail("##mini_eq", state, group, ch, v2(inner_w, 30))) state.selected_channel = sel;
            }
        }
    } else if (group <= 3 && strip_height >= 220.0f) {
        at(24.0f);
        if (draw_mini_eq_thumbnail("##mini_eq", state, group, ch, v2(inner_w, 24),
                                   "Clique para abrir o Equalizador (PEQ 7 bandas + GEQ 31 bandas) do MAIN L/R")) {
            state.selected_channel = sel;
            state.top_tab = TopNavTab::PeqGeq;
        }
    }

    if (group == 1 && !is_master && strip_height >= 200.0f) {
        at(16.0f);
        if (state.sends_on_fader.kind == SendsOnFaderKind::Aux) {
            size_t aux = state.sends_on_fader.idx;
            bool pre = state.input_aux_pre_fader(ch, aux);
            if (draw_pill_button(pre ? "PRE FADER##pp" : "POST FADER##pp", true, pre ? rgba(26, 188, 156) : rgba(230, 126, 34), v2(inner_w, 16),
                                 "Alterna envio do canal para este AUX entre Pré-Fader (independente do fader principal) e Pós-Fader")) {
                state.set_input_aux_pre_fader(ch, aux, !pre);
            }
        } else {
            bool to_lr = state.input_to_main_lr(ch);
            bool unp = state.is_safe_unplugged(ch);
            float lr_w = (inner_w - 2.0f) * 0.54f, un_w = (inner_w - 2.0f) * 0.46f;
            if (draw_pill_button(to_lr ? "L/R##lr" : "!L/R##lr", to_lr, rgba(0, 165, 210), v2(lr_w, 16),
                                 "Envia este canal para o Master L/R (Se desligado, o som não sai no PA)")) {
                state.set_input_to_main_lr(ch, !to_lr);
            }
            ImGui::SameLine(0, 2);
            if (draw_pill_button(unp ? "OFF!##unp" : "\xEF\x87\xA6##unp", unp, rgba(230, 126, 34), v2(un_w, 16),
                                 "Modo Desplugar Cabo: Muta e baixa o volume sem estalo no PA para trocar instrumento/microfone")) {
                state.toggle_safe_unplug(ch);
            }
        }
    }

    // Solo & Mute
    at(20.0f);
    bool muted = state.channel_muted(sel);
    bool solo = state.channel_solo(sel);
    if (group != 4) {
        if (draw_pill_button("S##solo", solo, rgba(243, 156, 18), v2((inner_w - 2.0f) * 0.34f, 20),
                             "Solo (PFL): Ouve apenas este canal nos fones de monitoração sem afetar o PA (Atalho: tecla S)")) {
            state.set_channel_solo(sel, !solo);
        }
        ImGui::SameLine(0, 2);
    }
    float mute_w = group == 4 ? inner_w : (inner_w - 2.0f) * 0.66f;
    if (draw_pill_button("MUTE##mute", muted, rgba(231, 76, 60), v2(mute_w, 20), "Mute: Silencia imediatamente este canal (Atalho: tecla M)")) {
        state.set_channel_muted(sel, !muted);
    }

    float fader_db = is_master ? state.channel_fader_db(sel) : state.effective_fader_db(sel);
    float max_db = is_master ? 10.0f : state.effective_fader_max_db(sel);
    ImU32 accent = strip_color;
    if (!is_master && state.sends_on_fader.kind == SendsOnFaderKind::Aux) accent = rgba(26, 218, 176);
    else if (!is_master && state.sends_on_fader.kind == SendsOnFaderKind::Fx) accent = rgba(245, 60, 130);

    if (group == 4 && !is_master) {
        bool spilled = state.dca_spill && *state.dca_spill == ch;
        at(16.0f);
        if (draw_pill_button(spilled ? "SPILL ON##sp" : "SPILL##sp", spilled, rgba(241, 196, 15), v2(inner_w, 16),
                             "DCA Spill: Exibe na tela apenas os canais que fazem parte deste DCA")) {
            if (spilled) state.dca_spill.reset();
            else state.dca_spill = ch;
        }
    }
    if (state.channel_clip_hold[flat_id]) {
        at(15.0f);
        if (draw_pill_button("CLIP!##clip", true, rgba(220, 38, 38), v2(inner_w, 15),
                             "Pico acima de 0 dBFS detectado! Clique para limpar o alerta de CLIP")) {
            state.channel_clip_hold[flat_id] = false;
        }
    }
    {
        std::string ft = format_fader_db(fader_db);
        float tsz = fs(10.0f);
        add_text_aligned(dl, v2(ra.x + strip_w * 0.5f, y), 0.5f, 0.0f, ft.c_str(),
                         text_light ? rgba(215, 228, 245) : rgba(20, 30, 48), tsz);
        y += tsz + 3.0f;
    }
    float remaining = std::max(scribble_top - y - 2.0f, 36.0f);
    ImGui::SetCursorScreenPos(v2(x0, y));
    if (draw_console_fader_and_meter("##fader", fader_db, max_db, state.channel_meters_db[flat_id], accent, inner_w, remaining)) {
        if (is_master) state.set_channel_fader_db(sel, fader_db);
        else state.set_effective_fader_db(sel, fader_db);
        state.selected_channel = sel;
    }
    ImGui::PopClipRect();

    // Scribble strip
    ImVec2 sa = v2(ra.x + 3.0f, scribble_top), sb = v2(rb.x - 3.0f, rb.y - 3.0f);
    dl->AddRectFilled(sa, sb, with_alpha(strip_color, dark ? 45 : 70), 3.0f);
    dl->AddRect(sa, sb, strip_color, 3.0f);
    std::string bottom = badge;
    if (auto lnk = state.channel_link_badge(sel)) {
        if (*lnk == "LNK") bottom = std::string("\xEF\x83\x81 ") + badge;
        else bottom = std::string("\xEF\x83\x81") + badge + " " + *lnk;
    }
    dl->PushClipRect(v2(sa.x + 2, sa.y + 2), v2(sb.x - 2, sb.y - 2), true);
    add_text_aligned(dl, v2((sa.x + sb.x) * 0.5f, (sa.y + sb.y) * 0.5f), 0.5f, 0.5f, bottom.c_str(),
                     text_light ? rgba(255, 255, 255) : rgba(15, 22, 34), fs(bottom.size() > 10 ? 9.0f : 10.0f));
    dl->PopClipRect();
    ImGui::SetCursorScreenPos(sa);
    bool sc_clicked = ImGui::InvisibleButton("##scribble", v2(sb.x - sa.x, sb.y - sa.y));
    ImGui::SetItemTooltip("Duplo clique para renomear | Botão direito para mudar cor e opções");
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        state.renaming_channel = sel;
        state.rename_buffer = state.channel_name(sel);
        g_rename_focus_pending = true;
    } else if (sc_clicked) {
        if (io.KeyCtrl) state.ctrl_link_channel(sel);
        else state.selected_channel = sel;
    }
    if (ImGui::BeginPopupContextItem("ctx_scr")) {
        channel_context_menu_body(state, sel);
        ImGui::EndPopup();
    }

    // Click on empty strip background selects channel
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(ra, rb) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) {
        if (io.KeyCtrl) state.ctrl_link_channel(sel);
        else state.selected_channel = sel;
    }

    // Reserve the strip footprint in layout
    ImGui::SetCursorScreenPos(ra);
    ImGui::Dummy(v2(strip_w, strip_height));
    ImGui::PopID();
}

} // namespace axios24::ui
