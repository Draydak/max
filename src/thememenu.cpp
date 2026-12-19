/* Copyright (c) 2026 M.A.X. Port Team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "thememenu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "cursor.hpp"
#include "custom_assets.hpp"
#include "game_manager.hpp"
#include "language.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "svga.h"
#include "text.hpp"
#include "window_manager.hpp"

namespace {
constexpr int32_t kDone = 1000;
constexpr int32_t kCancel = 1001;
constexpr int32_t kReset = 1002;
constexpr int32_t kToggleNativeFonts = 1010;
constexpr int32_t kCycleProfile = 1011;
constexpr int32_t kCycleScaleMode = 1012;
constexpr int32_t kToggleFog = 1013;
constexpr int32_t kFogMinus = 1014;
constexpr int32_t kFogPlus = 1015;
constexpr int32_t kToggleSidebars = 1016;
constexpr int32_t kFontPrevBase = 1020;    // +0..2
constexpr int32_t kFontNextBase = 1025;    // +0..2
constexpr int32_t kFontMinusBase = 1030;   // +0..2
constexpr int32_t kFontPlusBase = 1040;    // +0..2
constexpr int32_t kFontBoldBase = 1050;    // +0..2

const char* const kScaleModeNames[] = {"Nearest", "Linear", "Pixel Art"};
const char* const kFontKeys[3] = {"native_font_1", "native_font_2", "native_font_5"};
const char* const kFontSizeKeys[3] = {"native_font_1_size", "native_font_2_size", "native_font_5_size"};
const char* const kFontBoldKeys[3] = {"native_font_1_bold", "native_font_2_bold", "native_font_5_bold"};
const int32_t kBaseHeights[3] = {16, 8, 12};
const char* const kFontLabels[3] = {"Font 1 (Menu)", "Font 2 (HUD)", "Font 5 (Body)"};

std::string ShortFontName(const std::string& fname) {
    if (fname.empty()) {
        return "Default";
    }
    std::string s = fname;
    const size_t dot = s.rfind('.');
    if (dot != std::string::npos) {
        s.resize(dot);
    }
    if (s.size() > 16) {
        s.resize(15);
        s.push_back('.');
    }
    return s;
}
}  // namespace

ThemeMenu::ThemeMenu(bool in_game)
    : Window(PREFSPIC, GameManager_GetDialogWindowCenterMode()),
      in_game(in_game),
      exit_menu(false),
      chk_native_fonts(nullptr),
      btn_ui_profile(nullptr),
      btn_scale_mode(nullptr),
      chk_fog(nullptr),
      btn_fog_minus(nullptr),
      btn_fog_plus(nullptr),
      chk_sidebars(nullptr),
      btn_font_prev{nullptr, nullptr, nullptr},
      btn_font_next{nullptr, nullptr, nullptr},
      btn_font_minus{nullptr, nullptr, nullptr},
      btn_font_plus{nullptr, nullptr, nullptr},
      chk_font_bold{nullptr, nullptr, nullptr},
      btn_reset(nullptr),
      btn_cancel(nullptr),
      btn_done(nullptr) {
    Cursor_SetCursor(CURSOR_HAND);
    Text_SetFont(GNW_TEXT_FONT_5);

    Add();
    FillWindowInfo(&window);

    CaptureSnapshot(initial_snapshot);
    profiles = CustomAssets_ListProfiles();
    fonts = Text_ListAvailableNativeFonts();

    auto settings = ResourceManager_GetSettings();

    // Bottom buttons (matching OptionsMenu height y=359)
    const int32_t bot_y = 359;
    btn_reset = new (std::nothrow) Button(PRFCAN_U, PRFCAN_D, 45, bot_y);
    btn_reset->SetCaption("Reset");
    btn_reset->SetRValue(kReset);
    btn_reset->SetPValue(GNW_INPUT_PRESS + kReset);
    btn_reset->SetSfx(MBUTT0);
    btn_reset->RegisterButton(window.id);
    buttons.push_back(btn_reset);

    btn_cancel = new (std::nothrow) Button(PRFCAN_U, PRFCAN_D, 155, bot_y);
    btn_cancel->SetCaption(_(3fda));
    btn_cancel->SetRValue(kCancel);
    btn_cancel->SetPValue(GNW_INPUT_PRESS + kCancel);
    btn_cancel->SetSfx(NCANC0);
    btn_cancel->RegisterButton(window.id);
    buttons.push_back(btn_cancel);

    btn_done = new (std::nothrow) Button(PRFDNE_U, PRFDNE_D, 265, bot_y);
    btn_done->SetCaption(_(6907));
    btn_done->SetRValue(kDone);
    btn_done->SetPValue(GNW_INPUT_PRESS + kDone);
    btn_done->SetSfx(NDONE0);
    btn_done->RegisterButton(window.id);
    buttons.push_back(btn_done);

    // Title
    Text_TextBox(window.buffer, window.width, "Theme Options", 108, 12, 184, 17, COLOR_GREEN, true, true);

    // Left column controls
    const auto* arrow_img = reinterpret_cast<const struct ImageSimpleHeader*>(ResourceManager_LoadResource(XFRLFT_U));
    const int32_t arr_w = arrow_img ? arrow_img->width : 16;
    const int32_t arr_h = arrow_img ? arrow_img->height : 16;
    const int32_t arr_y_off = (20 - arr_h) / 2;

    chk_native_fonts = MakeCheckbox(18, 44, kToggleNativeFonts, settings->GetNumericValue("native_fonts") != 0);
    Text_TextBox(&window, "Native Res Fonts", 42, 42, 150, 20, false, true);

    Text_TextBox(&window, "UI Profile:", 18, 66, 80, 20, false, true);
    DrawSlicedEditBox(102, 66, 126, 20, true);
    if (!in_game) {
        btn_ui_profile = MakeTextCycleButton(102, 66, 126, 20, kCycleProfile);
    }

    Text_TextBox(&window, "Scale Mode:", 18, 90, 80, 20, false, true);
    DrawSlicedEditBox(102, 90, 126, 20, true);
    btn_scale_mode = MakeTextCycleButton(102, 90, 126, 20, kCycleScaleMode);

    chk_fog = MakeCheckbox(18, 114, kToggleFog, settings->GetNumericValue("main_map_fog") != 0);
    Text_TextBox(&window, "Map Fog", 42, 112, 72, 20, false, true);
    btn_fog_minus = MakeArrowButton(XFRLFT_U, XFRLFT_D, 130, 112 + arr_y_off, kFogMinus);
    DrawSlicedEditBox(130 + arr_w + 4, 113, 226 - (130 + arr_w + 4) - arr_w - 4, 18, true);
    btn_fog_plus = MakeArrowButton(XFRRGT_U, XFRRGT_D, 226 - arr_w, 112 + arr_y_off, kFogPlus);

    chk_sidebars = MakeCheckbox(18, 138, kToggleSidebars, settings->GetNumericValue("widescreen_sidebars") != 0);
    Text_TextBox(&window, "Sidebars", 42, 136, 150, 20, false, true);

    draw_line(window.buffer, window.width, 18, 162, 228, 162, 0x3C);

    for (int32_t i = 0; i < 3; ++i) {
        const int32_t by = 170 + i * 58;
        Text_TextBox(&window, kFontLabels[i], 18, by, 92, 18, false, true);
        btn_font_prev[i] = MakeArrowButton(XFRLFT_U, XFRLFT_D, 108, by + (18 - arr_h) / 2, kFontPrevBase + i);
        DrawSlicedEditBox(108 + arr_w + 3, by, 226 - (108 + arr_w + 3) - arr_w - 3, 18, true);
        btn_font_next[i] = MakeArrowButton(XFRRGT_U, XFRRGT_D, 226 - arr_w, by + (18 - arr_h) / 2, kFontNextBase + i);

        Text_TextBox(&window, "Size:", 18, by + 22, 38, 18, false, true);
        btn_font_minus[i] = MakeArrowButton(XFRLFT_U, XFRLFT_D, 58, by + 22 + (18 - arr_h) / 2, kFontMinusBase + i);
        DrawSlicedEditBox(58 + arr_w + 3, by + 22, 36, 18, true);
        btn_font_plus[i] =
            MakeArrowButton(XFRRGT_U, XFRRGT_D, 58 + arr_w + 3 + 36 + 3, by + 22 + (18 - arr_h) / 2, kFontPlusBase + i);

        chk_font_bold[i] =
            MakeCheckbox(148, by + 22, kFontBoldBase + i, settings->GetNumericValue(kFontBoldKeys[i]) != 0);
        Text_TextBox(&window, "Bold", 172, by + 20, 56, 20, false, true);
    }

    // Right column preview box
    const int32_t px = 240;
    const int32_t py = 44;
    const int32_t pw = 144;
    const int32_t ph = 296;
    buf_fill(&window.buffer[px + py * window.width], pw, ph, window.width, 0x00);
    draw_box(window.buffer, window.width, px, py, px + pw - 1, py + ph - 1, 0x3C);
    Text_TextBox(window.buffer, window.width, "LIVE PREVIEW", px, py + 4, pw, 16, COLOR_YELLOW, true, true);
    draw_line(window.buffer, window.width, px + 6, py + 24, px + pw - 7, py + 24, 0x3C);

    RefreshUI();
    win_draw_rect(window.id, &window.window);
}

ThemeMenu::~ThemeMenu() {
    for (Button* b : buttons) {
        delete b;
    }
    buttons.clear();
}

Button* ThemeMenu::MakeCheckbox(int32_t x, int32_t y, int32_t r_val, bool checked) {
    auto* b = new (std::nothrow) Button(UNCHKED, CHECKED, x, y);
    b->SetPValue(r_val);
    b->SetRValue(r_val);
    b->SetSfx(MBUTT0);
    b->SetFlags(0x01);
    b->RegisterButton(window.id);
    b->SetRestState(checked ? 1 : 0);
    buttons.push_back(b);
    return b;
}

Button* ThemeMenu::MakeTextCycleButton(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r_val) {
    auto* b = new (std::nothrow) Button(x, y, w, h);
    b->SetPValue(GNW_INPUT_PRESS + r_val);
    b->SetRValue(r_val);
    b->SetSfx(MBUTT0);
    b->RegisterButton(window.id);
    buttons.push_back(b);
    return b;
}

Button* ThemeMenu::MakeArrowButton(ResourceID up_id, ResourceID down_id, int32_t x, int32_t y, int32_t r_val) {
    auto* b = new (std::nothrow) Button(up_id, down_id, x, y);
    b->SetPValue(GNW_INPUT_PRESS + r_val);
    b->SetRValue(r_val);
    b->SetSfx(MBUTT0);
    b->RegisterButton(window.id);
    buttons.push_back(b);
    return b;
}

void ThemeMenu::DrawSlicedEditBox(int32_t x, int32_t y, int32_t w, int32_t h, bool set_truecolor) {
    if (w <= 0 || h <= 0) {
        return;
    }
    const auto* pref = reinterpret_cast<const struct ImageSimpleHeader*>(ResourceManager_LoadResource(PREFEDIT));
    if (!pref || pref->width < 6 || pref->height <= 0) {
        buf_fill(&window.buffer[x + y * window.width], w, h, window.width, 0x00);
        draw_box(window.buffer, window.width, x, y, x + w - 1, y + h - 1, 0x3C);
        return;
    }

    const uint8_t* src_data = &pref->transparent_color;
    const int32_t sw = pref->width;
    const int32_t sh = pref->height;
    const int32_t cap = std::min<int32_t>(6, std::min<int32_t>(sw / 3, w / 3));
    const int32_t mid_sw = std::max<int32_t>(1, sw - 2 * cap);
    const int32_t mid_dw = std::max<int32_t>(1, w - 2 * cap);

    for (int32_t dy = 0; dy < h; ++dy) {
        const int32_t sy = (dy * sh) / h;
        const uint8_t* srow = &src_data[sy * sw];
        uint8_t* drow = &window.buffer[x + (y + dy) * window.width];
        for (int32_t dx = 0; dx < cap; ++dx) {
            if (srow[dx] != 0) {
                drow[dx] = srow[dx];
            }
        }
        for (int32_t dx = 0; dx < mid_dw; ++dx) {
            const int32_t sx = cap + (dx * mid_sw) / mid_dw;
            if (srow[sx] != 0) {
                drow[cap + dx] = srow[sx];
            }
        }
        for (int32_t dx = 0; dx < cap; ++dx) {
            if (srow[sw - cap + dx] != 0) {
                drow[w - cap + dx] = srow[sw - cap + dx];
            }
        }
    }

    if (set_truecolor && window.id > 0) {
        SDL_Texture* tex = CustomAssets_GetTexture(PREFEDIT);
        if (tex) {
            float tw = 0.0f;
            float th = 0.0f;
            Rect wr = {0, 0, 0, 0};
            if (win_get_rect(window.id, &wr) == 0 && SDL_GetTextureSize(tex, &tw, &th) && tw > 0.0f && th > 0.0f) {
                const float src_cap = tw * (static_cast<float>(cap) / static_cast<float>(sw));
                const int32_t ox = wr.ulx + x;
                const int32_t oy = wr.uly + y;
                Svga_SetTrueColorLayerRegion(window.id, tex, 0.0f, 0.0f, src_cap, th, ox, oy, cap, h, window.buffer,
                                             window.width, window.window.lry - window.window.uly + 1);
                Svga_SetTrueColorLayerRegion(window.id, tex, src_cap, 0.0f, tw - 2.0f * src_cap, th, ox + cap, oy,
                                             mid_dw, h, window.buffer, window.width,
                                             window.window.lry - window.window.uly + 1);
                Svga_SetTrueColorLayerRegion(window.id, tex, tw - src_cap, 0.0f, src_cap, th, ox + w - cap, oy, cap,
                                             h, window.buffer, window.width, window.window.lry - window.window.uly + 1);
            }
        }
    }
}

void ThemeMenu::DrawDynamicLabel(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, int32_t color,
                                 bool center) {
    DrawSlicedEditBox(x, y, w, h, false);
    Svga_ClearTextOverlaysInRect(window.id, static_cast<float>(window.window.ulx + x),
                                 static_cast<float>(window.window.uly + y), static_cast<float>(w),
                                 static_cast<float>(h));
    Text_TextBox(window.buffer, window.width, text, x + 4, y, std::max<int32_t>(1, w - 8), h, color, center, true);
}

void ThemeMenu::CaptureSnapshot(Snapshot& out) const {
    auto s = ResourceManager_GetSettings();
    out.native_fonts = s->GetNumericValue("native_fonts");
    out.ui_profile = CustomAssets_GetProfile();
    out.scale_quality = s->GetNumericValue("scale_quality");
    out.main_map_fog = s->GetNumericValue("main_map_fog");
    out.main_map_fog_alpha = s->GetNumericValue("main_map_fog_alpha");
    out.widescreen_sidebars = s->GetNumericValue("widescreen_sidebars");
    for (int32_t i = 0; i < 3; ++i) {
        out.font_family[i] = s->GetStringValue(kFontKeys[i]);
        out.font_size[i] = s->GetNumericValue(kFontSizeKeys[i]);
        out.font_bold[i] = s->GetNumericValue(kFontBoldKeys[i]);
    }
}

void ThemeMenu::ApplySnapshot(const Snapshot& snap) const {
    auto s = ResourceManager_GetSettings();
    s->SetNumericValue("native_fonts", snap.native_fonts);
    if (!in_game) {
        s->SetStringValue("ui_profile", snap.ui_profile);
        CustomAssets_SetProfile(snap.ui_profile);
    }
    s->SetNumericValue("scale_quality", snap.scale_quality);
    Svga_SetScaleQuality(snap.scale_quality);
    s->SetNumericValue("main_map_fog", snap.main_map_fog);
    Svga_SetMainMapFogEnabled(snap.main_map_fog != 0);
    s->SetNumericValue("main_map_fog_alpha", snap.main_map_fog_alpha);
    Svga_SetMainMapFogAlpha(snap.main_map_fog_alpha);
    s->SetNumericValue("widescreen_sidebars", snap.widescreen_sidebars);
    Svga_SetWidescreenSidebarsEnabled(snap.widescreen_sidebars != 0);
    for (int32_t i = 0; i < 3; ++i) {
        s->SetStringValue(kFontKeys[i], snap.font_family[i]);
        s->SetNumericValue(kFontSizeKeys[i], snap.font_size[i]);
        s->SetNumericValue(kFontBoldKeys[i], snap.font_bold[i]);
    }
    Text_ReloadNativeFonts();
}

void ThemeMenu::ApplyDefaults() {
    Snapshot def;
    def.native_fonts = 1;
    def.ui_profile = initial_snapshot.ui_profile;
    def.scale_quality = 1;
    def.main_map_fog = 1;
    def.main_map_fog_alpha = 110;
    def.widescreen_sidebars = 1;
    def.font_family[0] = "";
    def.font_family[1] = "";
    def.font_family[2] = "";
    def.font_size[0] = 0;
    def.font_size[1] = 0;
    def.font_size[2] = 0;
    def.font_bold[0] = 0;
    def.font_bold[1] = 1;
    def.font_bold[2] = 0;
    ApplySnapshot(def);

    chk_native_fonts->SetRestState(1);
    chk_fog->SetRestState(1);
    chk_sidebars->SetRestState(1);
    for (int32_t i = 0; i < 3; ++i) {
        chk_font_bold[i]->SetRestState(def.font_bold[i]);
    }
}

void ThemeMenu::RefreshUI() {
    auto s = ResourceManager_GetSettings();
    Text_SetFont(GNW_TEXT_FONT_5);

    if (!in_game) {
        const std::string prof = s->GetStringValue("ui_profile");
        DrawDynamicLabel(102, 66, 126, 20, prof.empty() ? "original" : prof.c_str(), 0xA2, true);
    } else {
        DrawDynamicLabel(102, 66, 126, 20, "(In-game locked)", 0x3C, true);
    }

    const int32_t sq = std::clamp<int32_t>(s->GetNumericValue("scale_quality"), 0, 2);
    DrawDynamicLabel(102, 90, 126, 20, kScaleModeNames[sq], 0xA2, true);

    const auto* arrow_img = reinterpret_cast<const struct ImageSimpleHeader*>(ResourceManager_LoadResource(XFRLFT_U));
    const int32_t arr_w = arrow_img ? arrow_img->width : 16;

    const int32_t fog_alpha = std::clamp<int32_t>(s->GetNumericValue("main_map_fog_alpha"), 20, 230);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", fog_alpha);
    DrawDynamicLabel(130 + arr_w + 4, 113, 226 - (130 + arr_w + 4) - arr_w - 4, 18, buf, 0xA2, true);

    for (int32_t i = 0; i < 3; ++i) {
        const int32_t by = 170 + i * 58;
        const std::string fam = ShortFontName(s->GetStringValue(kFontKeys[i]));
        DrawDynamicLabel(108 + arr_w + 3, by, 226 - (108 + arr_w + 3) - arr_w - 3, 18, fam.c_str(), 0xA2, true);

        const int32_t sz = std::clamp<int32_t>(s->GetNumericValue(kFontSizeKeys[i]), -4, 6);
        std::snprintf(buf, sizeof(buf), "%d", kBaseHeights[i] + sz);
        DrawDynamicLabel(58 + arr_w + 3, by + 22, 36, 18, buf, 0xA2, true);
    }

    DrawPreview();
    win_draw_rect(window.id, &window.window);
}

void ThemeMenu::DrawPreview() {
    const int32_t px = 246;
    const int32_t py = 72;
    const int32_t pw = 132;

    // Clear preview text and icon region
    buf_fill(&window.buffer[px + py * window.width], pw, 260, window.width, 0x00);
    Svga_ClearIconOverlaysInRect(window.id, static_cast<float>(window.window.ulx + px),
                                 static_cast<float>(window.window.uly + py), static_cast<float>(pw), 260.0f);
    Svga_ClearTextOverlaysInRect(window.id, static_cast<float>(window.window.ulx + px),
                                 static_cast<float>(window.window.uly + py), static_cast<float>(pw), 260.0f);

    // Sample Title (FONT_1)
    Text_SetFont(GNW_TEXT_FONT_1);
    Text_TextBox(window.buffer, window.width, "Main Menu", px, py, pw, 28, COLOR_GREEN, true, true);

    // Sample Menu Button (FONT_1) & HUD Button (FONT_2) side-by-side
    auto* menu_btn_img = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(PRFDNE_U));
    const int32_t mb_w = menu_btn_img ? menu_btn_img->width : 55;
    const int32_t mb_h = menu_btn_img ? menu_btn_img->height : 24;
    WindowManager_LoadSimpleImage(PRFDNE_U, px + 4, py + 42, 1, &window);
    Text_SetFont(GNW_TEXT_FONT_1);
    Text_TextBox(window.buffer, window.width, "Menu", px + 4, py + 42, mb_w, mb_h, 0xA2, true, true);

    auto* hud_btn_img = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(GRID_OFF));
    const double hud_scale = (in_game && WindowManager_GetScale() > 1.0) ? WindowManager_GetScale() : 1.0;
    const int32_t hb_w =
        std::max<int32_t>(1, static_cast<int32_t>(std::lround((hud_btn_img ? hud_btn_img->width : 44) / hud_scale)));
    const int32_t hb_h =
        std::max<int32_t>(1, static_cast<int32_t>(std::lround((hud_btn_img ? hud_btn_img->height : 14) / hud_scale)));
    const int32_t hb_x = px + pw - hb_w - 4;
    const int32_t hb_y = py + 42 + (mb_h - hb_h) / 2;
    if (hud_scale > 1.05 && hud_btn_img) {
        SDL_Texture* tex = CustomAssets_GetTexture(GRID_OFF);
        Rect wr = {0, 0, 0, 0};
        if (tex && window.id > 0 && win_get_rect(window.id, &wr) == 0) {
            Svga_SetIconOverlay(window.id, tex, static_cast<float>(wr.ulx + hb_x), static_cast<float>(wr.uly + hb_y),
                                static_cast<float>(hb_w), static_cast<float>(hb_h));
        } else {
            cscale(&hud_btn_img->transparent_color, hud_btn_img->width, hud_btn_img->height, hud_btn_img->width,
                   &window.buffer[hb_x + hb_y * window.width], hb_w, hb_h, window.width);
        }
    } else {
        WindowManager_LoadSimpleImage(GRID_OFF, hb_x, hb_y, 1, &window);
    }
    Text_SetFont(GNW_TEXT_FONT_2);
    Text_TextBox(window.buffer, window.width, "HUD", hb_x, hb_y, hb_w, hb_h, 0xA2, true, true);

    // Sample Body & Numbers (FONT_5)
    Text_SetFont(GNW_TEXT_FONT_5);
    Text_TextBox(window.buffer, window.width, "Constructor", px + 4, py + 84, pw - 8, 18, 0xA2, true, true);
    Text_TextBox(window.buffer, window.width, "Cost: 24  16/16", px + 4, py + 106, pw - 8, 18, COLOR_YELLOW, true, true);
    Text_TextBox(window.buffer, window.width, "save1.dta", px + 4, py + 128, pw - 8, 18, COLOR_GREEN, true, true);
    Text_TextBox(window.buffer, window.width, "Rys2026", px + 4, py + 150, pw - 8, 18, COLOR_RED, true, true);
    Text_TextBox(window.buffer, window.width, Text_UseNativeFonts() ? "Native TTF: ON" : "Native TTF: OFF", px + 4,
                 py + 184, pw - 8, 18, 0xA2, true, true);
}

void ThemeMenu::Run() {
    auto s = ResourceManager_GetSettings();
    exit_menu = false;

    while (!exit_menu) {
        const int32_t key = get_input();
        if (key == -1) {
            SDL_Delay(1);
            continue;
        }

        if (key == GNW_KB_KEY_ESCAPE || key == kCancel) {
            ApplySnapshot(initial_snapshot);
            exit_menu = true;
        } else if (key == GNW_KB_KEY_RETURN || key == kDone) {
            (void)s->Save();
            exit_menu = true;
        } else if (key == kReset) {
            ApplyDefaults();
            RefreshUI();
        } else if (key == kToggleNativeFonts) {
            const int32_t val = win_button_down(chk_native_fonts->GetId());
            s->SetNumericValue("native_fonts", val);
            Text_ReloadNativeFonts();
            RefreshUI();
        } else if (key == kCycleProfile && !in_game && !profiles.empty()) {
            const std::string cur = s->GetStringValue("ui_profile");
            auto it = std::find(profiles.begin(), profiles.end(), cur);
            size_t next = (it == profiles.end()) ? 0 : (static_cast<size_t>(std::distance(profiles.begin(), it)) + 1) % profiles.size();
            s->SetStringValue("ui_profile", profiles[next]);
            CustomAssets_SetProfile(profiles[next]);
            Text_ReloadNativeFonts();
            RefreshUI();
        } else if (key == kCycleScaleMode) {
            const int32_t next = (s->GetNumericValue("scale_quality") + 1) % 3;
            s->SetNumericValue("scale_quality", next);
            Svga_SetScaleQuality(next);
            RefreshUI();
        } else if (key == kToggleFog) {
            const int32_t val = win_button_down(chk_fog->GetId());
            s->SetNumericValue("main_map_fog", val);
            Svga_SetMainMapFogEnabled(val != 0);
            RefreshUI();
        } else if (key == kFogMinus || key == kFogPlus) {
            int32_t a = s->GetNumericValue("main_map_fog_alpha") + ((key == kFogPlus) ? 15 : -15);
            a = std::clamp<int32_t>(a, 20, 230);
            s->SetNumericValue("main_map_fog_alpha", a);
            Svga_SetMainMapFogAlpha(a);
            RefreshUI();
        } else if (key == kToggleSidebars) {
            const int32_t val = win_button_down(chk_sidebars->GetId());
            s->SetNumericValue("widescreen_sidebars", val);
            Svga_SetWidescreenSidebarsEnabled(val != 0);
            RefreshUI();
        } else if (((key >= kFontPrevBase && key < kFontPrevBase + 3) ||
                    (key >= kFontNextBase && key < kFontNextBase + 3)) &&
                   !fonts.empty()) {
            const bool next_dir = (key >= kFontNextBase);
            const int32_t idx = key - (next_dir ? kFontNextBase : kFontPrevBase);
            const std::string cur = s->GetStringValue(kFontKeys[idx]);
            auto it = std::find(fonts.begin(), fonts.end(), cur);
            size_t pos = (it == fonts.end()) ? 0 : static_cast<size_t>(std::distance(fonts.begin(), it));
            pos = next_dir ? ((pos + 1) % fonts.size()) : ((pos + fonts.size() - 1) % fonts.size());
            s->SetStringValue(kFontKeys[idx], fonts[pos]);
            Text_ReloadNativeFonts();
            RefreshUI();
        } else if ((key >= kFontMinusBase && key < kFontMinusBase + 3) ||
                   (key >= kFontPlusBase && key < kFontPlusBase + 3)) {
            const bool plus = (key >= kFontPlusBase);
            const int32_t idx = key - (plus ? kFontPlusBase : kFontMinusBase);
            int32_t sz = s->GetNumericValue(kFontSizeKeys[idx]) + (plus ? 1 : -1);
            sz = std::clamp<int32_t>(sz, -4, 6);
            s->SetNumericValue(kFontSizeKeys[idx], sz);
            Text_ReloadNativeFonts();
            RefreshUI();
        } else if (key >= kFontBoldBase && key < kFontBoldBase + 3) {
            const int32_t idx = key - kFontBoldBase;
            const int32_t val = win_button_down(chk_font_bold[idx]->GetId());
            s->SetNumericValue(kFontBoldKeys[idx], val);
            Text_ReloadNativeFonts();
            RefreshUI();
        }
    }
}
