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

#include "reportstats.hpp"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "cargo.hpp"
#include "game_manager.hpp"
#include "gfx.hpp"
#include "svga.h"
#include "text.hpp"
#include "unit.hpp"
#include "units_manager.hpp"
#include "unitstats.hpp"
#include "window_manager.hpp"

struct InterfaceMeta {
    uint16_t divisor;
    ColorIndex* color_index_table;
    uint16_t brightness;
    ResourceID icon;
    uint8_t* buffer;
    uint16_t width;
    Rect bounds;
    uint16_t ulx;
    uint16_t uly;
    uint16_t frame_index;
};

static void ReportStats_RenderSprite(struct InterfaceMeta* data);
static void ReportStats_DrawIcons(WindowInfo* window, ResourceID icon_normal, ResourceID icon_empty,
                                  int32_t current_value, int32_t base_value);
static void ReportStats_DrawRowEx(const char* text, WinID id, Rect* bounds, int32_t row_id, ResourceID icon_normal,
                                  ResourceID icon_empty, int32_t current_value, int32_t base_value, int32_t factor,
                                  bool drawline);
static void ReportStats_DrawCommonUnit(UnitInfo* unit, WinID id, Rect* bounds);
static void ReportStats_DrawStorageUnit(UnitInfo* unit, WinID id, Rect* bounds);
static void ReportStats_DrawPointsUnit(UnitInfo* unit, WinID id, Rect* bounds);

const ResourceID ReportStats_CargoIcons[] = {
    INVALID_ID, INVALID_ID, SI_RAW,  EI_RAW, SI_FUEL, EI_FUEL, SI_GOLD,
    EI_GOLD,    SI_LAND,    EI_LAND, SI_SEA, EI_SEA,  SI_AIR,  EI_AIR,
};

void ReportStats_RenderSprite(struct InterfaceMeta* data) {
    uint32_t scaling_divisor_factor;
    uint32_t data_size;
    uint32_t map_scaling_factor;
    uint8_t* image_frame;
    int32_t map_window_ulx;
    int32_t map_window_uly;
    int32_t window_width_backup;

    scaling_divisor_factor = 1 << data->divisor;

    Gfx_ResourceBuffer = ResourceManager_GetBuffer(data->icon);

    if (!Gfx_ResourceBuffer) {
        Gfx_ResourceBuffer = ResourceManager_LoadResource(data->icon);

        if (!Gfx_ResourceBuffer) {
            return;
        }

        Gfx_ResourceBuffer = Gfx_RescaleSprite(Gfx_ResourceBuffer, &data_size, 0, scaling_divisor_factor);
        ResourceManager_Realloc(data->icon, Gfx_ResourceBuffer, data_size);
    }

    image_frame =
        &Gfx_ResourceBuffer[reinterpret_cast<uint32_t*>(&Gfx_ResourceBuffer[sizeof(uint16_t)])[data->frame_index]];

    map_scaling_factor = Gfx_MapScalingFactor;
    map_window_ulx = Gfx_MapWindowUlx;
    map_window_uly = Gfx_MapWindowUly;
    Gfx_MapScalingFactor = 0x10000;
    Gfx_MapWindowUlx = 0;
    Gfx_MapWindowUly = 0;
    window_width_backup = WindowManager_WindowWidth;
    WindowManager_WindowWidth = data->width;

    if (Gfx_DecodeSpriteSetup(Point(data->ulx, data->uly), image_frame, 2, &data->bounds)) {
        Gfx_SpriteRowAddresses = reinterpret_cast<uint32_t*>(&image_frame[sizeof(int16_t) * 4]);
        Gfx_TeamColorIndexBase = 0;
        Gfx_ColorIndices = data->color_index_table;
        Gfx_UnitBrightnessBase = data->brightness;
        Gfx_MapWindowBuffer = data->buffer;

        Gfx_DecodeSprite();
    }

    Gfx_MapScalingFactor = map_scaling_factor;
    WindowManager_WindowWidth = window_width_backup;
    Gfx_MapWindowUlx = map_window_ulx;
    Gfx_MapWindowUly = map_window_uly;
}

void ReportStats_DrawIcons(WindowInfo* window, ResourceID icon_normal, ResourceID icon_empty, int32_t current_value,
                           int32_t base_value) {
    struct ImageSimpleHeader* image;
    int32_t width;
    int32_t height;
    int32_t width_offset;
    int32_t height_offset;
    uint8_t* buffer;
    int32_t base_value_scaled;
    int32_t base_value_diff;
    int32_t factor;
    int32_t offset;
    int32_t ulx;
    int32_t uly;
    int32_t icon_index;

    width = window->window.lrx - window->window.ulx;
    height = window->window.lry - window->window.uly;

    if (current_value) {
        image = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(icon_normal));

    } else {
        image = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(icon_empty));
    }

    if (image) {
        if (base_value > 5) {
            height_offset = (height - 1 - image->height) / 4;

        } else {
            height_offset = 0;
        }

        buffer = &window->buffer[((((height - 1) - (height_offset * 4)) - image->height) / 2) * window->width];

        base_value_scaled = (base_value + 4) / 5;

        base_value_diff = base_value - ((base_value_scaled - 1) * 5);

        width -= image->width * base_value_scaled;

        width_offset = base_value_scaled * 4 - (5 - base_value_diff);

        if (width_offset) {
            if (width >= width_offset) {
                factor = width / width_offset;

                if (factor > image->width) {
                    factor = image->width;
                }

                offset = 0;

            } else {
                factor = 1;
                offset = (base_value_scaled + (width_offset - width) - 2) / (base_value_scaled - 1);
            }

        } else {
            factor = image->width;
            offset = 0;
        }

        ulx = (factor * 4 + image->width) - offset;

        for (int32_t i = 0; i < base_value; ++i) {
            int32_t buffer_position;

            icon_index = i % 5;
            buffer_position = ulx * (i / 5) + (factor * icon_index);
            uly = icon_index * height_offset;

            UnitStats_DrawImage(&buffer[buffer_position + uly * window->width], window->width, image);
            --current_value;

            if (current_value == 0) {
                image = reinterpret_cast<struct ImageSimpleHeader*>(ResourceManager_LoadResource(icon_empty));
            }
        }
    }
}

void ReportStats_DrawRowEx(const char* text, WinID id, Rect* bounds, int32_t row_id, ResourceID icon_normal,
                           ResourceID icon_empty, int32_t current_value, int32_t base_value, int32_t factor,
                           bool drawline) {
    Rect new_bounds;
    int32_t height;

    height = bounds->lry - bounds->uly;

    new_bounds.ulx = bounds->ulx;
    new_bounds.lrx = bounds->lrx;

    new_bounds.uly = ((height * row_id) / 4) + bounds->uly + 1;
    new_bounds.lry = ((height * (row_id + 1)) / 4) + bounds->uly - 1;

    ReportStats_DrawRow(text, id, &new_bounds, icon_normal, icon_empty, current_value, base_value, factor, drawline);
}

void ReportStats_DrawRow(const char* text, WinID id, Rect* bounds, ResourceID icon_normal, ResourceID icon_empty,
                         int32_t current_value, int32_t base_value, int32_t factor, bool drawline) {
    WindowInfo window;
    int32_t width;
    int32_t height;
    int32_t color;
    int32_t size;
    char string[10];

    width = bounds->lrx - bounds->ulx;
    height = bounds->lry - bounds->uly;

    window.id = id;
    window.width = win_width(id);
    window.buffer = &win_get_buf(id)[window.width * bounds->uly + bounds->ulx];
    window.window = *bounds;

    if (drawline) {
        draw_line(window.buffer, window.width, 0, height, width - 1, height, 0x3C);
    }

    if (base_value) {
        current_value = std::min(current_value, base_value);

        if (current_value > base_value / 4) {
            if (current_value > base_value / 2) {
                color = COLOR_GREEN;

            } else {
                if (icon_normal == SI_HITSB) {
                    icon_normal = SI_HITSY;
                    icon_empty = EI_HITSY;
                }

                color = COLOR_YELLOW;
            }

        } else {
            if (icon_normal == SI_HITSB) {
                icon_normal = SI_HITSR;
                icon_empty = EI_HITSR;
            }

            color = COLOR_RED;
        }

        Text_SetFont(GNW_TEXT_FONT_2);
        sprintf(string, "%i/%i", current_value, base_value);

        if (icon_normal == SI_FUEL || icon_normal == SI_GOLD) {
            size = 20;
        } else {
            size = 25;
        }

        if (((base_value + factor - 1) / factor) > size) {
            factor = (base_value + size - 1) / size;
        }

        Text_TextBox(window.buffer, window.width, string, 0, 0, 45, height, color, true);

        current_value = (current_value + factor - 1) / factor;
        base_value = (base_value + factor - 1) / factor;

        Text_TextBox(window.buffer, window.width, text, 45, 0, 30, height, 0xA2);

        window.buffer = &window.buffer[75];
        window.window.ulx += 75;

        ReportStats_DrawIcons(&window, icon_normal, icon_empty, current_value, base_value);
    }
}

static std::unordered_map<uint32_t, SDL_Texture*> ReportStats_GpuUnitIconCache;
static SDL_Renderer* ReportStats_GpuIconRenderer = nullptr;

static void ReportStats_ClearGpuUnitIconCache() {
    for (auto& [key, tex] : ReportStats_GpuUnitIconCache) {
        if (tex) {
            SDL_DestroyTexture(tex);
        }
    }
    ReportStats_GpuUnitIconCache.clear();
}

static SDL_Texture* ReportStats_GetGpuUnitSpriteTexture(ResourceID unit_type, uint16_t team) {
    SDL_Renderer* renderer = Svga_GetRenderer();
    if (!renderer || unit_type == INVALID_ID || team >= PLAYER_TEAM_MAX) {
        return nullptr;
    }

    if (ReportStats_GpuIconRenderer != renderer) {
        ReportStats_ClearGpuUnitIconCache();
        ReportStats_GpuIconRenderer = renderer;
    }

    const uint32_t cache_key = (static_cast<uint32_t>(unit_type) << 16) | static_cast<uint32_t>(team);
    auto it = ReportStats_GpuUnitIconCache.find(cache_key);
    if (it != ReportStats_GpuUnitIconCache.end()) {
        return it->second;
    }

    const Unit& base_unit = ResourceManager_GetUnit(unit_type);
    const ResourceID sprite_id = base_unit.GetSprite();
    if (sprite_id == INVALID_ID) {
        ReportStats_GpuUnitIconCache[cache_key] = nullptr;
        return nullptr;
    }

    uint8_t* sprite_data = base_unit.GetSpriteData();
    if (!sprite_data) {
        sprite_data = ResourceManager_LoadResource(sprite_id);
    }
    if (!sprite_data) {
        ReportStats_GpuUnitIconCache[cache_key] = nullptr;
        return nullptr;
    }

    const uint16_t total_images = reinterpret_cast<const struct ImageMultiHeader*>(sprite_data)->image_count;
    if (total_images == 0) {
        ReportStats_GpuUnitIconCache[cache_key] = nullptr;
        return nullptr;
    }

    const FrameInfo& frame_info = base_unit.GetFrameInfo();
    uint16_t image_base = frame_info.image_base;
    if (unit_type == MININGST) {
        image_base = static_cast<uint16_t>((UnitsManager_TeamInfo[team].team_clan - 1) * sizeof(uint16_t));
    } else if (unit_type == CLNTRANS) {
        image_base = 8;
    } else if (unit_type == SUBMARNE) {
        image_base = 0;
    }

    const uint16_t angle = (base_unit.GetFlags() & STATIONARY) ? 0u : 2u;
    uint16_t body_frame = image_base + angle;
    if (body_frame >= total_images) {
        body_frame = (image_base < total_images) ? image_base : 0u;
    }

    constexpr int32_t kCanvasSize = 192;
    constexpr int32_t kCenter = kCanvasSize / 2;
    std::vector<uint8_t> buf_a(static_cast<size_t>(kCanvasSize) * kCanvasSize, 0u);
    std::vector<uint8_t> buf_b(static_cast<size_t>(kCanvasSize) * kCanvasSize, 1u);

    const uint32_t* frame_offsets = reinterpret_cast<const uint32_t*>(&sprite_data[sizeof(uint16_t)]);
    uint8_t* body_ptr = &sprite_data[frame_offsets[body_frame]];

    uint8_t* turret_ptr = nullptr;
    Point turret_offset(0, 0);
    if (base_unit.GetFlags() & (TURRET_SPRITE | SPINNING_TURRET)) {
        uint16_t turret_frame = frame_info.turret_image_base + angle;
        if (turret_frame >= total_images) {
            turret_frame = (frame_info.turret_image_base < total_images) ? frame_info.turret_image_base : body_frame;
        }
        turret_ptr = &sprite_data[frame_offsets[turret_frame]];
        turret_offset = frame_info.angle_offsets[angle];
    }

    uint8_t* const resource_buffer_backup = Gfx_ResourceBuffer;
    const int32_t map_scale_backup = Gfx_MapScalingFactor;
    const int32_t map_ulx_backup = Gfx_MapWindowUlx;
    const int32_t map_uly_backup = Gfx_MapWindowUly;
    const int32_t win_w_backup = WindowManager_WindowWidth;

    Gfx_ResourceBuffer = sprite_data;
    Gfx_MapScalingFactor = 0x10000;
    Gfx_MapWindowUlx = 0;
    Gfx_MapWindowUly = 0;
    WindowManager_WindowWidth = kCanvasSize;
    Gfx_TeamColorIndexBase = 0;
    Gfx_ColorIndices = UnitsManager_TeamInfo[team].team_units->color_index_table;
    Gfx_UnitBrightnessBase = 0xFF;

    Rect bounds = {0, 0, kCanvasSize, kCanvasSize};

    auto decode_into = [&](uint8_t* target_buf) {
        Gfx_MapWindowBuffer = target_buf;
        if (Gfx_DecodeSpriteSetup(Point(kCenter, kCenter), body_ptr, 2, &bounds)) {
            Gfx_SpriteRowAddresses = reinterpret_cast<uint32_t*>(&body_ptr[sizeof(int16_t) * 4]);
            Gfx_DecodeSprite();
        }
        if (turret_ptr) {
            if (Gfx_DecodeSpriteSetup(Point(kCenter + turret_offset.x, kCenter + turret_offset.y), turret_ptr, 2,
                                      &bounds)) {
                Gfx_SpriteRowAddresses = reinterpret_cast<uint32_t*>(&turret_ptr[sizeof(int16_t) * 4]);
                Gfx_DecodeSprite();
            }
        }
    };

    decode_into(buf_a.data());
    decode_into(buf_b.data());

    Gfx_ResourceBuffer = resource_buffer_backup;
    Gfx_MapScalingFactor = map_scale_backup;
    Gfx_MapWindowUlx = map_ulx_backup;
    Gfx_MapWindowUly = map_uly_backup;
    WindowManager_WindowWidth = win_w_backup;

    int32_t min_x = kCanvasSize;
    int32_t min_y = kCanvasSize;
    int32_t max_x = -1;
    int32_t max_y = -1;
    for (int32_t y = 0; y < kCanvasSize; ++y) {
        for (int32_t x = 0; x < kCanvasSize; ++x) {
            const size_t idx = static_cast<size_t>(y) * kCanvasSize + x;
            if (buf_a[idx] == buf_b[idx]) {
                min_x = std::min(min_x, x);
                min_y = std::min(min_y, y);
                max_x = std::max(max_x, x);
                max_y = std::max(max_y, y);
            }
        }
    }

    if (max_x < min_x || max_y < min_y) {
        ReportStats_GpuUnitIconCache[cache_key] = nullptr;
        return nullptr;
    }

    SDL_Palette* pal = Svga_GetPalette();
    if (!pal || !pal->colors) {
        return nullptr;
    }

    const int32_t bbox_w = max_x - min_x + 1;
    const int32_t bbox_h = max_y - min_y + 1;
    const int32_t side = std::max(64, std::max(bbox_w, bbox_h) + 4);
    const int32_t off_x = (side - bbox_w) / 2;
    const int32_t off_y = (side - bbox_h) / 2;

    std::vector<uint32_t> argb(static_cast<size_t>(side) * side, 0u);
    for (int32_t y = 0; y < bbox_h; ++y) {
        for (int32_t x = 0; x < bbox_w; ++x) {
            const size_t src_idx = static_cast<size_t>(min_y + y) * kCanvasSize + (min_x + x);
            if (buf_a[src_idx] == buf_b[src_idx]) {
                const SDL_Color& c = pal->colors[buf_a[src_idx]];
                argb[static_cast<size_t>(off_y + y) * side + (off_x + x)] =
                    (0xFFu << 24) | (static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) |
                    static_cast<uint32_t>(c.b);
            }
        }
    }

    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, side, side);
    if (!tex) {
        return nullptr;
    }

    SDL_UpdateTexture(tex, nullptr, argb.data(), side * static_cast<int32_t>(sizeof(uint32_t)));
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, Svga_GetTextureScaleMode());
    ReportStats_GpuUnitIconCache[cache_key] = tex;
    return tex;
}

void ReportStats_DrawListItemIcon(uint8_t* buffer, int32_t width, ResourceID unit_type, uint16_t team, int32_t ulx,
                                  int32_t uly) {
    int32_t win_id = 0;
    int32_t sx = 0;
    int32_t sy = 0;
    if (Svga_FindWindowAtBuffer(buffer, width, &win_id, &sx, &sy) && Svga_IsZoomedWindow(win_id)) {
        if (SDL_Texture* gpu_icon = ReportStats_GetGpuUnitSpriteTexture(unit_type, team)) {
            Svga_SetIconOverlay(win_id, gpu_icon, static_cast<float>(sx + ulx - 16),
                                static_cast<float>(sy + uly - 16), 32.0f, 32.0f);
            return;
        }
    }

    InterfaceMeta data;

    if (ResourceManager_GetUnit(unit_type).GetFlags() & STATIONARY) {
        data.divisor = 2;
    } else {
        data.divisor = 1;
    }

    data.buffer = buffer;
    data.width = width;
    data.frame_index = 0;
    data.brightness = 0xFF;
    data.color_index_table = UnitsManager_TeamInfo[team].team_units->color_index_table;
    data.icon = ResourceManager_GetUnit(unit_type).GetIcon();
    data.ulx = ulx;
    data.uly = uly;

    data.bounds.ulx = ulx - 16;
    data.bounds.uly = uly - 16;
    data.bounds.lrx = data.bounds.ulx + 32;
    data.bounds.lry = data.bounds.uly + 32;

    ReportStats_RenderSprite(&data);

    if (ResourceManager_GetUnit(unit_type).GetFlags() & (TURRET_SPRITE | SPINNING_TURRET)) {
        const FrameInfo& data_file = ResourceManager_GetUnit(unit_type).GetFrameInfo();

        data.ulx += data_file.angle_offsets[2].x >> data.divisor;
        data.uly += data_file.angle_offsets[2].y >> data.divisor;
        ++data.frame_index;

        ReportStats_RenderSprite(&data);
    }
}

void ReportStats_DrawListItem(uint8_t* buffer, int32_t width, ResourceID unit_type, int32_t ulx, int32_t uly,
                              int32_t full, int32_t color) {
    ReportStats_DrawListItemIcon(buffer, width, unit_type, GameManager_PlayerTeam, ulx + 16, uly + 16);
    Text_TextBox(buffer, width, ResourceManager_GetUnit(unit_type).GetSingularName().data(), ulx + 35, uly, full - 35,
                 32, color, false);
}

void ReportStats_DrawNumber(uint8_t* buffer, int64_t number, int32_t width, int32_t full, int32_t color) {
    constexpr int64_t kilo{1000LL};
    constexpr int64_t mega{1000000LL};
    char text_buffer[20];

    if (number > mega) {
        snprintf(text_buffer, sizeof(text_buffer), "%.1fM", static_cast<double>(number) / mega);

    } else if (number > kilo) {
        snprintf(text_buffer, sizeof(text_buffer), "%.1fk", static_cast<double>(number) / kilo);

    } else {
        snprintf(text_buffer, sizeof(text_buffer), "%lld", static_cast<long long>(number));
    }

    ReportStats_DrawText(buffer, text_buffer, width, full, color);
}

void ReportStats_DrawText(uint8_t* buffer, char* text, int32_t width, int32_t full, int32_t color) {
    if (buffer && text && text[0] != '\0' && width > 0) {
        int32_t win_id = 0;
        int32_t sx = 0;
        int32_t sy = 0;
        if (Svga_FindWindowAtBuffer(buffer, full, &win_id, &sx, &sy) && Svga_UseNativeTextForWindow(win_id, nullptr)) {
            const FontColor fc = {static_cast<uint8_t>(color & 0xFF), COLOR_BLACK, COLOR_BLACK};
            const bool shadow = (color & GNW_TEXT_OUTLINE) != 0;
            if (Text_SetNativeOverlayLine(win_id, Text_GetFont(), text, sx - width, sy, width, Text_GetHeight() + 2,
                                          false, fc, shadow, true)) {
                return;
            }
        }
    }

    int32_t length;

    length = Text_GetWidth(text);

    if (length > width) {
        length = width;
    }

    Text_Blit(&buffer[-length], text, width, full, color);
}

void ReportStats_DrawCommonUnit(UnitInfo* unit, WinID id, Rect* bounds) {
    int32_t power_consumption_base;
    int32_t power_consumption_current;

    power_consumption_base = Cargo_GetPowerConsumptionRate(unit->GetUnitType());

    if (power_consumption_base && GameManager_PlayerTeam == unit->team &&
        !Cargo_GetLifeConsumptionRate(unit->GetUnitType())) {
        int32_t current_value;
        int32_t base_value;
        Cargo cargo;

        current_value = 0;
        base_value = 0;

        cargo = Cargo_GetNetProduction(unit);
        power_consumption_current = cargo.power;

        if (power_consumption_base >= 0) {
            ReportStats_DrawRowEx(_(deb1), id, bounds, 1, SI_POWER, EI_POWER, -power_consumption_current,
                                  power_consumption_base, 1, false);
        } else {
            ReportStats_DrawRowEx(_(76a7), id, bounds, 1, SI_POWER, EI_POWER, power_consumption_current,
                                  -power_consumption_base, 1, false);
        }

        power_consumption_base = 0;
        power_consumption_current = 0;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == unit->GetComplex()) {
                cargo.power = Cargo_GetPowerConsumptionRate((*it).GetUnitType());

                if (cargo.power >= 0) {
                    base_value += cargo.power;
                } else {
                    power_consumption_base -= cargo.power;
                }

                cargo = Cargo_GetNetProduction(it->Get());

                if (cargo.power >= 0) {
                    power_consumption_current += cargo.power;
                } else {
                    current_value -= cargo.power;
                }
            }
        }

        if (Cargo_GetPowerConsumptionRate(unit->GetUnitType()) > 0) {
            ReportStats_DrawRowEx(_(bda3), id, bounds, 2, SI_POWER, EI_POWER, current_value, base_value, 1, false);
        } else {
            ReportStats_DrawRowEx(_(f047), id, bounds, 2, SI_POWER, EI_POWER, power_consumption_current,
                                  power_consumption_base, 1, false);
            ReportStats_DrawRowEx(_(b719), id, bounds, 3, SI_POWER, EI_POWER, current_value, base_value, 1, false);
        }
    }
}

void ReportStats_DrawStorageUnit(UnitInfo* unit, WinID id, Rect* bounds) {
    int32_t life_need;

    life_need = Cargo_GetLifeConsumptionRate(unit->GetUnitType());

    if (life_need && GameManager_PlayerTeam == unit->team) {
        int32_t current_life_need;
        int32_t current_value;
        int32_t base_value;
        Cargo cargo;

        current_value = 0;
        base_value = 0;

        cargo = Cargo_GetNetProduction(unit);

        current_life_need = cargo.life;

        if (life_need >= 0) {
            ReportStats_DrawRowEx(_(1439), id, bounds, 1, SI_WORK, EI_WORK, -current_life_need, life_need, 1, false);
        } else {
            ReportStats_DrawRowEx(_(3b4a), id, bounds, 1, SI_WORK, EI_WORK, current_life_need, -life_need, 1, false);
        }

        life_need = 0;
        current_life_need = 0;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == unit->GetComplex()) {
                cargo.life = Cargo_GetLifeConsumptionRate((*it).GetUnitType());

                if (cargo.life >= 0) {
                    base_value += cargo.life;

                } else {
                    life_need -= cargo.life;
                }

                cargo = Cargo_GetNetProduction(it->Get());

                if (cargo.life >= 0) {
                    current_life_need += cargo.life;

                } else {
                    current_value -= cargo.life;
                }
            }
        }

        if (Cargo_GetLifeConsumptionRate(unit->GetUnitType()) > 0) {
            ReportStats_DrawRowEx(_(7697), id, bounds, 2, SI_WORK, EI_WORK, current_value, base_value, 1, false);
        } else {
            ReportStats_DrawRowEx(_(efc4), id, bounds, 2, SI_WORK, EI_WORK, current_life_need, life_need, 1, false);
            ReportStats_DrawRowEx(_(d94e), id, bounds, 3, SI_WORK, EI_WORK, current_value, base_value, 1, false);
        }
    }
}

void ReportStats_DrawPointsUnit(UnitInfo* unit, WinID id, Rect* bounds) {
    uint32_t victory_limit;
    uint32_t victory_limit_scaled;

    if (ini_setting_victory_type == VICTORY_TYPE_SCORE) {
        victory_limit = ini_setting_victory_limit;
    } else {
        victory_limit = 0;

        for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
            if (UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE &&
                UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_ELIMINATED) {
                victory_limit = std::max(victory_limit, UnitsManager_TeamInfo[unit->team].team_points);
            }
        }
    }

    if (victory_limit < 1) {
        victory_limit = 10;
    }

    victory_limit_scaled = (victory_limit + 14) / 15;

    ReportStats_DrawRowEx(_(c394), id, bounds, 1, SI_WORK, EI_WORK, unit->storage, unit->storage, victory_limit_scaled,
                          false);
    ReportStats_DrawRowEx(_(a4e4), id, bounds, 2, SI_WORK, EI_WORK, UnitsManager_TeamInfo[unit->team].team_points,
                          victory_limit, victory_limit_scaled, false);
}

void ReportStats_Draw(UnitInfo* unit, WinID id, Rect* bounds) {
    if (unit->IsVisibleToTeam(GameManager_PlayerTeam)) {
        SmartPointer<UnitValues> unit_values(unit->GetBaseValues());

        ReportStats_DrawRowEx(_(891f), id, bounds, 0, SI_HITSB, EI_HITSB, unit->hits,
                              unit_values->GetAttribute(ATTRIB_HITS), 4, true);

        if (unit_values->GetAttribute(ATTRIB_ATTACK)) {
            ReportStats_DrawRowEx(_(3347), id, bounds, 1, SI_AMMO, EI_AMMO, unit->ammo,
                                  unit->team == GameManager_PlayerTeam ? unit_values->GetAttribute(ATTRIB_AMMO) : 0, 1,
                                  true);
        } else {
            int32_t cargo_type;
            int32_t cargo_value;

            cargo_type = ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType();
            cargo_value = 3;

            if (unit_values->GetAttribute(ATTRIB_STORAGE) > 4) {
                if (unit_values->GetAttribute(ATTRIB_STORAGE) <= 8) {
                    cargo_value = 2;
                }

            } else {
                cargo_value = 1;
            }

            if (cargo_type < Unit::CargoType::CARGO_TYPE_LAND) {
                cargo_value = 10;
            }

            if (unit->team != GameManager_PlayerTeam) {
                cargo_value = 0;
            }

            ReportStats_DrawRowEx(_(199c), id, bounds, 1, ReportStats_CargoIcons[cargo_type * 2],
                                  ReportStats_CargoIcons[cargo_type * 2 + 1], unit->storage,
                                  unit_values->GetAttribute(ATTRIB_STORAGE), cargo_value, true);
        }

        ReportStats_DrawRowEx(_(50c9), id, bounds, 2, SI_SPEED, EI_SPEED, unit->speed,
                              unit_values->GetAttribute(ATTRIB_SPEED), 1, true);
        ReportStats_DrawRowEx(
            _(27e1), id, bounds, 3, SI_SHOTS, EI_SHOTS, unit->shots,
            std::min(unit_values->GetAttribute(ATTRIB_ROUNDS), unit_values->GetAttribute(ATTRIB_AMMO)), 1, false);

        if (!unit_values->GetAttribute(ATTRIB_STORAGE)) {
            ReportStats_DrawCommonUnit(unit, id, bounds);
        }

        if (unit->GetUnitType() == GREENHSE && unit->team == GameManager_PlayerTeam) {
            ReportStats_DrawPointsUnit(unit, id, bounds);
        } else {
            ReportStats_DrawStorageUnit(unit, id, bounds);
        }

        if (unit->team == GameManager_PlayerTeam && unit_values->GetAttribute(ATTRIB_STORAGE) &&
            (unit->flags & STATIONARY) &&
            ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType() >= Unit::CargoType::CARGO_TYPE_RAW &&
            ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType() <= Unit::CargoType::CARGO_TYPE_GOLD) {
            Cargo materials;
            Cargo capacity;
            int32_t cargo_type;
            int32_t cargo_value;
            int32_t current_value{0};
            int32_t base_value{0};

            unit->GetComplex()->GetCargoInfo(materials, capacity);
            cargo_type = ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType();

            switch (cargo_type) {
                case Unit::CargoType::CARGO_TYPE_RAW: {
                    current_value = materials.raw;
                    base_value = capacity.raw;
                } break;

                case Unit::CargoType::CARGO_TYPE_FUEL: {
                    current_value = materials.fuel;
                    base_value = capacity.fuel;
                } break;

                case Unit::CargoType::CARGO_TYPE_GOLD: {
                    current_value = materials.gold;
                    base_value = capacity.gold;
                } break;

                default: {
                    SDL_assert(0);
                } break;
            }

            cargo_value = 10;

            if ((base_value / cargo_value) > 25) {
                cargo_value = base_value / 25;
            }

            ReportStats_DrawRowEx(
                _(4bde), id, bounds, 2,
                ReportStats_CargoIcons[ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType() * 2],
                ReportStats_CargoIcons[ResourceManager_GetUnit(unit->GetUnitType()).GetCargoType() * 2 + 1],
                current_value, base_value, cargo_value, false);
        }
    }
}
