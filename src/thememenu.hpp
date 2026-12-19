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

#ifndef THEMEMENU_HPP
#define THEMEMENU_HPP

#include <string>
#include <vector>

#include "button.hpp"
#include "window.hpp"

class ThemeMenu : public Window {
    struct Snapshot {
        int32_t native_fonts;
        std::string ui_profile;
        int32_t scale_quality;
        int32_t main_map_fog;
        int32_t main_map_fog_alpha;
        int32_t widescreen_sidebars;
        std::string font_family[3];
        int32_t font_size[3];
        int32_t font_bold[3];
    };

    WindowInfo window;
    bool in_game;
    bool exit_menu;
    Snapshot initial_snapshot;
    std::vector<std::string> profiles;
    std::vector<std::string> fonts;
    std::vector<Button*> buttons;

    Button* chk_native_fonts;
    Button* btn_ui_profile;
    Button* btn_scale_mode;
    Button* chk_fog;
    Button* btn_fog_minus;
    Button* btn_fog_plus;
    Button* chk_sidebars;

    Button* btn_font_prev[3];
    Button* btn_font_next[3];
    Button* btn_font_minus[3];
    Button* btn_font_plus[3];
    Button* chk_font_bold[3];

    Button* btn_reset;
    Button* btn_cancel;
    Button* btn_done;

    void CaptureSnapshot(Snapshot& out) const;
    void ApplySnapshot(const Snapshot& snap) const;
    void ApplyDefaults();
    void RefreshUI();
    void DrawPreview();
    Button* MakeTextCycleButton(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r_val);
    Button* MakeArrowButton(ResourceID up_id, ResourceID down_id, int32_t x, int32_t y, int32_t r_val);
    Button* MakeCheckbox(int32_t x, int32_t y, int32_t r_val, bool checked);
    void DrawSlicedEditBox(int32_t x, int32_t y, int32_t w, int32_t h, bool set_truecolor);
    void DrawDynamicLabel(int32_t x, int32_t y, int32_t w, int32_t h, const char* text, int32_t color,
                          bool center = false);

public:
    explicit ThemeMenu(bool in_game);
    ~ThemeMenu();

    void Run();
};

#endif /* THEMEMENU_HPP */
