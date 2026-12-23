/* Copyright (c) 2021 M.A.X. Port Team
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

#include "button.hpp"

#include <algorithm>
#include <vector>

#include "custom_assets.hpp"
#include "enums.hpp"
#include "resource_manager.hpp"
#include "sound_manager.hpp"
#include "svga.h"
#include "text.hpp"
#include "window_manager.hpp"

void Button_PFunc(ButtonID bid, Button* b) {
    if (!b->rest_state) {
        b->rest_state = 1;

        if (b->sfx != INVALID_ID) {
            b->PlaySound();
        }
    }

    if (b->p_func) {
        b->p_func(bid, b->p_value);
    }
}

void Button_RFunc(ButtonID bid, Button* b) {
    b->rest_state = 0;

    if (b->r_func) {
        b->r_func(bid, b->r_value);
    }
}

Button::Button(int32_t ulx, int32_t uly, int32_t width, int32_t height)
    : bid(0),
      ulx(ulx),
      uly(uly),
      width(width),
      height(height),
      up(nullptr),
      down(nullptr),
      up_disabled(nullptr),
      down_disabled(nullptr),
      up_id(INVALID_ID),
      down_id(INVALID_ID),
      up_disabled_id(INVALID_ID),
      down_disabled_id(INVALID_ID),
      overlay_id(INVALID_ID),
      overlay_ulx(0),
      overlay_uly(0),
      p_value(-1),
      r_value(-1),
      flags(0),
      enable(true),
      p_func(nullptr),
      r_func(nullptr),
      wid(0),
      sfx(INVALID_ID),
      rest_state(false) {}

Button::Button(ResourceID up, ResourceID down, int32_t ulx, int32_t uly)
    : bid(0),
      up_disabled(nullptr),
      down_disabled(nullptr),
      up_id(up),
      down_id(down),
      up_disabled_id(INVALID_ID),
      down_disabled_id(INVALID_ID),
      overlay_id(INVALID_ID),
      overlay_ulx(0),
      overlay_uly(0),
      p_value(-1),
      r_value(-1),
      flags(0),
      enable(true),
      p_func(nullptr),
      r_func(nullptr),
      wid(0),
      sfx(INVALID_ID),
      rest_state(false) {
    this->up = new (std::nothrow) Image(up, ulx, uly);
    this->ulx = this->up->GetULX();
    this->uly = this->up->GetULY();
    this->width = this->up->GetWidth();
    this->height = this->up->GetHeight();
    this->down = new (std::nothrow) Image(down, this->ulx, this->uly);
}

Button::~Button() {
    if (bid) {
        if (wid) {
            if (GNW_win_init_flag) {
                Image image = Image(ulx, uly, width, height);

                WindowInfo window;

                window.id = wid;
                window.buffer = win_get_buf(wid);
                window.width = win_width(wid);

                image.Copy(&window);
                win_delete_button(bid);
                image.Write(&window);
            }

        } else {
            win_delete_button(bid);
        }
    }

    delete up;
    delete down;
    delete up_disabled;
    delete down_disabled;
}

void Button::Allocate() {
    if (up) {
        up->Allocate();
    }

    if (down) {
        down->Allocate();
    }

    if (up_disabled) {
        up_disabled->Allocate();
    }

    if (down_disabled) {
        down_disabled->Allocate();
    }
}

Rect Button::GetBounds() const { return {ulx, uly, width + ulx, height + uly}; }

uint8_t* Button::GetUpData() const {
    uint8_t* buffer;

    if (up) {
        buffer = up->GetData();
    } else {
        buffer = nullptr;
    }

    return buffer;
}

void Button::SetCustomTextureNames(const char* up_png, const char* down_png) {
    custom_up_png = up_png ? up_png : "";
    custom_down_png = down_png ? down_png : "";
}

void Button::SetDownCaptionOffset(int16_t dx, int16_t dy) {
    down_caption_offset_x = dx;
    down_caption_offset_y = dy;
}

void Button::ReplaceUpDownBuffers(const uint8_t* up_px, const uint8_t* down_px) {
    if (up_px && width > 0 && height > 0) {
        delete up;
        up = new (std::nothrow) Image(static_cast<int16_t>(ulx), static_cast<int16_t>(uly),
                                      static_cast<int16_t>(width), static_cast<int16_t>(height));
        if (up && up->GetData()) {
            std::memcpy(up->GetData(), up_px, static_cast<size_t>(width) * static_cast<size_t>(height));
        }
    }
    if (down_px && width > 0 && height > 0) {
        delete down;
        down = new (std::nothrow) Image(static_cast<int16_t>(ulx), static_cast<int16_t>(uly),
                                        static_cast<int16_t>(width), static_cast<int16_t>(height));
        if (down && down->GetData()) {
            std::memcpy(down->GetData(), down_px, static_cast<size_t>(width) * static_cast<size_t>(height));
        }
    }
}

uint8_t* Button::GetDownData() const {
    uint8_t* buffer;

    if (down) {
        buffer = down->GetData();
    } else {
        buffer = nullptr;
    }

    return buffer;
}

uint8_t* Button::GetUpDisabledData() const {
    uint8_t* buffer;

    if (up_disabled) {
        buffer = up_disabled->GetData();
    } else {
        buffer = GetUpData();
    }

    return buffer;
}

uint8_t* Button::GetDownDisabledData() const {
    uint8_t* buffer;

    if (down_disabled) {
        buffer = down_disabled->GetData();
    } else {
        buffer = GetDownData();
    }

    return buffer;
}

static void BlendButtonImage(Image* dst, const Image& src, ResourceID id) {
    if (id != INVALID_ID) {
        SDL_Surface* rgba = CustomAssets_GetRgbaSurface(id);
        if (rgba && rgba->w > 0 && rgba->h > 0) {
            const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(rgba->format);
            if (details) {
                const int32_t dst_w = dst->GetWidth();
                const int32_t dst_h = dst->GetHeight();
                const int32_t src_w = src.GetWidth();
                const int32_t min_w = std::min<int32_t>(dst_w, src_w);
                const int32_t min_h = std::min<int32_t>(dst_h, src.GetHeight());
                uint8_t* dst_data = dst->GetData();
                const uint8_t* src_data = src.GetData();

                for (int32_t y = 0; y < min_h; ++y) {
                    const int32_t sy = std::min<int32_t>(rgba->h - 1, (y * rgba->h) / std::max<int32_t>(1, dst_h));
                    const auto* rgba_row = reinterpret_cast<const uint32_t*>(
                        static_cast<const uint8_t*>(rgba->pixels) + sy * rgba->pitch);
                    for (int32_t x = 0; x < min_w; ++x) {
                        const int32_t sx = std::min<int32_t>(rgba->w - 1, (x * rgba->w) / std::max<int32_t>(1, dst_w));
                        uint8_t r = 0, g = 0, b = 0, a = 255;
                        SDL_GetRGBA(rgba_row[sx], details, nullptr, &r, &g, &b, &a);
                        if (a >= 128) {
                            dst_data[y * dst_w + x] = src_data[y * src_w + x];
                        }
                    }
                }
                return;
            }
        }
    }
    dst->Blend(src);
}

void Button::Copy(WinID wid) {
    Image image = Image(ulx, uly, width, height);

    WindowInfo window;

    window.id = wid;
    window.buffer = win_get_buf(wid);
    window.width = win_width(wid);

    image.Copy(&window);

    if (up) {
        Image* up_image = new (std::nothrow) Image(ulx, uly, width, height);
        up_image->Copy(image);
        BlendButtonImage(up_image, *up, up_id);
        delete up;
        up = up_image;
    }

    if (down) {
        Image* down_image = new (std::nothrow) Image(ulx, uly, width, height);
        down_image->Copy(image);
        BlendButtonImage(down_image, *down, down_id);
        delete down;
        down = down_image;
    }

    if (up_disabled) {
        Image* up_disabled_image = new (std::nothrow) Image(ulx, uly, width, height);
        up_disabled_image->Copy(image);
        BlendButtonImage(up_disabled_image, *up_disabled, up_disabled_id);
        delete up_disabled;
        up_disabled = up_disabled_image;
    }

    if (down_disabled) {
        Image* down_disabled_image = new (std::nothrow) Image(ulx, uly, width, height);
        down_disabled_image->Copy(image);
        BlendButtonImage(down_disabled_image, *down_disabled, down_disabled_id);
        delete down_disabled;
        down_disabled = down_disabled_image;
    }
}

void Button::Copy(ResourceID id, int32_t ulx, int32_t uly) {
    WindowInfo window;

    overlay_id = id;
    overlay_ulx = ulx;
    overlay_uly = uly;

    Allocate();

    window.width = width;
    window.window.ulx = 0;
    window.window.uly = 0;
    window.window.lrx = width;
    window.window.lry = height;

    window.buffer = up->GetData();
    WindowManager_LoadSimpleImage(id, ulx, uly, 1, &window);

    window.buffer = down->GetData();
    WindowManager_LoadSimpleImage(id, ulx, uly + 1, 1, &window);
}

void Button::CopyBackground(WindowInfo* w) {
    Allocate();
    if (up) {
        up->Copy(w);
    }
    if (down && up) {
        down->Copy(*up);
    }
}

void Button::CopyDisabled(WindowInfo* w) {
    delete up_disabled;
    delete down_disabled;

    up_disabled = new (std::nothrow) Image(ulx, uly, width, height);
    down_disabled = new (std::nothrow) Image(ulx, uly, width, height);

    up_disabled->Copy(w);
    down_disabled->Copy(*up_disabled);
}

void Button::CopyUp(ResourceID id) {
    delete up;
    up = new (std::nothrow) Image(id, ulx, uly);
}

SDL_Texture* Button::CreateHiresCaptionTexture(WinID target_wid, bool use_down_color,
                                               const FontColor* override_color) const {
    if (captions.empty() || !Text_UseNativeFonts() || width <= 0 || height <= 0) {
        return nullptr;
    }
    const bool zoomed = Svga_IsZoomedWindow(target_wid);
    const double win_scale = WindowManager_GetScale();
    if (!((zoomed && win_scale > 1.05) || (!zoomed && Svga_HasTrueColorLayer(target_wid)))) {
        return nullptr;
    }
    const double surf_scale = zoomed ? win_scale : 1.0;
    const double text_scale = win_scale;
    const int32_t hi_w = std::max<int32_t>(1, static_cast<int32_t>(width * surf_scale + 0.5));
    const int32_t hi_h = std::max<int32_t>(1, static_cast<int32_t>(height * surf_scale + 0.5));
    SDL_Surface* surf = SDL_CreateSurface(hi_w, hi_h, SDL_PIXELFORMAT_RGBA32);
    if (!surf) {
        return nullptr;
    }
    SDL_ClearSurface(surf, 0.0f, 0.0f, 0.0f, 0.0f);
    const int32_t prev_font = Text_GetFont();
    bool all_ok = true;
    for (const auto& cap : captions) {
        Text_SetFont(cap.font);
        const int32_t font_h = Text_GetHeight();
        const double inv_scale = zoomed ? 1.0 : (1.0 / std::max(0.1, text_scale));
        const int32_t press_dx = use_down_color ? (zoomed ? static_cast<int32_t>(down_caption_offset_x * text_scale)
                                                          : down_caption_offset_x)
                                                : 0;
        const int32_t press_dy = use_down_color ? (zoomed ? static_cast<int32_t>(down_caption_offset_y * text_scale)
                                                          : down_caption_offset_y)
                                                : 0;
        const int32_t cap_ulx = static_cast<int32_t>(cap.rect.ulx * inv_scale + 0.5) + press_dx;
        const int32_t cap_w = static_cast<int32_t>((cap.rect.lrx - cap.rect.ulx) * inv_scale + 0.5);
        const int32_t raw_uly = ((cap.rect.lry - cap.rect.uly - font_h) / 2) + cap.rect.uly;
        const int32_t uly_cap = (zoomed ? raw_uly : (static_cast<int32_t>(raw_uly * inv_scale + 0.5) + 2)) + press_dy;
        const FontColor& fc = override_color ? *override_color : (use_down_color ? cap.color_down : cap.color_up);
        if (!Text_BlitNativeLineToSurface(surf, cap.font, cap.text.c_str(), static_cast<float>(text_scale), cap_ulx,
                                          uly_cap, cap_w, true, fc, true)) {
            all_ok = false;
            break;
        }
    }
    Text_SetFont(prev_font);
    SDL_Texture* tex = all_ok ? Svga_CreateRgbaTextureFromSurface(surf) : nullptr;
    SDL_DestroySurface(surf);
    return tex;
}

void Button::CopyDown(ResourceID id) {
    down_id = id;
    delete down;
    down = new (std::nothrow) Image(id, ulx, uly);
    if (bid > 0 && Svga_HasButtonOverlay(bid)) {
        const ResourceID endt_last = static_cast<ResourceID>(R_ENDT_D + 3);
        SDL_Texture* tex = CustomAssets_GetTexture(id);
        bool owned = false;
        if (!tex && id >= R_ENDT_D && id <= endt_last) {
            tex = CustomAssets_GetTexture(static_cast<ResourceID>(ENDTRN_U + 1));
        }
        if (!tex && down && down->GetData() && down->GetWidth() > 0 && down->GetHeight() > 0) {
            tex = Svga_CreateIndexedSpriteTexture(down->GetData(), down->GetWidth(), down->GetHeight(), 0);
            owned = (tex != nullptr);
        }
        if (tex) {
            Svga_SetButtonOverlayDownTexture(bid, tex, owned);
        }
        if (id >= R_ENDT_D && id <= endt_last && !captions.empty() && Text_UseNativeFonts()) {
            const int32_t team = id - R_ENDT_D;
            const uint8_t team_color = (team == 3) ? 0xFF : static_cast<uint8_t>(team + 1);
            const FontColor fc(team_color, team_color, 0x3F);
            SDL_Texture* cap_tex = CreateHiresCaptionTexture(wid, true, &fc);
            if (cap_tex) {
                Svga_SetButtonOverlayDownCaptionTexture(bid, cap_tex);
            }
        }
    }
}

void Button::CopyUpDisabled(ResourceID id) {
    up_disabled_id = id;
    delete up_disabled;
    up_disabled = new (std::nothrow) Image(id, ulx, uly);
    SyncOverlayDisabledTextures();
}

void Button::CopyDownDisabled(ResourceID id) {
    down_disabled_id = id;
    delete down_disabled;
    down_disabled = new (std::nothrow) Image(id, ulx, uly);
    SyncOverlayDisabledTextures();
}

void Button::CopyUp(uint8_t* buffer) {
    delete up;
    up = new (std::nothrow) Image(ulx, uly, width, height);
    buf_to_buf(buffer, width, height, width, up->GetData(), width);
}

void Button::CopyDown(uint8_t* buffer) {
    delete down;
    down = new (std::nothrow) Image(ulx, uly, width, height);
    buf_to_buf(buffer, width, height, width, down->GetData(), width);
}

void Button::CopyUpDisabled(uint8_t* buffer) {
    delete up_disabled;
    up_disabled = new (std::nothrow) Image(ulx, uly, width, height);
    buf_to_buf(buffer, width, height, width, up_disabled->GetData(), width);
}

void Button::CopyDownDisabled(uint8_t* buffer) {
    delete down_disabled;
    down_disabled = new (std::nothrow) Image(ulx, uly, width, height);
    buf_to_buf(buffer, width, height, width, down_disabled->GetData(), width);
}

void Button::SetPFunc(ButtonFunc p_func, intptr_t p_value) {
    this->p_func = p_func;
    this->p_value = p_value;
}

void Button::SetRFunc(ButtonFunc r_func, intptr_t r_value) {
    this->r_func = r_func;
    this->r_value = r_value;
}

static SDL_Texture* ResolveOverlayTexture(ResourceID id, bool& out_owned) {
    out_owned = false;
    if (id == INVALID_ID) {
        return nullptr;
    }
    SDL_Texture* tex = CustomAssets_GetTexture(id);
    if (tex) {
        return tex;
    }
    auto* spr = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(id));
    if (spr && spr->width > 0 && spr->height > 0) {
        tex = Svga_CreateIndexedSpriteTexture(&spr->transparent_color, spr->width, spr->height,
                                              spr->transparent_color);
        out_owned = (tex != nullptr);
    }
    return tex;
}

void Button::SyncOverlayDisabledTextures() {
    if (bid <= 0 || wid <= 0 || !Svga_HasButtonOverlay(bid)) {
        return;
    }

    bool dis_up_owned = false;
    bool dis_down_owned = false;
    SDL_Texture* dis_up_tex = ResolveOverlayTexture(up_disabled_id, dis_up_owned);
    SDL_Texture* dis_down_tex = ResolveOverlayTexture(down_disabled_id, dis_down_owned);

    if (up_disabled || down_disabled) {
        WindowInfo bg_win = {};
        bg_win.id = wid;
        bg_win.buffer = win_get_buf(wid);
        bg_win.width = win_width(wid);
        if (bg_win.buffer && bg_win.width > 0) {
            CopyDisabled(&bg_win);
        }
    }

    if (dis_up_tex || dis_down_tex) {
        Svga_SetButtonOverlayDisabledTextures(bid, dis_up_tex, dis_up_owned, dis_down_tex, dis_down_owned);
    }
    if (!enable) {
        win_register_button_image(bid, GetUpDisabledData(), GetDownDisabledData(), nullptr, true);
        Svga_SetButtonOverlayDisabled(bid, true);
    }
}

void Button::RegisterButton(WinID wid) {
    uint8_t* up_data;
    uint8_t* down_data;
    uint32_t flags;
    intptr_t r_value;
    intptr_t p_value;

    if (down && ((down->GetWidth() != width) || (down->GetHeight() != height))) {
        Image* image;
        WindowInfo w;

        w.id = wid;
        w.buffer = win_get_buf(wid);
        w.width = win_width(wid);

        image = new (std::nothrow) Image(ulx, uly, width, height);
        image->Copy(&w);
        image->Copy(*down);
        delete down;
        down = image;
    }

    SDL_Texture* up_tex = nullptr;
    SDL_Texture* down_tex = nullptr;
    Rect win_rect = {0, 0, 0, 0};
    win_get_rect(wid, &win_rect);
    if (up_id != INVALID_ID && down_id != INVALID_ID &&
        (up_id == ENDTRN_U || Svga_IsButtonOverlayAllowed(wid, win_rect.ulx + ulx, win_rect.uly + uly, width, height))) {
        up_tex = !custom_up_png.empty() ? CustomAssets_GetNamedTexture("ui_simple", custom_up_png.c_str())
                                        : CustomAssets_GetTexture(up_id);
        down_tex = !custom_down_png.empty() ? CustomAssets_GetNamedTexture("ui_simple", custom_down_png.c_str())
                                            : CustomAssets_GetTexture(down_id);
    }
    const bool use_true_color_overlay = (up_tex != nullptr && up != nullptr && down != nullptr);
    bool use_hires_caption = false;
    SDL_Texture* hires_cap_up_tex = nullptr;
    SDL_Texture* hires_cap_down_tex = nullptr;

    if (use_true_color_overlay) {
        WindowInfo bg_win = {};
        bg_win.id = wid;
        bg_win.buffer = win_get_buf(wid);
        bg_win.width = win_width(wid);

        if (bg_win.buffer && bg_win.width > 0) {
            CopyBackground(&bg_win);
            if (up_disabled || down_disabled) {
                CopyDisabled(&bg_win);
            }

            if (!captions.empty() && Text_UseNativeFonts()) {
                hires_cap_up_tex = CreateHiresCaptionTexture(wid, false);
                hires_cap_down_tex = CreateHiresCaptionTexture(wid, true);
                if (hires_cap_up_tex && hires_cap_down_tex) {
                    use_hires_caption = true;
                } else {
                    if (hires_cap_up_tex) {
                        SDL_DestroyTexture(hires_cap_up_tex);
                        hires_cap_up_tex = nullptr;
                    }
                    if (hires_cap_down_tex) {
                        SDL_DestroyTexture(hires_cap_down_tex);
                        hires_cap_down_tex = nullptr;
                    }
                }

                if (!use_hires_caption) {
                    const int32_t prev_font = Text_GetFont();
                    for (const auto& cap : captions) {
                        Text_SetFont(cap.font);
                        const int32_t cap_w = cap.rect.lrx - cap.rect.ulx;
                        const int32_t cap_h = cap.rect.lry - cap.rect.uly;
                        const int32_t uly_cap = ((cap_h - Text_GetHeight()) / 2) + cap.rect.uly;

                        WindowInfo w_cap = {};
                        w_cap.buffer = up->GetData();
                        w_cap.width = up->GetWidth();
                        Text_TextLine(&w_cap, cap.text.c_str(), cap.rect.ulx, uly_cap, cap_w, true, cap.color_up);

                        w_cap.buffer = down->GetData();
                        w_cap.width = down->GetWidth();
                        Text_TextLine(&w_cap, cap.text.c_str(), cap.rect.ulx, uly_cap, cap_w, true, cap.color_down);

                        if (up_disabled) {
                            w_cap.buffer = up_disabled->GetData();
                            w_cap.width = up_disabled->GetWidth();
                            Text_TextLine(&w_cap, cap.text.c_str(), cap.rect.ulx, uly_cap, cap_w, true,
                                          cap.color_up_disabled);
                        }
                        if (down_disabled) {
                            w_cap.buffer = down_disabled->GetData();
                            w_cap.width = down_disabled->GetWidth();
                            Text_TextLine(&w_cap, cap.text.c_str(), cap.rect.ulx, uly_cap, cap_w, true,
                                          cap.color_down_disabled);
                        }
                    }
                    Text_SetFont(prev_font);
                }
            }
        }
    }

    flags = this->flags;

    if (enable) {
        up_data = GetUpData();
        down_data = GetDownData();
    } else {
        up_data = GetUpDisabledData();
        down_data = GetDownDisabledData();
        this->flags |= 8;
    }

    p_value = this->p_value;
    r_value = this->r_value;

    if (this->p_func || this->r_func) {
        p_value = reinterpret_cast<intptr_t>(this);
        r_value = reinterpret_cast<intptr_t>(this);
    }

    bid =
        win_register_button(wid, ulx, uly, width, height, -1, -1, p_value, r_value, up_data, down_data, nullptr, flags);

    if (this->p_func || this->r_func) {
        win_register_button_func(bid, nullptr, nullptr, reinterpret_cast<ButtonFunc>(Button_PFunc),
                                 reinterpret_cast<ButtonFunc>(Button_RFunc));
    }

    this->wid = wid;

    if (use_true_color_overlay && bid > 0) {
        Svga_SetButtonOverlay(bid, wid, up_tex, down_tex, win_rect.ulx + ulx, win_rect.uly + uly, width, height, false);
        SyncOverlayDisabledTextures();
        if (overlay_id != INVALID_ID) {
            auto* icon_img = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(overlay_id));
            if (icon_img && icon_img->width > 0 && icon_img->height > 0) {
                const float ix = static_cast<float>(win_rect.ulx + ulx + overlay_ulx - icon_img->ulx);
                const float iy = static_cast<float>(win_rect.uly + uly + overlay_uly - icon_img->uly);
                const float iw = static_cast<float>(icon_img->width);
                const float ih = static_cast<float>(icon_img->height);
                SDL_Texture* icon_tex = CustomAssets_GetTexture(overlay_id);
                if (icon_tex) {
                    Svga_SetButtonOverlayIcon(bid, icon_tex, false, ix, iy, iw, ih);
                } else {
                    icon_tex = Svga_CreateIndexedSpriteTexture(&icon_img->transparent_color, icon_img->width,
                                                               icon_img->height, icon_img->transparent_color);
                    if (icon_tex) {
                        Svga_SetButtonOverlayIcon(bid, icon_tex, true, ix, iy, iw, ih);
                    }
                }
            }
        }
        if (use_hires_caption) {
            Svga_SetButtonOverlayCaptionTextures(bid, hires_cap_up_tex, hires_cap_down_tex);
        } else if (!captions.empty() && width > 0 && height > 0) {
            std::vector<uint8_t> cap_up_buf(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
            std::vector<uint8_t> cap_down_buf(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
            const int32_t prev_font = Text_GetFont();
            for (const auto& cap : captions) {
                Text_SetFont(cap.font);
                const int32_t cap_w = cap.rect.lrx - cap.rect.ulx;
                const int32_t cap_h = cap.rect.lry - cap.rect.uly;
                const int32_t uly_cap = ((cap_h - Text_GetHeight()) / 2) + cap.rect.uly;

                WindowInfo w_cap = {};
                w_cap.buffer = cap_up_buf.data();
                w_cap.width = width;
                Text_TextLine(&w_cap, cap.text.c_str(), cap.rect.ulx, uly_cap, cap_w, true, cap.color_up);

                w_cap.buffer = cap_down_buf.data();
                w_cap.width = width;
                const double scale = WindowManager_GetScale();
                Text_TextLine(&w_cap, cap.text.c_str(),
                              cap.rect.ulx + static_cast<int32_t>(down_caption_offset_x * scale),
                              uly_cap + static_cast<int32_t>(down_caption_offset_y * scale), cap_w, true,
                              cap.color_down);
            }
            Text_SetFont(prev_font);
            Svga_SetButtonOverlayCaptions(bid, cap_up_buf.data(), cap_down_buf.data(), width, height);
        }
        Rect refresh_rect = {ulx, uly, ulx + width - 1, uly + height - 1};
        win_draw_rect(wid, &refresh_rect);
    }
}

void Button::Enable(bool enable, bool redraw) {
    if (enable) {
        if (!this->enable) {
            if (bid) {
                win_enable_button(bid);
                win_register_button_image(bid, GetUpData(), GetDownData(), nullptr, redraw);
                Svga_SetButtonOverlayDisabled(bid, false);
            }
            this->enable = true;
        }
    } else {
        Disable();
    }
}

void Button::Disable(bool redraw) {
    if (enable) {
        if (bid) {
            win_register_button_image(bid, GetUpDisabledData(), GetDownDisabledData(), nullptr, redraw);
            win_disable_button(bid);
            Svga_SetButtonOverlayDisabled(bid, true);
        }

        enable = false;
    }
}

void Button::SetRestState(bool rest_state) {
    if (bid) {
        win_set_button_rest_state(bid, rest_state, 0);
        Svga_SetButtonOverlayDown(bid, rest_state);

        this->rest_state = rest_state;
    }
}

void Button::PlaySound() const { ResourceManager_GetSoundManager().PlaySfx(sfx); }

void Button::SetSfx(ResourceID id) { sfx = id; }

ButtonID Button::GetId() const { return bid; }

void Button::SetPValue(intptr_t p_value) { this->p_value = p_value; }

void Button::SetRValue(intptr_t r_value) { this->r_value = r_value; }

void Button::SetFlags(uint32_t flags) { this->flags = flags; }

void Button::SetCaption(const char* caption, int16_t x, int16_t y, FontColor color_up, FontColor color_down,
                        FontColor color_up_disabled, FontColor color_down_disabled) {
    Rect bounds = {0, 0, width - x, height - y};

    SetCaption(caption, &bounds, color_up, color_down, color_up_disabled, color_down_disabled);
}

void Button::SetCaption(const char* caption, Rect* r, FontColor color_up, FontColor color_down,
                        FontColor color_up_disabled, FontColor color_down_disabled) {
    WindowInfo window;
    int32_t width;
    int32_t height;
    int32_t uly_caption;

    if (caption && r) {
        captions.push_back({caption, *r, Text_GetFont(), color_up, color_down, color_up_disabled, color_down_disabled});
    }

    Allocate();

    width = r->lrx - r->ulx;
    height = r->lry - r->uly;

    window.buffer = up->GetData();
    window.width = up->GetWidth();
    uly_caption = ((height - Text_GetHeight()) / 2) + r->uly;
    Text_TextLine(&window, caption, r->ulx, uly_caption, width, true, color_up);

    window.buffer = down->GetData();
    Text_TextLine(&window, caption, r->ulx, uly_caption, width, true, color_down);

    if (up_disabled) {
        window.buffer = up_disabled->GetData();
        window.width = up_disabled->GetWidth();
        Text_TextLine(&window, caption, r->ulx, uly_caption, width, true, color_up_disabled);
    }

    if (down_disabled) {
        window.buffer = down_disabled->GetData();
        window.width = down_disabled->GetWidth();
        Text_TextLine(&window, caption, r->ulx, uly_caption, width, true, color_down_disabled);
    }
}
