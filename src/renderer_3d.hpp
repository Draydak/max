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

#ifndef RENDERER_3D_HPP
#define RENDERER_3D_HPP

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>

/**
 * \brief Initialize the SDL_GPU 3D renderer using the active SDL_GPUDevice and SDL_Renderer.
 */
void Renderer3D_Init(SDL_GPUDevice* device, SDL_Renderer* renderer);

/**
 * \brief Release all SDL_GPU 3D resources.
 */
void Renderer3D_Shutdown();
void Renderer3D_ResetWorld();

/**
 * \brief Query or toggle whether the 2.5D/3D map view is currently active.
 */
bool Renderer3D_IsAvailable();
bool Renderer3D_IsEnabled();
void Renderer3D_SetEnabled(bool enabled);
void Renderer3D_Toggle();
bool Renderer3D_IsTopDown();
void Renderer3D_SetTopDown(bool top_down);
bool Renderer3D_IsOrtho();
void Renderer3D_ToggleOrtho();
int32_t Renderer3D_CycleDebugMode();
const char* Renderer3D_GetDebugModeName();
const char* Renderer3D_GetLastError();

/**
 * \brief Return the root directory for 3D models (e.g. <game_base>/models).
 */
std::filesystem::path Renderer3D_GetModelsPath();

/**
 * \brief Render the 3D scene for the main map viewport and return an SDL_Texture* for compositing.
 *
 * Returns nullptr if 3D rendering is disabled, unavailable, or initialization failed.
 */
SDL_Texture* Renderer3D_RenderMainMap(int32_t width, int32_t height);

/**
 * \brief Draw 2D screen-space unit overlays (health bars, team pips) projected from the 3D view.
 */
void Renderer3D_RenderOverlays2D(SDL_Renderer* renderer);
bool Renderer3D_DrawCornerTurretPreview(SDL_Renderer* renderer, int32_t ulx, int32_t uly, int32_t w, int32_t h);
void Renderer3D_TogglePreviewTuner();
void Renderer3D_SetPreviewTunerOpen(bool open);
bool Renderer3D_IsPreviewTunerOpen();
bool Renderer3D_HandlePreviewTunerMouse(uint32_t sdl_event_type, float win_x, float win_y, uint8_t button);
void Renderer3D_DrawPreviewTuner(SDL_Renderer* renderer);

/**
 * \brief Convert a logical screen coordinate inside WINDOW_MAIN_MAP into world map pixels via y=0 ray-plane intersection.
 *
 * Returns false if 3D mode is disabled or the ray does not intersect the ground plane.
 */
bool Renderer3D_ScreenToMapPixels(int32_t screen_x, int32_t screen_y, int32_t& out_map_px, int32_t& out_map_py);

#endif /* RENDERER_3D_HPP */
