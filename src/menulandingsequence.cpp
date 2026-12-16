/* Copyright (c) 2022 M.A.X. Port Team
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

#include "menulandingsequence.hpp"

#include <algorithm>

#include "custom_assets.hpp"
#include "game_manager.hpp"
#include "sound_manager.hpp"
#include "svga.h"
#include "window_manager.hpp"

#define PANEL_STEP_COUNT 12
#define PANEL_SLIDE_DURATION_MS 500.0f

namespace {

void UpdateTrueColorPanelOverlays(SDL_Texture* tex_top, WindowInfo* panel_top, SDL_Texture* tex_btm,
                                  WindowInfo* panel_bottom, float visible_fraction, bool above_sdl_texture) {
    const float frac = std::clamp(visible_fraction, 0.0f, 1.0f);
    const float hidden = 1.0f - frac;

    if (tex_top && panel_top) {
        float tex_w = 0.0f;
        float tex_h = 0.0f;
        SDL_GetTextureSize(tex_top, &tex_w, &tex_h);

        const float dst_x = static_cast<float>(panel_top->window.ulx);
        const float dst_y = static_cast<float>(panel_top->window.uly);
        const float dst_w = static_cast<float>(panel_top->window.lrx - panel_top->window.ulx + 1);
        const float dst_h = static_cast<float>(panel_top->window.lry - panel_top->window.uly + 1);

        Svga_SetPanelOverlay(0, tex_top, 0.0f, tex_h * hidden, tex_w, tex_h * frac, dst_x, dst_y, dst_w, dst_h * frac,
                             above_sdl_texture);
    }

    if (tex_btm && panel_bottom) {
        float tex_w = 0.0f;
        float tex_h = 0.0f;
        SDL_GetTextureSize(tex_btm, &tex_w, &tex_h);

        const float dst_x = static_cast<float>(panel_bottom->window.ulx);
        const float dst_y = static_cast<float>(panel_bottom->window.uly);
        const float dst_w = static_cast<float>(panel_bottom->window.lrx - panel_bottom->window.ulx + 1);
        const float dst_h = static_cast<float>(panel_bottom->window.lry - panel_bottom->window.uly + 1);

        Svga_SetPanelOverlay(1, tex_btm, 0.0f, 0.0f, tex_w, tex_h * frac, dst_x, dst_y + dst_h * hidden, dst_w,
                             dst_h * frac, above_sdl_texture);
    }
}

}  // namespace

MenuLandingSequence::MenuLandingSequence()
    : panel_top(WindowManager_GetWindow(WINDOW_INTERFACE_PANEL_TOP)),
      panel_bottom(WindowManager_GetWindow(WINDOW_INTERFACE_PANEL_BOTTOM)),
      image_1(nullptr),
      image_2(nullptr),
      button_1(nullptr),
      button_2(nullptr),
      time_stamp(0),
      step_size(20) {}

MenuLandingSequence::~MenuLandingSequence() { Deinit(); }

void MenuLandingSequence::DeleteButtons() {
    delete button_1;
    button_1 = nullptr;

    delete button_2;
    button_2 = nullptr;
}

void MenuLandingSequence::Deinit() {
    delete image_1;
    image_1 = nullptr;

    delete image_2;
    image_2 = nullptr;

    DeleteButtons();
}

void MenuLandingSequence::Init(bool enable_controls) {
    GameManager_MenuInitButtons(false);
    GameManager_MenuDeinitButtons();

    image_1 = new (std::nothrow) Image(0, 0, panel_top->window.lrx - panel_top->window.ulx + 1,
                                       panel_top->window.lry - panel_top->window.uly + 1);
    image_1->Copy(panel_top);

    image_2 = new (std::nothrow) Image(0, 0, panel_bottom->window.lrx - panel_bottom->window.ulx + 1,
                                       panel_bottom->window.lry - panel_bottom->window.uly + 1);
    image_2->Copy(panel_bottom);

    step_size = image_1->GetHeight() / PANEL_STEP_COUNT;

    SDL_Texture* const tex_top = CustomAssets_GetTexture(PANELTOP);
    SDL_Texture* const tex_btm = CustomAssets_GetTexture(PANELBTM);

    if (tex_top || tex_btm) {
        UpdateTrueColorPanelOverlays(tex_top, panel_top, tex_btm, panel_bottom, 1.0f, false);
    }
    if (!tex_top) {
        WindowManager_LoadSimpleImage(PANELTOP, panel_top->window.ulx, panel_top->window.uly, true);
    }
    if (!tex_btm) {
        WindowManager_LoadSimpleImage(PANELBTM, panel_bottom->window.ulx, panel_bottom->window.uly, true);
    }

    if (enable_controls) {
        double scale = WindowManager_GetScale();

        button_1 = new (std::nothrow) Button(PNLHLP_U, PNLHLP_D, 103 * scale, 252 * scale);
        button_1->SetRValue(GNW_KB_KEY_SHIFT_DIVIDE);
        button_1->SetPValue(GNW_INPUT_PRESS + GNW_KB_KEY_SHIFT_DIVIDE);
        button_1->SetSfx(NHELP0);
        button_1->RegisterButton(panel_bottom->id);
        button_1->Enable();

        Text_SetFont(GNW_TEXT_FONT_5);

        button_2 = new (std::nothrow) Button(PNLCAN_U, PNLCAN_D, 40 * scale, 252 * scale);
        button_2->SetRValue(GNW_KB_KEY_ESCAPE);
        button_2->SetPValue(GNW_INPUT_PRESS + GNW_KB_KEY_ESCAPE);
        button_2->SetSfx(NCANC0);
        button_2->SetCaption(_(773a));
        button_2->RegisterButton(panel_bottom->id);
        button_2->Enable();
    }
}

void MenuLandingSequence::AnimateStep(int32_t offset) {
    WindowManager_LoadSimpleImage(PANELTOP, panel_top->window.ulx, panel_top->window.uly - offset, true);
    WindowManager_LoadSimpleImage(PANELBTM, panel_bottom->window.ulx, panel_bottom->window.uly + offset, true);
    win_draw_rect(panel_top->id, &panel_top->window);
    win_draw_rect(panel_bottom->id, &panel_bottom->window);

    process_bk();

    while ((timer_get() - time_stamp) < TIMER_FPS_TO_MS(24)) {
        SDL_Delay(1);
    }
}

void MenuLandingSequence::OpenPanel() {
    DeleteButtons();
    ResourceManager_GetSoundManager().PlaySfx(IOPEN0);

    SDL_Texture* const tex_top = CustomAssets_GetTexture(PANELTOP);
    SDL_Texture* const tex_btm = CustomAssets_GetTexture(PANELBTM);

    if (tex_top || tex_btm) {
        if (image_1) {
            image_1->Write(panel_top);
            win_draw_rect(panel_top->id, &panel_top->window);
        }
        if (image_2) {
            image_2->Write(panel_bottom);
            win_draw_rect(panel_bottom->id, &panel_bottom->window);
        }

        const uint64_t start_time = timer_get();
        for (;;) {
            const float t = std::min(1.0f, static_cast<float>(timer_elapsed_time(start_time)) / PANEL_SLIDE_DURATION_MS);
            UpdateTrueColorPanelOverlays(tex_top, panel_top, tex_btm, panel_bottom, 1.0f - t, true);
            process_bk();
            if (t >= 1.0f) {
                break;
            }
            SDL_Delay(16);
        }

        Svga_ClearPanelOverlays();
    } else {
        const int32_t max_offset = image_1 ? image_1->GetHeight() : (step_size * PANEL_STEP_COUNT);
        const uint64_t start_time = timer_get();
        for (;;) {
            const float t = std::min(1.0f, static_cast<float>(timer_elapsed_time(start_time)) / PANEL_SLIDE_DURATION_MS);
            time_stamp = timer_get();
            if (image_1) {
                image_1->Write(panel_top);
            }
            if (image_2) {
                image_2->Write(panel_bottom);
            }

            const int32_t offset = static_cast<int32_t>(t * static_cast<float>(max_offset));
            WindowManager_LoadSimpleImage(PANELTOP, panel_top->window.ulx, panel_top->window.uly - offset, true);
            WindowManager_LoadSimpleImage(PANELBTM, panel_bottom->window.ulx, panel_bottom->window.uly + offset, true);
            win_draw_rect(panel_top->id, &panel_top->window);
            win_draw_rect(panel_bottom->id, &panel_bottom->window);
            process_bk();
            if (t >= 1.0f) {
                break;
            }
            SDL_Delay(16);
        }
    }

    if (image_1) {
        image_1->Write(panel_top);
        win_draw_rect(panel_top->id, &panel_top->window);

        delete image_1;
        image_1 = nullptr;
    }

    if (image_2) {
        image_2->Write(panel_bottom);
        win_draw_rect(panel_bottom->id, &panel_bottom->window);

        delete image_2;
        image_2 = nullptr;
    }
}

void MenuLandingSequence::ClosePanel() {
    if (GameManager_DisplayControlsInitialized) {
        GameManager_PlayFlic = false;
        Gamemanager_FlicButton->Disable();

        GameManager_MenuDeinitButtons();

        ResourceManager_GetSoundManager().PlaySfx(ICLOS0);

        SDL_Texture* const tex_top = CustomAssets_GetTexture(PANELTOP);
        SDL_Texture* const tex_btm = CustomAssets_GetTexture(PANELBTM);

        if (tex_top || tex_btm) {
            const uint64_t start_time = timer_get();
            for (;;) {
                const float t =
                    std::min(1.0f, static_cast<float>(timer_elapsed_time(start_time)) / PANEL_SLIDE_DURATION_MS);
                UpdateTrueColorPanelOverlays(tex_top, panel_top, tex_btm, panel_bottom, t, true);
                process_bk();
                if (t >= 1.0f) {
                    break;
                }
                SDL_Delay(16);
            }
        } else {
            const int32_t max_offset = (panel_top->window.lry - panel_top->window.uly + 1);
            const uint64_t start_time = timer_get();
            for (;;) {
                const float t =
                    std::min(1.0f, static_cast<float>(timer_elapsed_time(start_time)) / PANEL_SLIDE_DURATION_MS);
                const int32_t offset = static_cast<int32_t>((1.0f - t) * static_cast<float>(max_offset));
                WindowManager_LoadSimpleImage(PANELTOP, panel_top->window.ulx, panel_top->window.uly - offset, true);
                WindowManager_LoadSimpleImage(PANELBTM, panel_bottom->window.ulx, panel_bottom->window.uly + offset,
                                              true);
                win_draw_rect(panel_top->id, &panel_top->window);
                win_draw_rect(panel_bottom->id, &panel_bottom->window);
                process_bk();
                if (t >= 1.0f) {
                    break;
                }
                SDL_Delay(16);
            }
        }
    }

    Deinit();
}
