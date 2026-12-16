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

#include "scrollbar.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "color.h"
#include "custom_assets.hpp"
#include "resource_manager.hpp"
#include "sound_manager.hpp"
#include "svga.h"

namespace {

void BlitBarRowWithAlpha(uint8_t* dst, const uint8_t* src_idx, int32_t count, int32_t src_x_offset,
                         int32_t src_y, int32_t sprite_w, int32_t sprite_h, SDL_Surface* rgba) {
    if (!rgba || sprite_w <= 0 || sprite_h <= 0) {
        return;
    }

    const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(rgba->format);
    if (!details) {
        return;
    }

    const int32_t ry = std::clamp((src_y * rgba->h) / sprite_h, 0, rgba->h - 1);
    const uint32_t* rgba_row =
        reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(rgba->pixels) + ry * rgba->pitch);
    uint8_t* const palette = Color_GetSystemPalette();

    for (int32_t j = 0; j < count; ++j) {
        const int32_t rx = std::clamp(((src_x_offset + j) * rgba->w) / sprite_w, 0, rgba->w - 1);
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        uint8_t a = 255;
        SDL_GetRGBA(rgba_row[rx], details, nullptr, &r, &g, &b, &a);

        if (a == 0) {
            continue;
        }
        if (a == 255) {
            dst[j] = src_idx[j];
            continue;
        }

        const uint8_t bg_idx = dst[j];
        const uint8_t bg_r = static_cast<uint8_t>(std::min<int32_t>(255, palette[bg_idx * PALETTE_STRIDE + 0] * 4));
        const uint8_t bg_g = static_cast<uint8_t>(std::min<int32_t>(255, palette[bg_idx * PALETTE_STRIDE + 1] * 4));
        const uint8_t bg_b = static_cast<uint8_t>(std::min<int32_t>(255, palette[bg_idx * PALETTE_STRIDE + 2] * 4));

        const uint32_t alpha = a;
        const uint32_t inv_alpha = 255u - alpha;
        const uint8_t out_r = static_cast<uint8_t>((r * alpha + bg_r * inv_alpha) / 255u);
        const uint8_t out_g = static_cast<uint8_t>((g * alpha + bg_g * inv_alpha) / 255u);
        const uint8_t out_b = static_cast<uint8_t>((b * alpha + bg_b * inv_alpha) / 255u);

        dst[j] = Color_MapColor(palette, out_r >> 2, out_g >> 2, out_b >> 2, false);
    }
}

void RegisterGpuBarLayer(uint8_t* buffer, int32_t pitch, int32_t dst_w, int32_t dst_h, ResourceID id, int32_t src_x_px,
                         int32_t src_y_px, int32_t sprite_w, int32_t sprite_h) {
    if (dst_w <= 0 || dst_h <= 0 || sprite_w <= 0 || sprite_h <= 0) {
        return;
    }

    SDL_Texture* gpu_tex = CustomAssets_GetTexture(id);
    if (!gpu_tex) {
        return;
    }

    int32_t win_id = 0;
    int32_t sx = 0;
    int32_t sy = 0;
    if (!Svga_FindWindowAtBuffer(buffer, pitch, &win_id, &sx, &sy) || !Svga_IsZoomedWindow(win_id)) {
        return;
    }

    float tex_w = 0.0f;
    float tex_h = 0.0f;
    SDL_GetTextureSize(gpu_tex, &tex_w, &tex_h);
    if (tex_w <= 0.0f || tex_h <= 0.0f) {
        return;
    }

    std::vector<uint8_t> bg_snapshot(static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h));
    for (int32_t row = 0; row < dst_h; ++row) {
        std::memcpy(&bg_snapshot[static_cast<size_t>(row) * dst_w], &buffer[static_cast<size_t>(row) * pitch],
                    static_cast<size_t>(dst_w));
    }

    const float src_x = (static_cast<float>(src_x_px) * tex_w) / static_cast<float>(sprite_w);
    const float src_y = (static_cast<float>(src_y_px) * tex_h) / static_cast<float>(sprite_h);
    const float src_w = (static_cast<float>(dst_w) * tex_w) / static_cast<float>(sprite_w);
    const float src_h = (static_cast<float>(dst_h) * tex_h) / static_cast<float>(sprite_h);

    Svga_SetTrueColorLayerRegion(win_id, gpu_tex, src_x, src_y, src_w, src_h, sx, sy, dst_w, dst_h,
                                 bg_snapshot.data(), dst_w, dst_h);
}

}  // namespace

EVENTS_REGISTER_EVENT(ScrollbarEvent);

EventScrollbarChange::EventScrollbarChange(Scrollbar* scrollbar, int16_t value) : scrollbar(scrollbar), value(value) {}
uint16_t EventScrollbarChange::GetEventId() const { return EVENTS_GET_EVENT_ID(ScrollbarEvent); }

void LoadHorizontalBar(uint8_t* buffer, int32_t width, int32_t capacity, int32_t height, ResourceID id) {
    struct ImageSimpleHeader* sprite = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(id));
    SDL_Surface* const rgba = CustomAssets_GetRgbaSurface(id);
    uint8_t* sprite_data = &sprite->transparent_color;
    uint8_t* data = &sprite_data[sprite->width - height];
    const uint8_t transparent_color = sprite->transparent_color;
    uint8_t* const dst_origin = buffer;

    for (int32_t i = 0; i < capacity; ++i) {
        if (rgba) {
            BlitBarRowWithAlpha(buffer, data, height, sprite->width - height, i, sprite->width, sprite->height, rgba);
        } else {
            for (int32_t j = 0; j < height; ++j) {
                if (data[j] != transparent_color) {
                    buffer[j] = data[j];
                }
            }
        }

        buffer = &buffer[width];
        data = &data[sprite->width];
    }

    if (rgba) {
        RegisterGpuBarLayer(dst_origin, width, height, capacity, id, sprite->width - height, 0, sprite->width,
                            sprite->height);
    }
}

void LoadHorizontalTape(uint8_t* buffer, int32_t full2, int32_t length, int32_t width, ResourceID id) {
    if (width > 0) {
        struct ImageSimpleHeader* sprite =
            reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(id));
        SDL_Surface* const rgba = CustomAssets_GetRgbaSurface(id);
        uint8_t* sprite_data = &sprite->transparent_color;

        if (rgba) {
            for (int32_t i = 0; i < length; ++i) {
                BlitBarRowWithAlpha(&buffer[i * full2], &sprite_data[i * sprite->width], width, 0, i, sprite->width,
                                    sprite->height, rgba);
            }
            RegisterGpuBarLayer(buffer, full2, width, length, id, 0, 0, sprite->width, sprite->height);
        } else {
            buf_to_buf(sprite_data, width, length, sprite->width, buffer, full2);
        }
    }
}

void LoadVerticalBar(uint8_t* buffer, int32_t width, int32_t capacity, int32_t height, ResourceID id) {
    if (capacity > 0) {
        struct ImageSimpleHeader* sprite =
            reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(id));
        SDL_Surface* const rgba = CustomAssets_GetRgbaSurface(id);
        uint8_t* sprite_data = &sprite->transparent_color;
        const uint8_t transparent_color = sprite->transparent_color;

        buffer = &buffer[(height - sprite->width) / 2];
        uint8_t* const dst_origin = buffer;

        if (capacity > sprite->height) {
            capacity = sprite->height;
        }

        for (int32_t i = 0; i < capacity; ++i) {
            if (rgba) {
                BlitBarRowWithAlpha(buffer, sprite_data, sprite->width, 0, i, sprite->width, sprite->height, rgba);
            } else {
                for (int32_t j = 0; j < sprite->width; ++j) {
                    if (sprite_data[j] != transparent_color) {
                        buffer[j] = sprite_data[j];
                    }
                }
            }

            buffer = &buffer[width];
            sprite_data = &sprite_data[sprite->width];
        }

        if (rgba) {
            RegisterGpuBarLayer(dst_origin, width, sprite->width, capacity, id, 0, 0, sprite->width, sprite->height);
        }
    }
}

void Scrollbar::ProcessValueChange(int16_t value) {
    int16_t old_value;

    old_value = this->value;
    this->value = value;

    if (old_value != value) {
        ResourceManager_GetSoundManager().PlaySfx(KCARG0);
        EventScrollbarChange event(this, old_value);
        RefreshScreen();
        window->EventHandler(&event);
    }
}

Scrollbar::Scrollbar(Window* window, Rect* xfer_slider_bounds, Rect* xfer_amount_bounds, ResourceID id,
                     int32_t key_code_increase, int32_t key_code_decrease, int32_t key_code_click_slider,
                     int16_t scaling_factor, bool vertical)
    : material_bar(id),
      key_code_increase(key_code_increase),
      key_code_decrease(key_code_decrease),
      button_p_value(key_code_click_slider),
      window(window),
      free_capacity(0),
      zero_offset(0),
      value(0),
      scaling_factor(scaling_factor),
      scrollbar_type(vertical) {
    int16_t ulx;
    int16_t uly;
    int16_t width;
    int16_t height;

    if (scaling_factor) {
        ulx = xfer_amount_bounds->ulx;
        uly = xfer_amount_bounds->uly;
        width = xfer_amount_bounds->lrx - xfer_amount_bounds->ulx;
        height = xfer_amount_bounds->lry - xfer_amount_bounds->uly;
        xfer_amount_background = new (std::nothrow) Image(ulx, uly, width, height);
    } else {
        xfer_amount_background = nullptr;
    }

    ulx = xfer_slider_bounds->ulx;
    uly = xfer_slider_bounds->uly;
    width = xfer_slider_bounds->lrx - xfer_slider_bounds->ulx;
    height = xfer_slider_bounds->lry - xfer_slider_bounds->uly;
    xfer_slider = new (std::nothrow) Image(ulx, uly, width, height);

    if (vertical) {
        ulx = xfer_slider_bounds->ulx;
        uly = xfer_slider_bounds->uly - 3;
        width = xfer_slider_bounds->lrx - xfer_slider_bounds->ulx;
        height = xfer_slider_bounds->lry - xfer_slider_bounds->uly + 6;

        button_slider = new (std::nothrow) Button(ulx, uly, width, height);
    } else {
        ulx = xfer_slider_bounds->ulx - 3;
        uly = xfer_slider_bounds->uly;
        width = xfer_slider_bounds->lrx - xfer_slider_bounds->ulx + 6;
        height = xfer_slider_bounds->lry - xfer_slider_bounds->uly;

        button_slider = new (std::nothrow) Button(ulx, uly, width, height);
    }

    button_slider->SetPValue(key_code_click_slider);
}

Scrollbar::~Scrollbar() {
    delete xfer_slider;
    delete xfer_amount_background;
    delete button_slider;
}

void Scrollbar::SetValue(uint16_t value) { this->value = value; }

void Scrollbar::SetZeroOffset(int16_t offset) { zero_offset = offset; }

void Scrollbar::SetFreeCapacity(int16_t free_capacity) { this->free_capacity = free_capacity; }

void Scrollbar::SetMaterialBar(ResourceID id) { material_bar = id; }

int16_t Scrollbar::GetValue() const { return value; }

void Scrollbar::Register() {
    WindowInfo win;

    window->FillWindowInfo(&win);

    if (xfer_amount_background) {
        xfer_amount_background->Copy(&win);
    }

    xfer_slider->Copy(&win);
    button_slider->RegisterButton(win.id);
}

void Scrollbar::RefreshScreen() {
    WindowInfo win;
    int32_t capacity;
    uint8_t* buffer;

    window->FillWindowInfo(&win);

    if (xfer_amount_background) {
        xfer_amount_background->Write(&win);
    }

    xfer_slider->Write(&win);
    {
        Rect wr = {0, 0, 0, 0};
        if (win.id > 0 && win_get_rect(win.id, &wr) == 0) {
            Svga_RemoveTrueColorLayerInRect(win.id, wr.ulx + xfer_slider->GetULX(), wr.uly + xfer_slider->GetULY(),
                                            xfer_slider->GetWidth(), xfer_slider->GetHeight());
        }
    }

    capacity = free_capacity - zero_offset;

    buffer = &win.buffer[xfer_slider->GetULX() + xfer_slider->GetULY() * win.width];

    if (scrollbar_type) {
        if (capacity) {
            capacity = ((value - zero_offset) * xfer_slider->GetHeight()) / capacity;
        }

        buffer = &buffer[win.width * (xfer_slider->GetHeight() - capacity)];
        LoadVerticalBar(buffer, win.width, capacity, xfer_slider->GetWidth(), material_bar);
    } else {
        if (capacity) {
            capacity = ((value - zero_offset) * xfer_slider->GetWidth()) / capacity;
        }

        LoadHorizontalBar(buffer, win.width, xfer_slider->GetHeight(), capacity, material_bar);
    }

    if (scaling_factor) {
        char text[20];
        Rect r;

        sprintf(text, "%i", scaling_factor * value);

        SDL_assert(xfer_amount_background != nullptr);

        buffer = &win.buffer[xfer_amount_background->GetULX() + xfer_amount_background->GetULY() * win.width];

        buffer = &buffer[((xfer_amount_background->GetHeight() - Text_GetHeight()) / 2) * win.width];
        buffer = &buffer[(xfer_amount_background->GetWidth() - Text_GetWidth(text)) / 2];
        Text_Blit(buffer, text, Text_GetWidth(text), win.width, 0xFF);

        r.ulx = xfer_slider->GetULX();
        r.uly = xfer_slider->GetULY();
        r.lrx = xfer_slider->GetULX() + xfer_slider->GetWidth();
        r.lry = xfer_slider->GetULY() + xfer_slider->GetHeight();

        win_draw_rect(win.id, &r);

        if (xfer_amount_background) {
            r.ulx = xfer_amount_background->GetULX();
            r.uly = xfer_amount_background->GetULY();
            r.lrx = xfer_amount_background->GetULX() + xfer_slider->GetWidth();
            r.lry = xfer_amount_background->GetULY() + xfer_slider->GetHeight();

            win_draw_rect(win.id, &r);
        }
    }
}

bool Scrollbar::ProcessKey(int32_t key_code) {
    bool result;

    if (key_code == key_code_increase) {
        if (value < free_capacity) {
            ProcessValueChange(value + 1);
        }

        result = true;

    } else if (key_code == key_code_decrease) {
        if (value > zero_offset) {
            ProcessValueChange(value - 1);
        }

        result = true;

    } else if (key_code == button_p_value) {
        int32_t x;
        int32_t y;
        int32_t capacity;
        int16_t new_value;

        window->GetCursorPosition(x, y);
        capacity = free_capacity - zero_offset;

        if (scrollbar_type) {
            y = xfer_slider->GetULY() + xfer_slider->GetHeight() - y;
            new_value = (xfer_slider->GetHeight() / 2 + capacity * y) / xfer_slider->GetHeight() + zero_offset;
        } else {
            x = x - xfer_slider->GetULX();
            new_value = (xfer_slider->GetWidth() / 2 + capacity * x) / xfer_slider->GetWidth() + zero_offset;
        }

        new_value = std::max(new_value, zero_offset);
        new_value = std::min(new_value, free_capacity);

        ProcessValueChange(new_value);

        result = true;

    } else {
        result = false;
    }

    return result;
}

LimitedScrollbar::LimitedScrollbar(Window* window, Rect* xfer_slider_bounds, Rect* xfer_amount_bounds, ResourceID id,
                                   int32_t key_code_increase, int32_t key_code_decrease, int32_t key_code_click_slider,
                                   int16_t scaling_factor, bool vertical)
    : Scrollbar(window, xfer_slider_bounds, xfer_amount_bounds, id, key_code_increase, key_code_decrease,
                key_code_click_slider, scaling_factor, vertical),
      xfer_give_max(0),
      xfer_take_max(-28672) {}

LimitedScrollbar::~LimitedScrollbar() {}

void LimitedScrollbar::SetXferGiveMax(int16_t limit) { xfer_give_max = limit; }

void LimitedScrollbar::SetXferTakeMax(int16_t limit) { xfer_take_max = limit; }

bool LimitedScrollbar::ProcessKey(int32_t key_code) {
    bool result;

    if (key_code == key_code_increase) {
        if (value >= xfer_give_max) {
            return true;
        }
    }

    if (key_code == key_code_decrease) {
        if (value <= xfer_take_max) {
            return true;
        }
    }

    if (key_code == button_p_value) {
        int32_t x;
        int32_t y;
        int32_t capacity;
        int16_t new_value;

        window->GetCursorPosition(x, y);
        capacity = free_capacity - zero_offset;

        if (scrollbar_type) {
            y = xfer_slider->GetULY() + xfer_slider->GetHeight() - y;
            new_value = (xfer_slider->GetHeight() / 2 + capacity * y) / xfer_slider->GetHeight() + zero_offset;

        } else {
            x -= xfer_slider->GetULX();
            new_value = (xfer_slider->GetWidth() / 2 + capacity * x) / xfer_slider->GetWidth() + zero_offset;
        }

        new_value = std::max(new_value, zero_offset);
        new_value = std::min(new_value, free_capacity);

        if (new_value > xfer_give_max) {
            new_value = xfer_give_max;
        }

        if (new_value < xfer_take_max) {
            new_value = xfer_take_max;
        }

        ProcessValueChange(new_value);
        result = true;

    } else {
        result = Scrollbar::ProcessKey(key_code);
    }

    return result;
}

int16_t EventScrollbarChange::GetValue() const { return value; }

int16_t EventScrollbarChange::GetScrollbarValue() const { return scrollbar->GetValue(); }
