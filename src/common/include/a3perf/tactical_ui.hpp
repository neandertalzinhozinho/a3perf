#pragma once

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace a3perf::ui {

// =============================================================================
// Refined Military Matte-Black & Tactical Amber Palette (v0.9.20)
// =============================================================================
inline constexpr ImVec4 kBgWindow      = ImVec4(0.043f, 0.047f, 0.055f, 1.00f); // #0B0C0E Matte Black
inline constexpr ImVec4 kBgCard        = ImVec4(0.067f, 0.075f, 0.090f, 1.00f); // #111317 Graphite Card
inline constexpr ImVec4 kBgElevated    = ImVec4(0.094f, 0.106f, 0.125f, 1.00f); // #181B20 Elevated Surface
inline constexpr ImVec4 kBorderSubtle  = ImVec4(0.220f, 0.195f, 0.115f, 0.72f); // Warm Muted Brass Border
inline constexpr ImVec4 kBorderActive  = ImVec4(0.898f, 0.702f, 0.141f, 0.88f); // #E5B324 Tactical Amber

inline constexpr ImVec4 kTextPrimary   = ImVec4(0.925f, 0.933f, 0.920f, 1.00f); // Crisp Off-White
inline constexpr ImVec4 kTextMuted     = ImVec4(0.550f, 0.575f, 0.595f, 1.00f); // Cool Tactical Gray

inline constexpr ImVec4 kAmberBright   = ImVec4(0.945f, 0.765f, 0.215f, 1.00f); // #F1C337 Highlight Gold
inline constexpr ImVec4 kAmberMain     = ImVec4(0.898f, 0.702f, 0.141f, 1.00f); // #E5B324 Tactical Amber
inline constexpr ImVec4 kAmberDark     = ImVec4(0.450f, 0.345f, 0.065f, 1.00f); // Deep Military Gold
inline constexpr ImVec4 kAmberTint     = ImVec4(0.180f, 0.145f, 0.055f, 1.00f); // Subtle Gold Tint

inline constexpr ImVec4 kOkGreen       = ImVec4(0.280f, 0.800f, 0.460f, 1.00f); // Subtle Status OK
inline constexpr ImVec4 kWarnOrange    = ImVec4(0.940f, 0.540f, 0.160f, 1.00f); // Warning Orange
inline constexpr ImVec4 kDangerRed     = ImVec4(0.860f, 0.250f, 0.240f, 1.00f); // Danger Red
inline constexpr ImVec4 kDangerDark    = ImVec4(0.380f, 0.110f, 0.110f, 1.00f);

inline ImVec4 lerp_col(const ImVec4& a, const ImVec4& b, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return ImVec4(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
        a.w + (b.w - a.w) * t);
}

inline ImU32 to_u32(const ImVec4& c, float alpha_mul = 1.0f) noexcept {
    ImVec4 tmp = c;
    tmp.w = std::clamp(tmp.w * alpha_mul, 0.0f, 1.0f);
    return ImGui::ColorConvertFloat4ToU32(tmp);
}

inline void apply_military_amber_style(bool is_overlay) {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding    = is_overlay ? 8.0f : 0.0f;
    s.ChildRounding     = 6.0f;
    s.FrameRounding     = 4.0f;
    s.GrabRounding      = 3.0f;
    s.TabRounding       = 4.0f;
    s.PopupRounding     = 5.0f;
    s.WindowBorderSize  = is_overlay ? 1.2f : 0.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.TabBorderSize     = 0.0f;
    s.WindowPadding     = ImVec2(14.0f, 12.0f);
    s.FramePadding      = ImVec2(9.0f, 5.0f);
    s.ItemSpacing       = ImVec2(10.0f, 7.0f);
    s.ScrollbarSize     = 10.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = kTextPrimary;
    c[ImGuiCol_TextDisabled]         = kTextMuted;
    c[ImGuiCol_WindowBg]             = ImVec4(kBgWindow.x, kBgWindow.y, kBgWindow.z, is_overlay ? 0.95f : 1.00f);
    c[ImGuiCol_ChildBg]              = ImVec4(kBgCard.x, kBgCard.y, kBgCard.z, is_overlay ? 0.94f : 1.00f);
    c[ImGuiCol_PopupBg]              = ImVec4(0.055f, 0.060f, 0.072f, 0.98f);
    c[ImGuiCol_Border]               = kBorderSubtle;
    c[ImGuiCol_BorderShadow]         = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    c[ImGuiCol_Separator]            = ImVec4(0.32f, 0.27f, 0.14f, 0.45f);
    c[ImGuiCol_TitleBg]              = ImVec4(0.035f, 0.039f, 0.047f, 1.00f);
    c[ImGuiCol_TitleBgActive]        = ImVec4(0.085f, 0.075f, 0.045f, 1.00f);
    c[ImGuiCol_FrameBg]              = kBgElevated;
    c[ImGuiCol_FrameBgHovered]       = ImVec4(0.145f, 0.135f, 0.105f, 1.00f);
    c[ImGuiCol_FrameBgActive]        = ImVec4(0.220f, 0.180f, 0.080f, 1.00f);
    c[ImGuiCol_Button]               = ImVec4(0.115f, 0.122f, 0.138f, 1.00f);
    c[ImGuiCol_ButtonHovered]        = ImVec4(0.240f, 0.195f, 0.075f, 1.00f);
    c[ImGuiCol_ButtonActive]         = ImVec4(0.720f, 0.555f, 0.110f, 1.00f);
    c[ImGuiCol_Header]               = ImVec4(0.155f, 0.135f, 0.075f, 1.00f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(0.280f, 0.225f, 0.090f, 0.95f);
    c[ImGuiCol_HeaderActive]         = ImVec4(0.680f, 0.525f, 0.105f, 1.00f);
    c[ImGuiCol_CheckMark]            = kAmberBright;
    c[ImGuiCol_SliderGrab]           = kAmberMain;
    c[ImGuiCol_SliderGrabActive]     = kAmberBright;
    c[ImGuiCol_PlotHistogram]        = kAmberMain;
    c[ImGuiCol_Tab]                  = ImVec4(0.075f, 0.082f, 0.096f, 1.00f);
    c[ImGuiCol_TabHovered]           = ImVec4(0.240f, 0.195f, 0.075f, 1.00f);
    c[ImGuiCol_TabSelected]          = ImVec4(0.185f, 0.150f, 0.055f, 1.00f);
    c[ImGuiCol_TabSelectedOverline]  = kAmberBright;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0.04f, 0.045f, 0.05f, 0.60f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.26f, 0.23f, 0.15f, 0.85f);
    c[ImGuiCol_ScrollbarGrabHovered] = kAmberMain;
    c[ImGuiCol_ScrollbarGrabActive]  = kAmberBright;
}

// Smoothly animated military button with left accent rail and soft hover glow
inline bool tactical_button(const char* label, ImVec2 size, bool primary = false, bool danger = false, bool active_state = false) {
    ImGuiID id = ImGui::GetID(label);
    static std::unordered_map<ImGuiID, float> s_hover_t;

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held    = ImGui::IsItemActive();

    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    float& t = s_hover_t[id];
    const float target = held ? 1.0f : (hovered ? 0.75f : (active_state ? 0.55f : 0.0f));
    t += (target - t) * std::min(1.0f, dt * 14.0f);

    const ImVec2 p_max(pos.x + size.x, pos.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = ImGui::GetStyle().Alpha;

    ImVec4 bg_base = primary ? ImVec4(0.185f, 0.148f, 0.052f, 1.0f)
                   : (danger ? ImVec4(0.220f, 0.082f, 0.082f, 1.0f)
                             : ImVec4(0.095f, 0.104f, 0.120f, 1.0f));
    ImVec4 bg_hot  = primary ? ImVec4(0.360f, 0.280f, 0.075f, 1.0f)
                   : (danger ? ImVec4(0.460f, 0.135f, 0.135f, 1.0f)
                             : ImVec4(0.185f, 0.155f, 0.075f, 1.0f));
    ImVec4 accent  = danger ? kDangerRed : kAmberBright;
    ImVec4 brd_base = danger ? ImVec4(0.55f, 0.18f, 0.18f, 0.70f)
                    : (primary || active_state ? ImVec4(0.76f, 0.59f, 0.13f, 0.85f) : kBorderSubtle);

    const ImVec4 bg = lerp_col(bg_base, bg_hot, t);
    const ImVec4 brd = lerp_col(brd_base, accent, t);

    // Subtle vertical gradient fill
    const ImVec4 bg_top = lerp_col(bg, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), 0.03f);
    dl->AddRectFilledMultiColor(pos, p_max,
        to_u32(bg_top, alpha), to_u32(bg_top, alpha),
        to_u32(bg, alpha), to_u32(bg, alpha));

    // Left tactical rail (3px)
    const float rail_w = (primary || active_state || t > 0.08f) ? 3.0f : 2.0f;
    const ImVec4 rail_col = lerp_col(ImVec4(accent.x, accent.y, accent.z, (primary || active_state) ? 0.90f : 0.35f), accent, t);
    dl->AddRectFilled(ImVec2(pos.x + 1.0f, pos.y + 3.0f),
                      ImVec2(pos.x + 1.0f + rail_w, p_max.y - 3.0f),
                      to_u32(rail_col, alpha), 1.5f);

    // Crisp outer border
    dl->AddRect(pos, p_max, to_u32(brd, alpha), 4.0f, 0, 1.0f);

    // Centered label (strip ##id suffix if any)
    const char* end = label;
    while (*end && !(end[0] == '#' && end[1] == '#')) ++end;
    const ImVec2 txt_sz = ImGui::CalcTextSize(label, end);
    const ImVec2 txt_pos(pos.x + (size.x - txt_sz.x) * 0.5f + 2.0f,
                         pos.y + (size.y - txt_sz.y) * 0.5f);
    const ImVec4 txt_col = lerp_col((primary || active_state) ? kAmberBright : kTextPrimary, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), t);
    dl->AddText(txt_pos, to_u32(txt_col, alpha), label, end);

    return clicked;
}

// Smooth horizontal gradient bar for FrameBudget and CPU cores
// severity: 0 = tactical amber, 1 = warn orange, 2 = critical red
inline void tactical_gradient_bar(const char* left_text, const char* right_text, float frac, float height = 18.0f, int severity = 0) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 p_max(pos.x + avail_w, pos.y + height);
    ImGui::Dummy(ImVec2(avail_w, height));

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = ImGui::GetStyle().Alpha;

    // Track background
    dl->AddRectFilled(pos, p_max, to_u32(ImVec4(0.045f, 0.050f, 0.060f, 1.0f), alpha), 3.5f);

    // Gradient fill
    if (frac > 0.005f) {
        const float fill_w = std::max(4.0f, (avail_w - 2.0f) * frac);
        const ImVec2 f_min(pos.x + 1.0f, pos.y + 1.0f);
        const ImVec2 f_max(pos.x + 1.0f + fill_w, p_max.y - 1.0f);

        ImVec4 c_left  = (severity >= 2) ? ImVec4(0.42f, 0.10f, 0.10f, 0.95f)
                       : (severity == 1) ? ImVec4(0.46f, 0.24f, 0.06f, 0.95f)
                                         : ImVec4(0.32f, 0.24f, 0.05f, 0.95f);
        ImVec4 c_right = (severity >= 2) ? kDangerRed
                       : (severity == 1) ? kWarnOrange
                                         : kAmberMain;

        dl->AddRectFilledMultiColor(f_min, f_max,
            to_u32(c_left, alpha), to_u32(c_right, alpha),
            to_u32(c_right, alpha), to_u32(c_left, alpha));

        // 1px top highlight sheen
        dl->AddLine(ImVec2(f_min.x + 1.0f, f_min.y),
                    ImVec2(f_max.x - 1.0f, f_min.y),
                    to_u32(ImVec4(1.0f, 0.95f, 0.80f, 0.22f), alpha), 1.0f);
    }

    // Border
    dl->AddRect(pos, p_max, to_u32(ImVec4(0.24f, 0.21f, 0.13f, 0.65f), alpha), 3.5f, 0, 1.0f);

    // Text left & right
    const float ty = pos.y + (height - ImGui::GetFontSize()) * 0.5f;
    if (left_text && left_text[0]) {
        dl->AddText(ImVec2(pos.x + 7.0f, ty), to_u32(kTextPrimary, alpha), left_text);
    }
    if (right_text && right_text[0]) {
        const ImVec2 rsz = ImGui::CalcTextSize(right_text);
        dl->AddText(ImVec2(p_max.x - rsz.x - 7.0f, ty), to_u32(kTextPrimary, alpha), right_text);
    }
}

// Refined section header with left amber vertical marker
inline void tactical_section_header(const char* title) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = ImGui::GetStyle().Alpha;
    const float h = ImGui::GetFontSize();
    dl->AddRectFilled(ImVec2(pos.x, pos.y + 1.0f),
                      ImVec2(pos.x + 3.0f, pos.y + h - 1.0f),
                      to_u32(kAmberMain, alpha), 1.0f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 9.0f);
    ImGui::TextColored(kTextPrimary, "%s", title);
    ImGui::Separator();
}

// Compact status pill with indicator dot
inline void tactical_pill(const char* label, bool active, bool warn = false) {
    const ImVec2 txt_sz = ImGui::CalcTextSize(label);
    const ImVec2 sz(txt_sz.x + 24.0f, 22.0f);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::Dummy(sz);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float alpha = ImGui::GetStyle().Alpha;
    const ImVec2 p_max(pos.x + sz.x, pos.y + sz.y);

    const ImVec4 dot_col = active ? kAmberBright : (warn ? kWarnOrange : kTextMuted);
    const ImVec4 bg_col  = active ? ImVec4(0.16f, 0.13f, 0.05f, 0.95f) : ImVec4(0.08f, 0.09f, 0.105f, 0.95f);
    const ImVec4 brd_col = active ? ImVec4(0.82f, 0.64f, 0.14f, 0.80f) : ImVec4(0.22f, 0.24f, 0.27f, 0.65f);

    dl->AddRectFilled(pos, p_max, to_u32(bg_col, alpha), 11.0f);
    dl->AddRect(pos, p_max, to_u32(brd_col, alpha), 11.0f, 0, 1.0f);
    dl->AddCircleFilled(ImVec2(pos.x + 10.0f, pos.y + sz.y * 0.5f), 3.2f, to_u32(dot_col, alpha));
    dl->AddText(ImVec2(pos.x + 18.0f, pos.y + (sz.y - txt_sz.y) * 0.5f),
                to_u32(active ? kTextPrimary : kTextMuted, alpha), label);
}

// Smooth fade-in alpha when switching tabs
inline float tactical_tab_fade_alpha(int tab_id) {
    static int s_last_tab = -1;
    static float s_alpha = 1.0f;
    if (s_last_tab != tab_id) {
        s_last_tab = tab_id;
        s_alpha = 0.25f;
    } else {
        const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
        s_alpha = std::min(1.0f, s_alpha + dt * 5.5f);
    }
    return s_alpha;
}

} // namespace a3perf::ui
