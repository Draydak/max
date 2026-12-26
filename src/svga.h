/* Copyright (c) 2020 M.A.X. Port Team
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

#ifndef SVGA_H
#define SVGA_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "rect.h"

typedef void (*ScreenBlitFunc)(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY,
                               uint32_t subW, uint32_t subH, uint32_t dstX, uint32_t dstY);

extern Rect scr_size;
extern ScreenBlitFunc scr_blit;

int32_t Svga_Init(void);
void Svga_Deinit(void);
void Svga_Blit(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
               uint32_t subH, uint32_t dstX, uint32_t dstY);
void Svga_BlitIndex8ToRGB(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
                          uint32_t subH, uint32_t dstX, uint32_t dstY);
void Svga_BlitRGBA(uint32_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
                   uint32_t subH, uint32_t dstX, uint32_t dstY, uint32_t finalizeX, uint32_t finalizeY,
                   uint32_t finalizeW, uint32_t finalizeH);
void Svga_BlitFinalize(uint32_t dstX, uint32_t dstY, uint32_t width, uint32_t height);
void Svga_BackgroundProcess(void);
bool Svga_RestoreRenderer(bool device_lost);
int32_t Svga_WarpMouse(int32_t window_x, int32_t window_y);
void Svga_SetPaletteColor(int32_t index, SDL_Color* color);
void Svga_SetPalette(SDL_Palette* palette);
SDL_Palette* Svga_GetPalette(void);
int32_t Svga_GetScreenWidth(void);
int32_t Svga_GetScreenHeight(void);
int32_t Svga_GetScreenRefreshRate(void);
bool Svga_IsFullscreen(void);
bool Svga_GetWindowFlags(uint32_t* flags);
SDL_Window* Svga_GetWindow(void);
SDL_Renderer* Svga_GetRenderer(void);
bool Svga_CaptureScreen(const char* filename);
bool Svga_GetPaletteSurfaceData(uint8_t* buffer, int32_t buffer_size, uint8_t* palette_out);
void Svga_ToggleFullscreen(void);
void Svga_WindowToLogicalCoordinates(float window_x, float window_y, float* logical_x, float* logical_y);
void Svga_LogicalToWindowCoordinates(float logical_x, float logical_y, float* window_x, float* window_y);
SDL_ScaleMode Svga_GetTextureScaleMode(void);
void Svga_SetScaleQuality(int32_t quality);
void Svga_SetTrueColorLayer(int32_t win_id, SDL_Texture* texture, int32_t dst_x, int32_t dst_y, int32_t dst_w,
                            int32_t dst_h, const uint8_t* bg_indices, int32_t bg_w, int32_t bg_h);
void Svga_SetTrueColorLayerRegion(int32_t win_id, SDL_Texture* texture, float src_x, float src_y, float src_w,
                                  float src_h, int32_t dst_x, int32_t dst_y, int32_t dst_w, int32_t dst_h,
                                  const uint8_t* bg_indices, int32_t bg_w, int32_t bg_h);
void Svga_SetTrueColorLayer3Slice(int32_t win_id, SDL_Texture* texture, int32_t dst_w, int32_t dst_h,
                                  int32_t left_dst_w, int32_t right_dst_w, const uint8_t* bg_indices, int32_t bg_w,
                                  int32_t bg_h, const Rect* exclude_rects, int32_t exclude_count);
void Svga_RemoveTrueColorLayer(int32_t win_id);
void Svga_RemoveTrueColorLayerInRect(int32_t win_id, int32_t dst_x, int32_t dst_y, int32_t dst_w, int32_t dst_h);
void Svga_SetTrueColorLayerFullscreenWidescreen(int32_t win_id, bool enabled);
void Svga_ClearTrueColorLayers(void);
bool Svga_HasTrueColorLayer(int32_t win_id);
bool Svga_IsZoomedWindow(int32_t win_id);
bool Svga_IsButtonOverlayAllowed(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height);
bool Svga_RestoreTrueColorBackground(int32_t win_id, int32_t dst_x, int32_t dst_y, int32_t width, int32_t height,
                                     uint8_t* dst_buf, int32_t dst_pitch);
void Svga_SetMenuZoom(bool enabled);
bool Svga_IsMenuZoom(void);
void Svga_PushDialogZoom(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height);
void Svga_SetDialogZoomSidebarSuppressed(int32_t win_id, bool suppressed);
void Svga_PopDialogZoom(int32_t win_id);
void Svga_SetModalOverlay(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height, float scale);
void Svga_ClearModalOverlay(int32_t win_id);
bool Svga_HasModalOverlay(int32_t win_id);
void Svga_SetIconOverlay(int32_t win_id, SDL_Texture* texture, float dst_x, float dst_y, float dst_w, float dst_h);
void Svga_ClearIconOverlaysInRect(int32_t win_id, float x, float y, float w, float h);
void Svga_SetTextOverlay(int32_t win_id, SDL_Texture* texture, float dst_x, float dst_y, float dst_w, float dst_h);
void Svga_ClearTextOverlaysInRect(int32_t win_id, float x, float y, float w, float h);
void Svga_ClearTextOverlaysForWindow(int32_t win_id);
SDL_Texture* Svga_CreateRgbaTextureFromSurface(SDL_Surface* surface);
void Svga_GetPaletteColorRgb(uint8_t index, uint8_t* r, uint8_t* g, uint8_t* b);
bool Svga_FindWindowAtBuffer(const uint8_t* ptr, int32_t pitch, int32_t* out_win_id, int32_t* out_screen_x,
                             int32_t* out_screen_y);
bool Svga_UseNativeTextForWindow(int32_t win_id, float* out_scale);
bool Svga_IsInMainMapRect(int32_t sx, int32_t sy);
void Svga_SetMainMapFogEnabled(bool enabled);
void Svga_SetMainMapFogAlpha(int32_t alpha);
void Svga_SetWidescreenSidebarsEnabled(bool enabled);
void Svga_SetPanelOverlay(int32_t slot, SDL_Texture* texture, float src_x, float src_y, float src_w, float src_h,
                          float dst_x, float dst_y, float dst_w, float dst_h, bool above_sdl_texture);
void Svga_ClearPanelOverlays(void);
void Svga_SetButtonOverlay(int32_t bid, int32_t win_id, SDL_Texture* up_tex, SDL_Texture* down_tex, int32_t dst_x,
                           int32_t dst_y, int32_t dst_w, int32_t dst_h, bool is_down);
void Svga_SetButtonOverlayCaptions(int32_t bid, const uint8_t* cap_up_indices, const uint8_t* cap_down_indices,
                                   int32_t cap_w, int32_t cap_h);
void Svga_SetButtonOverlayCaptionTextures(int32_t bid, SDL_Texture* up_tex, SDL_Texture* down_tex);
void Svga_SetButtonOverlayDownCaptionTexture(int32_t bid, SDL_Texture* down_tex);
SDL_Texture* Svga_CreateIndexedSpriteTexture(const uint8_t* indices, int32_t w, int32_t h, uint8_t transparent_color);
void Svga_SetButtonOverlayIcon(int32_t bid, SDL_Texture* icon_tex, bool icon_owned, float dst_x, float dst_y,
                               float dst_w, float dst_h);
void Svga_SetButtonOverlayDisabledTextures(int32_t bid, SDL_Texture* up_disabled_tex, bool up_owned,
                                           SDL_Texture* down_disabled_tex, bool down_owned);
void Svga_SetButtonOverlayDownTexture(int32_t bid, SDL_Texture* down_tex, bool down_owned);
void Svga_SetButtonOverlayDisabled(int32_t bid, bool is_disabled);
bool Svga_HasButtonOverlay(int32_t bid);
void Svga_SetButtonOverlayDown(int32_t bid, bool is_down);
void Svga_RemoveButtonOverlay(int32_t bid);

#ifdef __cplusplus
}
#endif

#endif /* SVGA_H */
