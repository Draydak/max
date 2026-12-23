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

#include "custom_assets.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <limits>
#include <unordered_map>

#include "settings.hpp"
#include "svga.h"

namespace {

constexpr const char* kOriginalProfile = "original";

std::string g_active_profile = kOriginalProfile;
uint8_t g_hud_palette[PALETTE_STRIDE * PALETTE_SIZE] = {};
bool g_hud_palette_loaded = false;

std::unordered_map<uint16_t, SDL_Surface*> g_rgba_cache;
std::unordered_map<uint16_t, SDL_Texture*> g_texture_cache;
std::unordered_map<std::string, SDL_Texture*> g_named_texture_cache;
std::unordered_map<uint16_t, std::vector<uint8_t>> g_big_quantized_cache;
std::unordered_map<const void*, ResourceID> g_simple_buf_to_id;

void ClearRgbaCache() {
    Svga_ClearTrueColorLayers();

    g_big_quantized_cache.clear();

    for (auto& [id, texture] : g_texture_cache) {
        if (texture) {
            SDL_DestroyTexture(texture);
        }
    }
    g_texture_cache.clear();

    for (auto& [key, texture] : g_named_texture_cache) {
        if (texture) {
            SDL_DestroyTexture(texture);
        }
    }
    g_named_texture_cache.clear();

    for (auto& [id, surface] : g_rgba_cache) {
        if (surface) {
            SDL_DestroySurface(surface);
        }
    }
    g_rgba_cache.clear();
    g_simple_buf_to_id.clear();
}

void EnsureHudPaletteLoaded() {
    if (g_hud_palette_loaded) {
        return;
    }

    uint8_t* resource = ResourceManager_ReadResource(FRAMEPIC);
    if (resource) {
        const auto* image = reinterpret_cast<const ImageBigHeader*>(resource);
        std::memcpy(g_hud_palette, image->palette, PALETTE_STRIDE * PALETTE_SIZE);
        delete[] resource;
        g_hud_palette_loaded = true;
    }
}

uint8_t FindNearestPaletteIndex(uint8_t r, uint8_t g, uint8_t b, const uint8_t* palette_8bit, bool skip_index,
                                uint8_t skipped_index) {
    int32_t best_dist = std::numeric_limits<int32_t>::max();
    uint8_t best_idx = 0;

    for (int32_t i = 0; i < PALETTE_SIZE; ++i) {
        if (skip_index && i == skipped_index) {
            continue;
        }

        // Skip animated / palette-cycling and team-color ramp slots (matches Color_MapColor).
        if ((i >= 9 && i <= 31) || (i >= 96 && i <= 127)) {
            continue;
        }

        const int32_t dr = static_cast<int32_t>(r) - static_cast<int32_t>(palette_8bit[PALETTE_STRIDE * i + 0]);
        const int32_t dg = static_cast<int32_t>(g) - static_cast<int32_t>(palette_8bit[PALETTE_STRIDE * i + 1]);
        const int32_t db = static_cast<int32_t>(b) - static_cast<int32_t>(palette_8bit[PALETTE_STRIDE * i + 2]);
        const int32_t dist = dr * dr + dg * dg + db * db;

        if (dist < best_dist) {
            best_dist = dist;
            best_idx = static_cast<uint8_t>(i);
            if (dist == 0) {
                break;
            }
        }
    }

    return best_idx;
}

SDL_Surface* LoadAndCacheRgbaPng(ResourceID id, const std::filesystem::path& filepath) {
    auto it = g_rgba_cache.find(static_cast<uint16_t>(id));
    if (it != g_rgba_cache.end()) {
        return it->second;
    }

    std::error_code ec;
    if (!std::filesystem::exists(filepath, ec) || ec) {
        return nullptr;
    }

    SDL_Surface* loaded = SDL_LoadPNG(filepath.string().c_str());
    if (!loaded) {
        SDL_Log("CustomAssets: failed to load %s: %s", filepath.string().c_str(), SDL_GetError());
        return nullptr;
    }

    SDL_Surface* rgba = loaded;
    if (loaded->format != SDL_PIXELFORMAT_RGBA32) {
        rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(loaded);
        if (!rgba) {
            SDL_Log("CustomAssets: failed to convert %s to RGBA32: %s", filepath.string().c_str(), SDL_GetError());
            return nullptr;
        }
    }

    g_rgba_cache[static_cast<uint16_t>(id)] = rgba;
    return rgba;
}

bool QuantizeSurfaceToIndexed(SDL_Surface* rgba, int32_t target_w, int32_t target_h, const uint8_t* palette_8bit,
                              bool use_transparency, uint8_t transparent_index, uint8_t* out_indices) {
    SDL_Surface* working = rgba;
    bool owns_working = false;

    if (rgba->w != target_w || rgba->h != target_h) {
        working = SDL_ScaleSurface(rgba, target_w, target_h, SDL_SCALEMODE_LINEAR);
        if (!working) {
            SDL_Log("CustomAssets: failed to scale surface to %dx%d: %s", target_w, target_h, SDL_GetError());
            return false;
        }
        owns_working = true;
    }

    const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(working->format);
    if (!details) {
        if (owns_working) {
            SDL_DestroySurface(working);
        }
        return false;
    }

    // Lazy 15-bit RGB (5-5-5) memoization table so each unique color only scans the 256-entry palette once.
    constexpr uint16_t kUnmapped = 0xFFFFu;
    std::vector<uint16_t> rgb555_lut(32768, kUnmapped);

    for (int32_t y = 0; y < target_h; ++y) {
        const auto* src_row = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(working->pixels) +
                                                                y * working->pitch);
        uint8_t* dst_row = out_indices + y * target_w;

        for (int32_t x = 0; x < target_w; ++x) {
            uint8_t r = 0;
            uint8_t g = 0;
            uint8_t b = 0;
            uint8_t a = 255;
            SDL_GetRGBA(src_row[x], details, nullptr, &r, &g, &b, &a);

            if (use_transparency && a < 128) {
                dst_row[x] = transparent_index;
            } else {
                const uint32_t key =
                    (static_cast<uint32_t>(r >> 3) << 10) | (static_cast<uint32_t>(g >> 3) << 5) | (b >> 3);
                uint16_t mapped = rgb555_lut[key];
                if (mapped == kUnmapped) {
                    mapped = FindNearestPaletteIndex(r, g, b, palette_8bit, use_transparency, transparent_index);
                    rgb555_lut[key] = mapped;
                }
                dst_row[x] = static_cast<uint8_t>(mapped);
            }
        }
    }

    if (owns_working) {
        SDL_DestroySurface(working);
    }

    return true;
}

}  // namespace

void CustomAssets_Init() {
    g_hud_palette_loaded = false;
    ClearRgbaCache();

    if (auto settings = ResourceManager_GetSettings()) {
        std::string profile = settings->GetStringValue("ui_profile");
        if (profile.empty()) {
            profile = kOriginalProfile;
        }
        g_active_profile = profile;
    } else {
        g_active_profile = kOriginalProfile;
    }

    EnsureHudPaletteLoaded();
}

void CustomAssets_Shutdown() {
    ClearRgbaCache();
    g_hud_palette_loaded = false;
}

std::vector<std::string> CustomAssets_ListProfiles() {
    std::vector<std::string> profiles;
    profiles.push_back(kOriginalProfile);

    const std::filesystem::path custom_root = ResourceManager_FilePathGameBase / "custom";
    std::error_code ec;
    if (std::filesystem::exists(custom_root, ec) && std::filesystem::is_directory(custom_root, ec)) {
        std::vector<std::string> found;
        for (const auto& entry : std::filesystem::directory_iterator(custom_root, ec)) {
            if (entry.is_directory(ec)) {
                const std::string name = entry.path().filename().string();
                if (!name.empty() && name != kOriginalProfile) {
                    found.push_back(name);
                }
            }
        }
        std::sort(found.begin(), found.end());
        profiles.insert(profiles.end(), found.begin(), found.end());
    }

    return profiles;
}

const std::string& CustomAssets_GetProfile() { return g_active_profile; }

void CustomAssets_SetProfile(const std::string& profile) {
    const std::string normalized = profile.empty() ? std::string(kOriginalProfile) : profile;
    if (normalized == g_active_profile) {
        return;
    }

    g_active_profile = normalized;
    ClearRgbaCache();
    ResourceManager_FlushSimpleResources();

    SDL_Log("CustomAssets: switched UI profile to '%s'.", g_active_profile.c_str());
}

SDL_Surface* CustomAssets_GetRgbaSurface(ResourceID id) {
    auto it = g_rgba_cache.find(static_cast<uint16_t>(id));
    return (it != g_rgba_cache.end()) ? it->second : nullptr;
}

SDL_Texture* CustomAssets_GetTexture(ResourceID id) {
    const uint16_t key = static_cast<uint16_t>(id);
    auto it = g_texture_cache.find(key);
    if (it != g_texture_cache.end()) {
        return it->second;
    }

    SDL_Surface* surface = CustomAssets_GetRgbaSurface(id);
    SDL_Renderer* renderer = Svga_GetRenderer();
    if (!surface || !renderer) {
        return nullptr;
    }

    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!texture) {
        SDL_Log("CustomAssets: failed to create GPU texture for %s: %s", ResourceManager_GetResourceID(id),
                SDL_GetError());
        return nullptr;
    }

    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, Svga_GetTextureScaleMode());
    g_texture_cache[key] = texture;
    return texture;
}

SDL_Texture* CustomAssets_GetTextureByBuffer(const void* simple_header_buf) {
    if (!simple_header_buf) {
        return nullptr;
    }
    auto it = g_simple_buf_to_id.find(simple_header_buf);
    if (it == g_simple_buf_to_id.end()) {
        return nullptr;
    }
    return CustomAssets_GetTexture(it->second);
}

void CustomAssets_UpdateScaleMode() {
    const SDL_ScaleMode mode = Svga_GetTextureScaleMode();
    for (auto& [id, texture] : g_texture_cache) {
        if (texture) {
            SDL_SetTextureScaleMode(texture, mode);
        }
    }
    for (auto& [key, texture] : g_named_texture_cache) {
        if (texture) {
            SDL_SetTextureScaleMode(texture, mode);
        }
    }
}

SDL_Texture* CustomAssets_GetNamedTexture(const char* subfolder, const char* filename) {
    if (g_active_profile.empty() || g_active_profile == kOriginalProfile || !subfolder || !filename) {
        return nullptr;
    }

    const std::string cache_key = std::string(subfolder) + "/" + filename;
    auto it = g_named_texture_cache.find(cache_key);
    if (it != g_named_texture_cache.end()) {
        return it->second;
    }

    SDL_Renderer* renderer = Svga_GetRenderer();
    if (!renderer) {
        return nullptr;
    }

    const std::filesystem::path filepath =
        ResourceManager_FilePathGameBase / "custom" / g_active_profile / subfolder / filename;
    std::error_code ec;
    if (!std::filesystem::exists(filepath, ec)) {
        g_named_texture_cache[cache_key] = nullptr;
        return nullptr;
    }

    SDL_Surface* loaded = SDL_LoadPNG(filepath.string().c_str());
    if (!loaded) {
        SDL_Log("CustomAssets: failed to load '%s': %s", filepath.string().c_str(), SDL_GetError());
        g_named_texture_cache[cache_key] = nullptr;
        return nullptr;
    }

    SDL_Surface* rgba = loaded;
    if (loaded->format != SDL_PIXELFORMAT_ARGB8888) {
        rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ARGB8888);
        SDL_DestroySurface(loaded);
        if (!rgba) {
            g_named_texture_cache[cache_key] = nullptr;
            return nullptr;
        }
    }

    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, rgba);
    SDL_DestroySurface(rgba);
    if (!texture) {
        g_named_texture_cache[cache_key] = nullptr;
        return nullptr;
    }

    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture, Svga_GetTextureScaleMode());
    g_named_texture_cache[cache_key] = texture;
    return texture;
}

static const char* GetSharedHudButtonFallbackFilename(ResourceID id) {
    switch (id) {
        case FILES_OF:
        case PREF_OFF:
        case UDONE_OF:
        case REPT_OFF:
        case CHAT_OFF:
        case SURV_OFF:
        case STAT_OFF:
        case COLOR_OF:
        case HITS_OF:
        case AMMO_OF:
        case RANG_OFF:
        case VISN_OFF:
        case GRID_OFF:
        case NAMES_UP:
            return "HUD_BTN_OFF.png";

        case FILES_ON:
        case PREF_ON:
        case UDONE_ON:
        case REPT_ON:
        case CHAT_ON:
        case SURV_ON:
        case STAT_ON:
        case COLOR_ON:
        case HITS_ON:
        case AMMO_ON:
        case RANG_ON:
        case VISN_ON:
        case GRID_ON:
        case NAMES_DN:
            return "HUD_BTN_ON.png";

        case SI_HITSB:
        case SI_HITSY:
        case SI_HITSR:
            return "I_HITS.png";
        case SI_AMMO:
            return "I_AMMO.png";
        case SI_RAW:
            return "I_RAW.png";
        case EI_RAW:
            return "I_RAWE.png";
        case SI_FUEL:
            return "I_FUEL.png";
        case SI_GOLD:
            return "I_GOLD.png";
        case EI_GOLD:
            return "I_GOLDE.png";
        case SI_WORK:
            return "I_LIFE.png";
        case SI_SPEED:
            return "I_SPEED.png";
        case SI_SHOTS:
            return "I_SHOTS.png";
        case SI_POWER:
            return "I_POWER.png";

        default:
            return nullptr;
    }
}

uint8_t* CustomAssets_LoadSimpleImage(ResourceID id, const ImageSimpleHeader* original, int32_t original_size) {
    if (g_active_profile.empty() || g_active_profile == kOriginalProfile || !original) {
        return nullptr;
    }

    const char* name = ResourceManager_GetResourceID(id);
    if (!name || original->width <= 0 || original->height <= 0) {
        return nullptr;
    }

    const uint64_t expected_size =
        8ULL + static_cast<uint64_t>(original->width) * static_cast<uint64_t>(original->height);
    if (static_cast<uint64_t>(original_size) != expected_size) {
        return nullptr;
    }

    const std::filesystem::path filepath =
        ResourceManager_FilePathGameBase / "custom" / g_active_profile / "ui_simple" / (std::string(name) + ".png");

    SDL_Surface* rgba = LoadAndCacheRgbaPng(id, filepath);
    if (!rgba) {
        if (const char* fallback = GetSharedHudButtonFallbackFilename(id)) {
            const std::filesystem::path fallback_path =
                ResourceManager_FilePathGameBase / "custom" / g_active_profile / "ui_simple" / fallback;
            rgba = LoadAndCacheRgbaPng(id, fallback_path);
        }
    }
    if (!rgba) {
        return nullptr;
    }

    EnsureHudPaletteLoaded();
    if (!g_hud_palette_loaded) {
        return nullptr;
    }

    auto* out_buf = new (std::nothrow) uint8_t[original_size];
    if (!out_buf) {
        return nullptr;
    }

    auto* out_header = reinterpret_cast<ImageSimpleHeader*>(out_buf);
    out_header->width = original->width;
    out_header->height = original->height;
    out_header->ulx = original->ulx;
    out_header->uly = original->uly;

    if (!QuantizeSurfaceToIndexed(rgba, original->width, original->height, g_hud_palette, true,
                                  original->transparent_color, &out_header->transparent_color)) {
        delete[] out_buf;
        return nullptr;
    }

    g_simple_buf_to_id[out_buf] = id;
    return out_buf;
}

uint8_t* CustomAssets_LoadScaledSimpleImage(ResourceID id, int32_t target_w, int32_t target_h, int16_t ulx, int16_t uly,
                                            uint8_t transparent_index) {
    if (g_active_profile.empty() || g_active_profile == kOriginalProfile || target_w <= 0 || target_h <= 0) {
        return nullptr;
    }

    SDL_Surface* rgba = CustomAssets_GetRgbaSurface(id);
    if (!rgba) {
        return nullptr;
    }

    EnsureHudPaletteLoaded();
    if (!g_hud_palette_loaded) {
        return nullptr;
    }

    const size_t data_size = 8ULL + static_cast<size_t>(target_w) * static_cast<size_t>(target_h);
    auto* out_buf = new (std::nothrow) uint8_t[data_size];
    if (!out_buf) {
        return nullptr;
    }

    auto* out_header = reinterpret_cast<ImageSimpleHeader*>(out_buf);
    out_header->width = static_cast<int16_t>(target_w);
    out_header->height = static_cast<int16_t>(target_h);
    out_header->ulx = ulx;
    out_header->uly = uly;

    if (!QuantizeSurfaceToIndexed(rgba, target_w, target_h, g_hud_palette, true, transparent_index,
                                  &out_header->transparent_color)) {
        delete[] out_buf;
        return nullptr;
    }

    return out_buf;
}

bool CustomAssets_ApplyNamedPngToBuffer(const char* name, int32_t target_w, int32_t target_h, uint8_t* out_indices) {
    if (!name || !out_indices || target_w <= 0 || target_h <= 0 || g_active_profile.empty() ||
        g_active_profile == kOriginalProfile) {
        return false;
    }

    const std::filesystem::path filepath =
        ResourceManager_FilePathGameBase / "custom" / g_active_profile / "ui_simple" / (std::string(name) + ".png");
    SDL_Surface* loaded = SDL_LoadPNG(filepath.string().c_str());
    if (!loaded) {
        return false;
    }
    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) {
        return false;
    }

    EnsureHudPaletteLoaded();
    if (!g_hud_palette_loaded) {
        SDL_DestroySurface(rgba);
        return false;
    }

    const bool ok = QuantizeSurfaceToIndexed(rgba, target_w, target_h, g_hud_palette, true, 0, out_indices);
    SDL_DestroySurface(rgba);
    return ok;
}

bool CustomAssets_LoadBigImage(ResourceID id, const ImageBigHeader* original, std::vector<uint8_t>& out_pixels) {
    if (g_active_profile.empty() || g_active_profile == kOriginalProfile || !original) {
        return false;
    }

    const char* name = ResourceManager_GetResourceID(id);
    if (!name || original->width <= 0 || original->height <= 0) {
        return false;
    }

    const uint16_t key = static_cast<uint16_t>(id);
    const size_t expected_pixels = static_cast<size_t>(original->width) * static_cast<size_t>(original->height);
    auto cached = g_big_quantized_cache.find(key);
    if (cached != g_big_quantized_cache.end() && cached->second.size() == expected_pixels) {
        out_pixels = cached->second;
        return true;
    }

    const std::filesystem::path filepath =
        ResourceManager_FilePathGameBase / "custom" / g_active_profile / "ui_big" / (std::string(name) + ".png");

    const Uint64 t0 = SDL_GetTicks();
    SDL_Surface* rgba = LoadAndCacheRgbaPng(id, filepath);
    if (!rgba) {
        return false;
    }
    const Uint64 t1 = SDL_GetTicks();

    out_pixels.resize(expected_pixels);
    if (!QuantizeSurfaceToIndexed(rgba, original->width, original->height, original->palette, false, 0,
                                  out_pixels.data())) {
        return false;
    }
    const Uint64 t2 = SDL_GetTicks();

    SDL_Log("CustomAssets: loaded %s (%dx%d) in %llums (png=%llums, quantize=%llums).", name, rgba->w, rgba->h,
            static_cast<unsigned long long>(t2 - t0), static_cast<unsigned long long>(t1 - t0),
            static_cast<unsigned long long>(t2 - t1));

    g_big_quantized_cache[key] = out_pixels;
    return true;
}

bool CustomAssets_HasBigImage(ResourceID id) {
    if (g_active_profile.empty() || g_active_profile == kOriginalProfile) {
        return false;
    }

    const char* name = ResourceManager_GetResourceID(id);
    if (!name) {
        return false;
    }

    if (g_rgba_cache.find(static_cast<uint16_t>(id)) != g_rgba_cache.end()) {
        return true;
    }

    const std::filesystem::path filepath =
        ResourceManager_FilePathGameBase / "custom" / g_active_profile / "ui_big" / (std::string(name) + ".png");
    std::error_code ec;
    return std::filesystem::exists(filepath, ec) && !ec;
}
