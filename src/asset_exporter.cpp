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

#include "asset_exporter.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstring>
#include <system_error>
#include <vector>

#include "resource_manager.hpp"
#include "window_manager.hpp"

namespace {

bool SaveIndexedAsRgbaPng(const std::filesystem::path& filepath, int32_t width, int32_t height, const uint8_t* indices,
                          const uint8_t* palette_8bit, bool use_transparency, uint8_t transparent_index) {
    SDL_Surface* surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!surface) {
        SDL_Log("AssetExporter: failed to create surface for %s: %s", filepath.string().c_str(), SDL_GetError());
        return false;
    }

    const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(surface->format);
    if (!details) {
        SDL_DestroySurface(surface);
        return false;
    }

    for (int32_t y = 0; y < height; ++y) {
        auto* dst_row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(surface->pixels) + y * surface->pitch);
        const uint8_t* src_row = indices + y * width;

        for (int32_t x = 0; x < width; ++x) {
            const uint8_t idx = src_row[x];
            if (use_transparency && idx == transparent_index) {
                dst_row[x] = SDL_MapRGBA(details, nullptr, 0, 0, 0, 0);
            } else {
                const uint8_t r = palette_8bit[PALETTE_STRIDE * idx + 0];
                const uint8_t g = palette_8bit[PALETTE_STRIDE * idx + 1];
                const uint8_t b = palette_8bit[PALETTE_STRIDE * idx + 2];
                dst_row[x] = SDL_MapRGBA(details, nullptr, r, g, b, SDL_ALPHA_OPAQUE);
            }
        }
    }

    const bool ok = SDL_SavePNG(surface, filepath.string().c_str());
    if (!ok) {
        SDL_Log("AssetExporter: failed to save %s: %s", filepath.string().c_str(), SDL_GetError());
    }

    SDL_DestroySurface(surface);
    return ok;
}

bool LoadPaletteFromBigImage(ResourceID id, uint8_t* out_palette) {
    uint8_t* resource = ResourceManager_ReadResource(id);
    if (!resource) {
        return false;
    }

    const auto* image = reinterpret_cast<const ImageBigHeader*>(resource);
    std::memcpy(out_palette, image->palette, PALETTE_STRIDE * PALETTE_SIZE);
    delete[] resource;
    return true;
}

bool ExportPaletteSwatch(const std::filesystem::path& filepath, const uint8_t* palette_8bit) {
    constexpr int32_t cell = 16;
    constexpr int32_t grid = 16;
    constexpr int32_t size = cell * grid;
    std::vector<uint8_t> indices(size * size);

    for (int32_t py = 0; py < size; ++py) {
        for (int32_t px = 0; px < size; ++px) {
            indices[py * size + px] = static_cast<uint8_t>((py / cell) * grid + (px / cell));
        }
    }

    return SaveIndexedAsRgbaPng(filepath, size, size, indices.data(), palette_8bit, false, 0);
}

bool IsBigImageRange(uint16_t id) {
    return (id >= REPORTS && id <= E_DOCK) || (id >= SNOW_PIC && id <= STAR_PIC);
}

}  // namespace

bool AssetExporter_Run(const std::filesystem::path& output_dir) {
    std::error_code ec;
    const auto simple_dir = output_dir / "ui_simple";
    const auto big_dir = output_dir / "ui_big";
    const auto palette_dir = output_dir / "palettes";

    std::filesystem::create_directories(simple_dir, ec);
    std::filesystem::create_directories(big_dir, ec);
    std::filesystem::create_directories(palette_dir, ec);

    if (ec) {
        SDL_Log("AssetExporter: failed to create output directories in %s: %s", output_dir.string().c_str(),
                ec.message().c_str());
        return false;
    }

    uint8_t hud_palette[PALETTE_STRIDE * PALETTE_SIZE] = {};
    if (!LoadPaletteFromBigImage(FRAMEPIC, hud_palette)) {
        SDL_Log("AssetExporter: failed to load FRAMEPIC palette.");
        return false;
    }

    ExportPaletteSwatch(palette_dir / "FRAMEPIC_palette.png", hud_palette);

    uint8_t menu_palette[PALETTE_STRIDE * PALETTE_SIZE] = {};
    if (LoadPaletteFromBigImage(MAINPIC, menu_palette)) {
        ExportPaletteSwatch(palette_dir / "MAINPIC_palette.png", menu_palette);
    }

    int32_t simple_count = 0;
    int32_t big_count = 0;

    for (uint16_t raw_id = UNIT_END; raw_id < MEM_END; ++raw_id) {
        const auto id = static_cast<ResourceID>(raw_id);
        const char* name = ResourceManager_GetResourceID(id);
        const uint32_t data_size = ResourceManager_GetResourceSize(id);

        if (!name || data_size <= 8) {
            continue;
        }

        uint8_t* raw = ResourceManager_LoadResource(id);
        if (!raw) {
            continue;
        }

        const auto* header = reinterpret_cast<const ImageSimpleHeader*>(raw);
        if (header->width <= 0 || header->height <= 0 || header->width > 4096 || header->height > 4096) {
            continue;
        }

        const uint64_t expected_size = 8ULL + static_cast<uint64_t>(header->width) * static_cast<uint64_t>(header->height);
        if (expected_size != data_size) {
            continue;
        }

        const auto out_path = simple_dir / (std::string(name) + ".png");
        if (SaveIndexedAsRgbaPng(out_path, header->width, header->height, &header->transparent_color, hud_palette, true,
                                 header->transparent_color)) {
            ++simple_count;
        }
    }

    for (uint16_t raw_id = REPORTS; raw_id <= STAR_PIC; ++raw_id) {
        if (!IsBigImageRange(raw_id)) {
            continue;
        }

        const auto id = static_cast<ResourceID>(raw_id);
        const char* name = ResourceManager_GetResourceID(id);
        const uint32_t data_size = ResourceManager_GetResourceSize(id);

        if (!name || data_size < sizeof(ImageBigHeader)) {
            continue;
        }

        uint8_t* raw = ResourceManager_ReadResource(id);
        if (!raw) {
            continue;
        }

        auto* header = reinterpret_cast<ImageBigHeader*>(raw);
        if (header->width > 0 && header->height > 0 && header->width <= 4096 && header->height <= 4096) {
            std::vector<uint8_t> pixels(static_cast<size_t>(header->width) * static_cast<size_t>(header->height));
            WindowManager_DecodeBigImage(header, pixels.data(), 0, 0, header->width);

            const auto out_path = big_dir / (std::string(name) + ".png");
            if (SaveIndexedAsRgbaPng(out_path, header->width, header->height, pixels.data(), header->palette, false, 0)) {
                ++big_count;
            }
        }

        delete[] raw;
    }

    SDL_Log("AssetExporter: exported %d simple UI images and %d big images to %s.", simple_count, big_count,
            output_dir.string().c_str());
    return true;
}
