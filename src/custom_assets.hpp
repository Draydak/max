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

#ifndef CUSTOM_ASSETS_HPP
#define CUSTOM_ASSETS_HPP

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

#include "resource_manager.hpp"

/**
 * \brief Initialize custom asset manager from the active ui_profile setting.
 */
void CustomAssets_Init();

/**
 * \brief Release all cached custom RGBA surfaces and state.
 */
void CustomAssets_Shutdown();

/**
 * \brief List available UI profiles ("original" plus subdirectories under custom/).
 */
std::vector<std::string> CustomAssets_ListProfiles();

/**
 * \brief Get the currently active UI profile name ("original" means built-in .RES only).
 */
const std::string& CustomAssets_GetProfile();

/**
 * \brief Switch the active UI profile and clear cached custom surfaces/overrides.
 */
void CustomAssets_SetProfile(const std::string& profile);

/**
 * \brief Return the full-resolution 32-bit RGBA surface cached for a custom override, or nullptr.
 */
SDL_Surface* CustomAssets_GetRgbaSurface(ResourceID id);

/**
 * \brief Return (and lazily create) a GPU SDL_Texture from the cached full-res RGBA surface, or nullptr.
 */
SDL_Texture* CustomAssets_GetTexture(ResourceID id);
SDL_Texture* CustomAssets_GetTextureByBuffer(const void* simple_header_buf);

/**
 * \brief Refresh the SDL_ScaleMode on all cached GPU textures from the current Svga scale quality.
 */
void CustomAssets_UpdateScaleMode();

/**
 * \brief Load and cache a loose PNG by relative subfolder and filename (e.g. "ui_big", "SIDEBAR_L.png").
 */
SDL_Texture* CustomAssets_GetNamedTexture(const char* subfolder, const char* filename);

/**
 * \brief Load a loose PNG override for a simple UI image (custom/<profile>/ui_simple/<NAME>.png).
 *
 * Keeps the full-res RGBA32 surface cached for GPU rendering and returns a newly allocated
 * palette-mapped ImageSimpleHeader buffer matching the original dimensions for 8-bit blitters.
 */
uint8_t* CustomAssets_LoadSimpleImage(ResourceID id, const ImageSimpleHeader* original, int32_t original_size);

/**
 * \brief Quantize a cached custom simple UI PNG directly to a scaled target size (e.g. for 1080p HUD).
 *
 * Returns a newly allocated ImageSimpleHeader buffer of size 8 + target_w * target_h, or nullptr if no
 * custom override exists for id.
 */
uint8_t* CustomAssets_LoadScaledSimpleImage(ResourceID id, int32_t target_w, int32_t target_h, int16_t ulx, int16_t uly,
                                            uint8_t transparent_index);

bool CustomAssets_ApplyNamedPngToBuffer(const char* name, int32_t target_w, int32_t target_h, uint8_t* out_indices);

/**
 * \brief Load a loose PNG override for a big image (custom/<profile>/ui_big/<NAME>.png).
 *
 * Keeps the full-res RGBA32 surface cached for GPU rendering and fills out_pixels with
 * palette-mapped 8-bit indices matching original->width x original->height.
 */
bool CustomAssets_LoadBigImage(ResourceID id, const ImageBigHeader* original, std::vector<uint8_t>& out_pixels);

/**
 * \brief Check whether the active UI profile has a custom ui_big PNG override for id.
 */
bool CustomAssets_HasBigImage(ResourceID id);

#endif /* CUSTOM_ASSETS_HPP */
