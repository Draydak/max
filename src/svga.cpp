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

#include "svga.h"

#include <algorithm>
#include <cstring>
#include <vector>

#include "color.h"
#include "cursor.hpp"
#include "custom_assets.hpp"
#include "game_manager.hpp"
#include "gfx.hpp"
#include "gnw.h"
#include "heatmap.hpp"
#include "input.h"
#include "message_manager.hpp"
#include "text.hpp"
#include "palette_lookup_dxil.hpp"
#include "renderer_3d.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "units_manager.hpp"
#include "window_manager.hpp"

#define SVGA_DEFAULT_WIDTH (640)
#define SVGA_DEFAULT_HEIGHT (480)
#define SVGA_DEFAULT_REFRESH_RATE (30)

static Uint32 Svga_SetupDisplayMode(SDL_Rect* bounds);
static void Svga_CorrectAspectRatio(SDL_DisplayMode* display_mode);
static bool Svga_CreateRenderer(void);
static bool Svga_CreateTexture(void);
static void Svga_RefreshSystemPalette(bool force);

/* the frame code reads and writes 32 bit 0xAARRGGBB pixels */
static const SDL_PixelFormat SVGA_FRAME_PIXEL_FORMAT = SDL_PIXELFORMAT_ARGB8888;

static SDL_Window* sdlWindow;
static SDL_Renderer* sdlRenderer;
static SDL_GPUDevice* sdlGpuDevice;
static SDL_GPUShader* sdlPaletteShader;
static SDL_GPUSampler* sdlAlphaSampler;
static SDL_GPURenderState* sdlGpuPaletteState;
static SDL_Surface* sdlWindowSurface;
static SDL_Surface* sdlPaletteSurface;
static SDL_Texture* sdlTexture;
static SDL_Texture* sdlAlphaMaskTexture;
static SDL_Texture* sdlRgbaTexture;
static SDL_Texture* sdlCoordHudTex;
static SDL_Texture* sdlPopupHudTex;
static std::vector<uint8_t> sdlAlphaMaskBuffer;
static bool Svga_GpuPaletteEnabled;
static bool Svga_GpuPaletteActive;
static bool Svga_GpuPaletteUniformDirty;
static bool Svga_AlphaMaskNeedsFullUpload;
static float Svga_GpuPaletteUniform[PALETTE_SIZE][4];
static uint64_t Svga_RenderTimer;
static uint64_t Svga_BackgroundTimer;
static int32_t sdl_win_init_flag;
static bool Svga_PaletteChanged;
static bool Svga_RenderDirty;

static int32_t Svga_ScreenWidth;
static int32_t Svga_ScreenHeight;
static int32_t Svga_ScreenMode;
static int32_t Svga_ScaleQuality;
static int32_t Svga_DisplayIndex;
static SDL_DisplayID Svga_DisplayID;
static int32_t Svga_DisplayRefreshRate;

struct SvgaTrueColorLayer {
    int32_t win_id;
    SDL_Texture* texture;
    bool has_src;
    SDL_FRect src;
    int32_t dst_x;
    int32_t dst_y;
    int32_t dst_w;
    int32_t dst_h;
    int32_t bg_w;
    int32_t bg_h;
    bool is_3slice;
    bool allow_fullscreen_widescreen;
    int32_t left_dst_w;
    int32_t right_dst_w;
    std::vector<Rect> exclude_rects;
    std::vector<uint8_t> bg_indices;
};

struct SvgaDialogZoom {
    int32_t win_id;
    int32_t ulx;
    int32_t uly;
    int32_t width;
    int32_t height;
    bool suppress_sidebars;
};

struct SvgaModalOverlay {
    int32_t win_id;
    int32_t src_x;
    int32_t src_y;
    int32_t src_w;
    int32_t src_h;
    float dst_x;
    float dst_y;
    float dst_w;
    float dst_h;
    SDL_Texture* texture;
};

struct SvgaPanelOverlay {
    int32_t slot;
    SDL_Texture* texture;
    SDL_FRect src;
    SDL_FRect dst;
    bool above_sdl_texture;
};

struct SvgaIconOverlay {
    int32_t win_id;
    SDL_Texture* texture;
    SDL_FRect dst;
};

struct SvgaButtonOverlay {
    int32_t bid;
    int32_t win_id;
    SDL_Texture* up_tex;
    SDL_Texture* down_tex;
    bool down_owned;
    SDL_Texture* up_disabled_tex;
    SDL_Texture* down_disabled_tex;
    bool up_disabled_owned;
    bool down_disabled_owned;
    SDL_Texture* caption_up_tex;
    SDL_Texture* caption_down_tex;
    SDL_Texture* icon_tex;
    bool icon_owned;
    SDL_FRect icon_dst;
    SDL_FRect dst;
    bool is_down;
    bool is_disabled;
};

static void svga_destroy_button_overlay_captions(SvgaButtonOverlay& ov) {
    if (ov.caption_up_tex) {
        SDL_DestroyTexture(ov.caption_up_tex);
        ov.caption_up_tex = nullptr;
    }
    if (ov.caption_down_tex) {
        SDL_DestroyTexture(ov.caption_down_tex);
        ov.caption_down_tex = nullptr;
    }
    if (ov.up_disabled_tex) {
        if (ov.up_disabled_owned) {
            SDL_DestroyTexture(ov.up_disabled_tex);
        }
        ov.up_disabled_tex = nullptr;
        ov.up_disabled_owned = false;
    }
    if (ov.down_disabled_tex) {
        if (ov.down_disabled_owned) {
            SDL_DestroyTexture(ov.down_disabled_tex);
        }
        ov.down_disabled_tex = nullptr;
        ov.down_disabled_owned = false;
    }
    if (ov.down_tex && ov.down_owned) {
        SDL_DestroyTexture(ov.down_tex);
        ov.down_tex = nullptr;
        ov.down_owned = false;
    }
    if (ov.icon_tex) {
        if (ov.icon_owned) {
            SDL_DestroyTexture(ov.icon_tex);
        }
        ov.icon_tex = nullptr;
        ov.icon_owned = false;
    }
}

SDL_Texture* Svga_CreateIndexedSpriteTexture(const uint8_t* indices, int32_t w, int32_t h, uint8_t transparent_color) {
    if (!indices || !sdlRenderer || w <= 0 || h <= 0) {
        return nullptr;
    }

    const uint8_t* palette = Color_GetColorPalette();
    if (!palette) {
        return nullptr;
    }

    std::vector<uint32_t> argb(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
    for (size_t i = 0; i < argb.size(); ++i) {
        const uint8_t idx = indices[i];
        if (idx != transparent_color) {
            const uint32_t r = std::min<uint32_t>(255u, static_cast<uint32_t>(palette[idx * PALETTE_STRIDE + 0]) * 4u);
            const uint32_t g = std::min<uint32_t>(255u, static_cast<uint32_t>(palette[idx * PALETTE_STRIDE + 1]) * 4u);
            const uint32_t b = std::min<uint32_t>(255u, static_cast<uint32_t>(palette[idx * PALETTE_STRIDE + 2]) * 4u);
            argb[i] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
        }
    }

    SDL_Texture* tex = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) {
        return nullptr;
    }

    SDL_UpdateTexture(tex, nullptr, argb.data(), w * static_cast<int32_t>(sizeof(uint32_t)));
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    return tex;
}

static std::vector<SvgaTrueColorLayer> Svga_TrueColorLayers;
static std::vector<SvgaDialogZoom> Svga_DialogZoomStack;
static std::vector<SvgaModalOverlay> Svga_ModalOverlays;
static std::vector<SvgaPanelOverlay> Svga_PanelOverlays;
static std::vector<SvgaIconOverlay> Svga_IconOverlays;
static std::vector<SvgaIconOverlay> Svga_TextOverlays;
static std::vector<SvgaButtonOverlay> Svga_ButtonOverlays;
static bool Svga_MenuZoom = false;
static bool Svga_MainMapFogEnabled = true;
static int32_t Svga_MainMapFogAlpha = 110;
static bool Svga_WidescreenSidebarsEnabled = true;
static int32_t Svga_PresentedMapUlx = 0;
static int32_t Svga_PresentedMapUly = 0;
static int32_t Svga_PresentedMapScale = 0;

static bool Svga_GetMenuZoomRects(SDL_FRect* out_src, SDL_FRect* out_dst) {
    if (Svga_ScreenWidth <= SVGA_DEFAULT_WIDTH || Svga_ScreenHeight <= SVGA_DEFAULT_HEIGHT) {
        return false;
    }

    float src_x = 0.0f;
    float src_y = 0.0f;
    const float src_w = static_cast<float>(SVGA_DEFAULT_WIDTH);
    const float src_h = static_cast<float>(SVGA_DEFAULT_HEIGHT);

    if (Svga_MenuZoom) {
        src_x = static_cast<float>((Svga_ScreenWidth - SVGA_DEFAULT_WIDTH) / 2);
        src_y = static_cast<float>((Svga_ScreenHeight - SVGA_DEFAULT_HEIGHT) / 2);
    } else if (!Svga_DialogZoomStack.empty()) {
        const auto& dlg = Svga_DialogZoomStack.back();
        const int32_t cx = dlg.ulx + dlg.width / 2;
        const int32_t cy = dlg.uly + dlg.height / 2;
        const int32_t clamped_x = std::clamp(cx - SVGA_DEFAULT_WIDTH / 2, 0, Svga_ScreenWidth - SVGA_DEFAULT_WIDTH);
        const int32_t clamped_y = std::clamp(cy - SVGA_DEFAULT_HEIGHT / 2, 0, Svga_ScreenHeight - SVGA_DEFAULT_HEIGHT);
        src_x = static_cast<float>(clamped_x);
        src_y = static_cast<float>(clamped_y);
    } else {
        return false;
    }

    const float scale_x = static_cast<float>(Svga_ScreenWidth) / src_w;
    const float scale_y = static_cast<float>(Svga_ScreenHeight) / src_h;
    const float scale = std::min(scale_x, scale_y);

    const float dst_w = src_w * scale;
    const float dst_h = src_h * scale;
    const float dst_x = (static_cast<float>(Svga_ScreenWidth) - dst_w) * 0.5f;
    const float dst_y = (static_cast<float>(Svga_ScreenHeight) - dst_h) * 0.5f;

    if (out_src) {
        *out_src = {src_x, src_y, src_w, src_h};
    }
    if (out_dst) {
        *out_dst = {dst_x, dst_y, dst_w, dst_h};
    }
    return true;
}

static SDL_ScaleMode Svga_ScaleQualityToMode(int32_t quality) {
    switch (quality) {
        case 0:
            return SDL_SCALEMODE_NEAREST;
        case 2:
            return SDL_SCALEMODE_PIXELART;
        case 1:
        default:
            return SDL_SCALEMODE_LINEAR;
    }
}

static uint8_t Svga_ComputeFadeBrightness(void) {
    SDL_Palette* current = SDL_GetSurfacePalette(sdlPaletteSurface);
    const Color* target = Color_GetColorPalette();
    if (!current || !current->colors || !target) {
        return 255;
    }

    uint64_t current_sum = 0;
    uint64_t target_sum = 0;

    for (int32_t i = 0; i < PALETTE_SIZE && i < current->ncolors; ++i) {
        current_sum += static_cast<uint64_t>(current->colors[i].r) + current->colors[i].g + current->colors[i].b;
        target_sum += static_cast<uint64_t>(target[PALETTE_STRIDE * i + 0]) * 4 +
                      static_cast<uint64_t>(target[PALETTE_STRIDE * i + 1]) * 4 +
                      static_cast<uint64_t>(target[PALETTE_STRIDE * i + 2]) * 4;
    }

    if (target_sum == 0) {
        return 255;
    }

    const uint64_t scaled = (current_sum * 255ULL) / target_sum;
    return static_cast<uint8_t>(std::min<uint64_t>(255ULL, scaled));
}

Rect scr_size;
ScreenBlitFunc scr_blit;

Uint32 Svga_SetupDisplayMode(SDL_Rect* bounds) {
    Uint32 flags = 0uL;
    int display_count = 0;
    auto settings = ResourceManager_GetSettings();

    Svga_DisplayIndex = settings->GetNumericValue("display_index");

    SDL_DisplayID* displays = SDL_GetDisplays(&display_count);

    if (displays && Svga_DisplayIndex < display_count) {
        Svga_DisplayID = displays[Svga_DisplayIndex];

    } else {
        Svga_DisplayID = SDL_GetPrimaryDisplay();
    }

    SDL_free(displays);

    const SDL_DisplayMode* detected_display_mode = SDL_GetCurrentDisplayMode(Svga_DisplayID);
    SDL_DisplayMode display_mode;

    if (detected_display_mode) {
        display_mode = *detected_display_mode;

    } else {
        SDL_Log("SDL_GetCurrentDisplayMode failed: %s.", SDL_GetError());

        display_mode.refresh_rate = SVGA_DEFAULT_REFRESH_RATE;
        display_mode.w = SVGA_DEFAULT_WIDTH;
        display_mode.h = SVGA_DEFAULT_HEIGHT;
    }

    {
        int32_t max_frame_rate = settings->GetNumericValue("max_frame_rate");

        if (max_frame_rate > 0) {
            Svga_DisplayRefreshRate = max_frame_rate;

        } else {
            Svga_DisplayRefreshRate = display_mode.refresh_rate;
        }
    }

    Svga_ScreenMode = settings->GetNumericValue("screen_mode");

    // a game that starts in a full screen mode comes back to that mode from a window
    if (Svga_ScreenMode == WINDOW_MODE_FULLSCREEN || Svga_ScreenMode == WINDOW_MODE_BORDERLESS) {
        settings->SetNumericValue("fullscreen_mode", Svga_ScreenMode);
    }

    Svga_ScaleQuality = settings->GetNumericValue("scale_quality");
    Svga_ScreenWidth = settings->GetNumericValue("window_width");
    Svga_ScreenHeight = settings->GetNumericValue("window_height");

    Svga_CorrectAspectRatio(&display_mode);

    switch (Svga_ScreenMode) {
        case WINDOW_MODE_WINDOWED: {
            flags |= 0;

        } break;

        case WINDOW_MODE_FULLSCREEN: {
            flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
        } break;

        case WINDOW_MODE_BORDERLESS: {
            flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
        } break;

        default: {
            SDL_Log("Unsupported screen mode: %d.", Svga_ScreenMode);
        } break;
    }

    if (Svga_ScreenMode == WINDOW_MODE_WINDOWED) {
        *bounds = {0, 0, Svga_ScreenWidth, Svga_ScreenHeight};

    } else {
        if (!SDL_GetDisplayBounds(Svga_DisplayID, bounds)) {
            SDL_Log("SDL_GetDisplayBounds failed: %s.", SDL_GetError());

            *bounds = {0, 0, Svga_ScreenWidth, Svga_ScreenHeight};
        }
    }

    return flags;
}

void Svga_CorrectAspectRatio(SDL_DisplayMode* display_mode) {
    const double minimum_aspect_ratio = static_cast<double>(SVGA_DEFAULT_WIDTH) / SVGA_DEFAULT_HEIGHT;
    const double display_aspect_ratio = static_cast<double>(display_mode->w) / display_mode->h;
    double user_aspect_ratio = static_cast<double>(Svga_ScreenWidth) / Svga_ScreenHeight;

    if (Svga_ScreenHeight < SVGA_DEFAULT_HEIGHT) {
        Svga_ScreenHeight = SVGA_DEFAULT_HEIGHT;
    }

    if (user_aspect_ratio < minimum_aspect_ratio) {
        user_aspect_ratio = minimum_aspect_ratio;
    }

    if (!ResourceManager_GetSettings()->GetNumericValue("disable_ar_correction")) {
        user_aspect_ratio = display_aspect_ratio;
    }

    Svga_ScreenWidth = static_cast<double>(Svga_ScreenHeight) * user_aspect_ratio + .9;
}

bool Svga_CreateRenderer(void) {
    bool result;

    sdlGpuDevice = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, nullptr);
    if (sdlGpuDevice) {
        sdlRenderer = SDL_CreateGPURenderer(sdlGpuDevice, sdlWindow);
        if (!sdlRenderer) {
            SDL_DestroyGPUDevice(sdlGpuDevice);
            sdlGpuDevice = nullptr;
        }
    }

    if (!sdlRenderer) {
        sdlRenderer = SDL_CreateRenderer(sdlWindow, nullptr);
    }

    if (sdlRenderer) {
        // Disable VSync to prevent blocking the game loop.
        if (!SDL_SetRenderVSync(sdlRenderer, 0)) {
            SDL_Log("SDL_SetRenderVSync failed: %s.", SDL_GetError());
        }

        if (!SDL_SetRenderLogicalPresentation(sdlRenderer, Svga_ScreenWidth, Svga_ScreenHeight,
                                              SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
            SDL_Log("SDL_SetRenderLogicalPresentation failed: %s.", SDL_GetError());
        }

        if (!SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, SDL_ALPHA_OPAQUE)) {
            SDL_Log("SDL_SetRenderDrawColor failed: %s.", SDL_GetError());
        }

        result = true;

    } else {
        SDL_Log("SDL_CreateRenderer failed: %s.", SDL_GetError());

        result = false;
    }

    return result;
}

bool Svga_CreateTexture(void) {
    bool result = false;

    Svga_GpuPaletteEnabled = false;
    Svga_GpuPaletteActive = false;
    Svga_GpuPaletteUniformDirty = false;
    Svga_AlphaMaskNeedsFullUpload = false;

    if (sdlGpuDevice && sdlRenderer) {
        sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STREAMING,
                                       Svga_ScreenWidth, Svga_ScreenHeight);
        sdlAlphaMaskTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_INDEX8, SDL_TEXTUREACCESS_STREAMING,
                                                Svga_ScreenWidth, Svga_ScreenHeight);

        SDL_GPUShaderCreateInfo shader_info;
        SDL_zero(shader_info);
        shader_info.code = kPaletteLookupDxil;
        shader_info.code_size = kPaletteLookupDxilSize;
        shader_info.entrypoint = "main";
        shader_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        shader_info.num_samplers = 2;
        shader_info.num_uniform_buffers = 1;
        sdlPaletteShader = SDL_CreateGPUShader(sdlGpuDevice, &shader_info);

        SDL_GPUSamplerCreateInfo sampler_info;
        SDL_zero(sampler_info);
        sampler_info.min_filter = SDL_GPU_FILTER_NEAREST;
        sampler_info.mag_filter = SDL_GPU_FILTER_NEAREST;
        sampler_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        sdlAlphaSampler = SDL_CreateGPUSampler(sdlGpuDevice, &sampler_info);

        SDL_GPUTexture* alpha_gpu_tex = nullptr;
        for (auto& ov : Svga_TextOverlays) {
            if (ov.texture) {
                SDL_DestroyTexture(ov.texture);
            }
        }
        Svga_TextOverlays.clear();

        if (sdlAlphaMaskTexture) {
            alpha_gpu_tex = static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(
                SDL_GetTextureProperties(sdlAlphaMaskTexture), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
        }

        if (sdlTexture && sdlAlphaMaskTexture && alpha_gpu_tex && sdlPaletteShader && sdlAlphaSampler) {
            sdlAlphaMaskBuffer.assign(static_cast<size_t>(Svga_ScreenWidth) * static_cast<size_t>(Svga_ScreenHeight),
                                      255u);
            SDL_UpdateTexture(sdlAlphaMaskTexture, nullptr, sdlAlphaMaskBuffer.data(), Svga_ScreenWidth);
            SDL_SetTextureBlendMode(sdlTexture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(sdlTexture, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureScaleMode(sdlAlphaMaskTexture, SDL_SCALEMODE_NEAREST);
            if (auto pal = SDL_GetSurfacePalette(sdlPaletteSurface)) {
                SDL_SetTexturePalette(sdlTexture, pal);
            }

            SDL_GPUTextureSamplerBinding alpha_binding;
            SDL_zero(alpha_binding);
            alpha_binding.texture = alpha_gpu_tex;
            alpha_binding.sampler = sdlAlphaSampler;

            SDL_GPURenderStateCreateInfo rs_info;
            SDL_zero(rs_info);
            rs_info.fragment_shader = sdlPaletteShader;
            rs_info.num_sampler_bindings = 1;
            rs_info.sampler_bindings = &alpha_binding;
            sdlGpuPaletteState = SDL_CreateGPURenderState(sdlRenderer, &rs_info);
        }

        if (sdlGpuPaletteState) {
            Svga_GpuPaletteEnabled = true;
            Svga_GpuPaletteActive = true;
            Svga_GpuPaletteUniformDirty = true;
            std::memset(Svga_GpuPaletteUniform, 0, sizeof(Svga_GpuPaletteUniform));
            SDL_Log("Svga: GPU palette fragment shader enabled (%s).", SDL_GetGPUDeviceDriver(sdlGpuDevice));
            result = true;
        } else {
            SDL_Log("Svga: GPU palette shader init failed (%s), falling back to CPU conversion.", SDL_GetError());
            if (sdlAlphaSampler) {
                SDL_ReleaseGPUSampler(sdlGpuDevice, sdlAlphaSampler);
                sdlAlphaSampler = nullptr;
            }
            if (sdlPaletteShader) {
                SDL_ReleaseGPUShader(sdlGpuDevice, sdlPaletteShader);
                sdlPaletteShader = nullptr;
            }
            if (sdlAlphaMaskTexture) {
                SDL_DestroyTexture(sdlAlphaMaskTexture);
                sdlAlphaMaskTexture = nullptr;
            }
            if (sdlTexture) {
                SDL_DestroyTexture(sdlTexture);
                sdlTexture = nullptr;
            }
            sdlAlphaMaskBuffer.clear();
        }
    }

    if (!Svga_GpuPaletteEnabled) {
        sdlTexture = SDL_CreateTexture(sdlRenderer, SVGA_FRAME_PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING,
                                       Svga_ScreenWidth, Svga_ScreenHeight);
        if (sdlTexture) {
            SDL_SetTextureBlendMode(sdlTexture, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(sdlTexture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
            result = true;
        } else {
            SDL_Log("SDL_CreateTexture failed: %s.", SDL_GetError());
        }
    }

    return result;
}

int32_t Svga_Init(void) {
    if (sdl_win_init_flag) {
        return 0;
    }

    SDL_Rect bounds;
    Uint32 flags = Svga_SetupDisplayMode(&bounds);

    if ((sdlWindow = SDL_CreateWindow("M.A.X.: Mechanized Assault & Exploration", bounds.w, bounds.h, flags)) ==
        nullptr) {
        SDL_Log("SDL_CreateWindow failed: %s.", SDL_GetError());
    }

    Svga_CreateRenderer();

    sdlWindowSurface = SDL_CreateSurface(Svga_ScreenWidth, Svga_ScreenHeight, SVGA_FRAME_PIXEL_FORMAT);
    sdlPaletteSurface = SDL_CreateSurface(Svga_ScreenWidth, Svga_ScreenHeight, SDL_PIXELFORMAT_INDEX8);

    SDL_Palette* palette = SDL_CreatePalette(PALETTE_SIZE);
    if (palette) {
        SDL_SetSurfacePalette(sdlPaletteSurface, palette);
        SDL_DestroyPalette(palette);
    }

    Svga_CreateTexture();

    scr_blit = &Svga_Blit;

    scr_size.lrx = Svga_ScreenWidth - 1;
    scr_size.lry = Svga_ScreenHeight - 1;
    scr_size.ulx = 0;
    scr_size.uly = 0;

    if (!SDL_RenderClear(sdlRenderer)) {
        SDL_Log("SDL_RenderClear failed: %s.", SDL_GetError());
    }

    if (!SDL_RenderPresent(sdlRenderer)) {
        SDL_Log("SDL_RenderPresent failed: %s.", SDL_GetError());
    }

    if (sdlWindowSurface && sdlTexture && sdlPaletteSurface) {
        Renderer3D_Init(sdlGpuDevice, sdlRenderer);
        sdl_win_init_flag = 1;
        Svga_BackgroundTimer = timer_get();
        Svga_MainMapFogEnabled = (ResourceManager_GetSettings()->GetNumericValue("main_map_fog") != 0);
        Svga_MainMapFogAlpha =
            std::clamp<int32_t>(ResourceManager_GetSettings()->GetNumericValue("main_map_fog_alpha"), 20, 230);
        Svga_WidescreenSidebarsEnabled =
            (ResourceManager_GetSettings()->GetNumericValue("widescreen_sidebars") != 0);
        Svga_PresentedMapUlx = Gfx_MapWindowUlx;
        Svga_PresentedMapUly = Gfx_MapWindowUly;
        Svga_PresentedMapScale = Gfx_MapScalingFactor;

        return 0;

    } else {
        sdl_win_init_flag = 0;

        return -1;
    }
}

void Svga_Deinit(void) {
    if (sdl_win_init_flag) {
        Renderer3D_Shutdown();
        Svga_TrueColorLayers.clear();
        Svga_DialogZoomStack.clear();
        Svga_PanelOverlays.clear();
        Svga_IconOverlays.clear();
        for (auto& ov : Svga_ButtonOverlays) {
            svga_destroy_button_overlay_captions(ov);
        }
        Svga_ButtonOverlays.clear();
        for (auto& ov : Svga_ModalOverlays) {
            if (ov.texture) {
                SDL_DestroyTexture(ov.texture);
            }
        }
        Svga_ModalOverlays.clear();
        remove_bk_process(Svga_BackgroundProcess);

        if (sdlGpuPaletteState) {
            SDL_DestroyGPURenderState(sdlGpuPaletteState);
            sdlGpuPaletteState = nullptr;
        }

        if (sdlRgbaTexture) {
            SDL_DestroyTexture(sdlRgbaTexture);
            sdlRgbaTexture = nullptr;
        }
        if (sdlCoordHudTex) {
            SDL_DestroyTexture(sdlCoordHudTex);
            sdlCoordHudTex = nullptr;
        }
        if (sdlPopupHudTex) {
            SDL_DestroyTexture(sdlPopupHudTex);
            sdlPopupHudTex = nullptr;
        }

        for (auto& ov : Svga_TextOverlays) {
            if (ov.texture) {
                SDL_DestroyTexture(ov.texture);
            }
        }
        Svga_TextOverlays.clear();

        if (sdlAlphaMaskTexture) {
            SDL_DestroyTexture(sdlAlphaMaskTexture);
            sdlAlphaMaskTexture = nullptr;
        }
        sdlAlphaMaskBuffer.clear();

        if (sdlTexture) {
            SDL_DestroyTexture(sdlTexture);
            sdlTexture = nullptr;
        }

        if (sdlAlphaSampler && sdlGpuDevice) {
            SDL_ReleaseGPUSampler(sdlGpuDevice, sdlAlphaSampler);
            sdlAlphaSampler = nullptr;
        }

        if (sdlPaletteShader && sdlGpuDevice) {
            SDL_ReleaseGPUShader(sdlGpuDevice, sdlPaletteShader);
            sdlPaletteShader = nullptr;
        }

        Svga_GpuPaletteEnabled = false;
        Svga_GpuPaletteActive = false;

        if (sdlPaletteSurface) {
            SDL_DestroySurface(sdlPaletteSurface);
            sdlPaletteSurface = nullptr;
        }

        if (sdlWindowSurface) {
            SDL_DestroySurface(sdlWindowSurface);
            sdlWindowSurface = nullptr;
        }

        if (sdlRenderer) {
            SDL_DestroyRenderer(sdlRenderer);
            sdlRenderer = nullptr;
        }

        if (sdlGpuDevice) {
            SDL_DestroyGPUDevice(sdlGpuDevice);
            sdlGpuDevice = nullptr;
        }

        if (sdlWindow) {
            SDL_DestroyWindow(sdlWindow);
            sdlWindow = nullptr;
        }

        sdl_win_init_flag = 0;
    }
}

// Stage 1: Copy INDEX8 buffer to palette surface.
static inline void svga_stage_index8_to_palette(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX,
                                                uint32_t subY, uint32_t subW, uint32_t subH, uint32_t dstX,
                                                uint32_t dstY) {
    buf_to_buf(&srcBuf[subX + srcW * subY], subW, subH, srcW,
               &((uint8_t*)sdlPaletteSurface->pixels)[dstX + sdlPaletteSurface->pitch * dstY],
               sdlPaletteSurface->pitch);
}

static inline void svga_update_alpha_mask_for_rect(const SDL_Rect* bounds) {
    const int32_t bx0 = std::max(0, bounds->x);
    const int32_t by0 = std::max(0, bounds->y);
    const int32_t bx1 = std::min(Svga_ScreenWidth, bounds->x + bounds->w);
    const int32_t by1 = std::min(Svga_ScreenHeight, bounds->y + bounds->h);
    if (bx0 >= bx1 || by0 >= by1) {
        return;
    }

    for (int32_t y = by0; y < by1; ++y) {
        std::memset(&sdlAlphaMaskBuffer[static_cast<size_t>(y) * Svga_ScreenWidth + bx0], 255u,
                    static_cast<size_t>(bx1 - bx0));
    }

    if (Svga_TrueColorLayers.empty()) {
        return;
    }

    for (size_t layer_idx = 0; layer_idx < Svga_TrueColorLayers.size(); ++layer_idx) {
        const auto& layer = Svga_TrueColorLayers[layer_idx];
        const int32_t x0 = std::max(bx0, layer.dst_x);
        const int32_t y0 = std::max(by0, layer.dst_y);
        const int32_t x1 = std::min(bx1, layer.dst_x + std::min(layer.dst_w, layer.bg_w));
        const int32_t y1 = std::min(by1, layer.dst_y + std::min(layer.dst_h, layer.bg_h));
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }

        bool fully_excluded = false;
        bool any_exclude_overlap = false;
        for (const auto& ex : layer.exclude_rects) {
            if (x0 >= ex.ulx && (x1 - 1) <= ex.lrx && y0 >= ex.uly && (y1 - 1) <= ex.lry) {
                fully_excluded = true;
                break;
            }
            if (x0 <= ex.lrx && (x1 - 1) >= ex.ulx && y0 <= ex.lry && (y1 - 1) >= ex.uly) {
                any_exclude_overlap = true;
            }
        }
        if (fully_excluded) {
            continue;
        }

        bool any_later_overlap = false;
        for (size_t later_idx = layer_idx + 1; later_idx < Svga_TrueColorLayers.size(); ++later_idx) {
            const auto& later = Svga_TrueColorLayers[later_idx];
            const int32_t lx1 = later.dst_x + std::min(later.dst_w, later.bg_w);
            const int32_t ly1 = later.dst_y + std::min(later.dst_h, later.bg_h);
            if (x0 < lx1 && x1 > later.dst_x && y0 < ly1 && y1 > later.dst_y) {
                any_later_overlap = true;
                break;
            }
        }

        const uint8_t* const bg_data = layer.bg_indices.data();
        const int32_t bg_w = layer.bg_w;
        const int32_t dst_x = layer.dst_x;
        const int32_t dst_y = layer.dst_y;

        for (int32_t y = y0; y < y1; ++y) {
            const uint8_t* idx_row =
                static_cast<const uint8_t*>(sdlPaletteSurface->pixels) + y * sdlPaletteSurface->pitch + x0;
            const uint8_t* bg_row = bg_data + static_cast<size_t>(y - dst_y) * bg_w + (x0 - dst_x);
            uint8_t* alpha_row = &sdlAlphaMaskBuffer[static_cast<size_t>(y) * Svga_ScreenWidth + x0];
            const int32_t count = x1 - x0;

            if (!any_exclude_overlap && !any_later_overlap) {
                for (int32_t i = 0; i < count; ++i) {
                    if (idx_row[i] == bg_row[i]) {
                        alpha_row[i] = 0u;
                    }
                }
            } else {
                for (int32_t i = 0; i < count; ++i) {
                    const int32_t px = x0 + i;
                    bool excluded = false;
                    for (const auto& ex : layer.exclude_rects) {
                        if (px >= ex.ulx && px <= ex.lrx && y >= ex.uly && y <= ex.lry) {
                            excluded = true;
                            break;
                        }
                    }
                    if (!excluded && any_later_overlap) {
                        for (size_t later_idx = layer_idx + 1; later_idx < Svga_TrueColorLayers.size(); ++later_idx) {
                            const auto& later = Svga_TrueColorLayers[later_idx];
                            const int32_t lx1 = later.dst_x + std::min(later.dst_w, later.bg_w);
                            const int32_t ly1 = later.dst_y + std::min(later.dst_h, later.bg_h);
                            if (px >= later.dst_x && px < lx1 && y >= later.dst_y && y < ly1) {
                                excluded = true;
                                break;
                            }
                        }
                    }
                    if (!excluded && idx_row[i] == bg_row[i]) {
                        alpha_row[i] = 0u;
                    }
                }
            }
        }
    }
}

// Stage 2: Convert palette surface to RGB surface. Bounds may be extended if palette changed.
static inline void svga_stage_palette_to_rgb(SDL_Rect* bounds) {
    if (Svga_GpuPaletteEnabled) {
        const bool pal_changed = Svga_PaletteChanged;
        Svga_PaletteChanged = false;

        svga_update_alpha_mask_for_rect(bounds);

        if (!Svga_ModalOverlays.empty()) {
            for (const auto& ov : Svga_ModalOverlays) {
                SDL_Rect mbounds;
                if (pal_changed) {
                    mbounds = {ov.src_x, ov.src_y, ov.src_w, ov.src_h};
                } else {
                    const int32_t x0 = std::max(bounds->x, ov.src_x);
                    const int32_t y0 = std::max(bounds->y, ov.src_y);
                    const int32_t x1 = std::min(bounds->x + bounds->w, ov.src_x + ov.src_w);
                    const int32_t y1 = std::min(bounds->y + bounds->h, ov.src_y + ov.src_h);
                    if (x0 >= x1 || y0 >= y1) {
                        continue;
                    }
                    mbounds = {x0, y0, x1 - x0, y1 - y0};
                }

                if (!SDL_BlitSurfaceUnchecked(sdlPaletteSurface, &mbounds, sdlWindowSurface, &mbounds)) {
                    SDL_Log("SDL_BlitSurface failed: %s.", SDL_GetError());
                }

                for (int32_t y = mbounds.y; y < mbounds.y + mbounds.h; ++y) {
                    const uint8_t* alpha_row =
                        &sdlAlphaMaskBuffer[static_cast<size_t>(y) * Svga_ScreenWidth + mbounds.x];
                    uint32_t* rgb_row =
                        &static_cast<uint32_t*>(sdlWindowSurface->pixels)[y * sdlWindowSurface->w + mbounds.x];
                    for (int32_t i = 0; i < mbounds.w; ++i) {
                        if (alpha_row[i] == 0u) {
                            rgb_row[i] &= 0x00FFFFFFu;
                        }
                    }
                }
            }
        }
        return;
    }

    if (Svga_PaletteChanged) {
        Svga_PaletteChanged = false;

        bounds->x = 0;
        bounds->y = 0;
        bounds->w = sdlPaletteSurface->w;
        bounds->h = sdlPaletteSurface->h;
    }

    if (!SDL_BlitSurfaceUnchecked(sdlPaletteSurface, bounds, sdlWindowSurface, bounds)) {
        SDL_Log("SDL_BlitSurface failed: %s.", SDL_GetError());
    }

    if (!Svga_TrueColorLayers.empty()) {
        const int32_t bx0 = std::max(0, bounds->x);
        const int32_t by0 = std::max(0, bounds->y);
        const int32_t bx1 = std::min(sdlWindowSurface->w, bounds->x + bounds->w);
        const int32_t by1 = std::min(sdlWindowSurface->h, bounds->y + bounds->h);

        for (size_t layer_idx = 0; layer_idx < Svga_TrueColorLayers.size(); ++layer_idx) {
            const auto& layer = Svga_TrueColorLayers[layer_idx];
            const int32_t x0 = std::max(bx0, layer.dst_x);
            const int32_t y0 = std::max(by0, layer.dst_y);
            const int32_t x1 = std::min(bx1, layer.dst_x + std::min(layer.dst_w, layer.bg_w));
            const int32_t y1 = std::min(by1, layer.dst_y + std::min(layer.dst_h, layer.bg_h));
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }

            bool fully_excluded = false;
            bool any_exclude_overlap = false;
            for (const auto& ex : layer.exclude_rects) {
                if (x0 >= ex.ulx && (x1 - 1) <= ex.lrx && y0 >= ex.uly && (y1 - 1) <= ex.lry) {
                    fully_excluded = true;
                    break;
                }
                if (x0 <= ex.lrx && (x1 - 1) >= ex.ulx && y0 <= ex.lry && (y1 - 1) >= ex.uly) {
                    any_exclude_overlap = true;
                }
            }
            if (fully_excluded) {
                continue;
            }

            bool any_later_overlap = false;
            for (size_t later_idx = layer_idx + 1; later_idx < Svga_TrueColorLayers.size(); ++later_idx) {
                const auto& later = Svga_TrueColorLayers[later_idx];
                const int32_t lx0 = later.dst_x;
                const int32_t ly0 = later.dst_y;
                const int32_t lx1 = later.dst_x + std::min(later.dst_w, later.bg_w);
                const int32_t ly1 = later.dst_y + std::min(later.dst_h, later.bg_h);
                if (x0 < lx1 && x1 > lx0 && y0 < ly1 && y1 > ly0) {
                    any_later_overlap = true;
                    break;
                }
            }

            const uint8_t* const bg_data = layer.bg_indices.data();
            const int32_t bg_w = layer.bg_w;
            const int32_t dst_x = layer.dst_x;
            const int32_t dst_y = layer.dst_y;

            for (int32_t y = y0; y < y1; ++y) {
                const uint8_t* idx_row =
                    static_cast<const uint8_t*>(sdlPaletteSurface->pixels) + y * sdlPaletteSurface->pitch + x0;
                const uint8_t* bg_row = bg_data + static_cast<size_t>(y - dst_y) * bg_w + (x0 - dst_x);
                uint32_t* rgb_row = &static_cast<uint32_t*>(sdlWindowSurface->pixels)[y * sdlWindowSurface->w + x0];
                const int32_t count = x1 - x0;

                if (!any_exclude_overlap && !any_later_overlap) {
                    for (int32_t i = 0; i < count; ++i) {
                        if (idx_row[i] == bg_row[i]) {
                            rgb_row[i] &= 0x00FFFFFFu;
                        }
                    }
                } else {
                    for (int32_t i = 0; i < count; ++i) {
                        const int32_t px = x0 + i;
                        bool excluded = false;
                        for (const auto& ex : layer.exclude_rects) {
                            if (px >= ex.ulx && px <= ex.lrx && y >= ex.uly && y <= ex.lry) {
                                excluded = true;
                                break;
                            }
                        }
                        if (!excluded && any_later_overlap) {
                            for (size_t later_idx = layer_idx + 1; later_idx < Svga_TrueColorLayers.size(); ++later_idx) {
                                const auto& later = Svga_TrueColorLayers[later_idx];
                                const int32_t lx1 = later.dst_x + std::min(later.dst_w, later.bg_w);
                                const int32_t ly1 = later.dst_y + std::min(later.dst_h, later.bg_h);
                                if (px >= later.dst_x && px < lx1 && y >= later.dst_y && y < ly1) {
                                    excluded = true;
                                    break;
                                }
                            }
                        }
                        if (!excluded && idx_row[i] == bg_row[i]) {
                            rgb_row[i] &= 0x00FFFFFFu;
                        }
                    }
                }
            }
        }
    }
}

// Stage 3: Copy RGB surface region to texture.
static inline void svga_stage_rgb_to_texture(const SDL_Rect* bounds) {
    if (Svga_GpuPaletteEnabled) {
        if (bounds->w > 0 && bounds->h > 0) {
            if (!SDL_UpdateTexture(sdlTexture, bounds,
                                   &static_cast<const uint8_t*>(
                                       sdlPaletteSurface->pixels)[bounds->x + sdlPaletteSurface->pitch * bounds->y],
                                   sdlPaletteSurface->pitch)) {
                SDL_Log("SDL_UpdateTexture(INDEX8) failed: %s.", SDL_GetError());
            }

            if (Svga_AlphaMaskNeedsFullUpload) {
                Svga_AlphaMaskNeedsFullUpload = false;
                if (!SDL_UpdateTexture(sdlAlphaMaskTexture, nullptr, sdlAlphaMaskBuffer.data(), Svga_ScreenWidth)) {
                    SDL_Log("SDL_UpdateTexture(AlphaMask full) failed: %s.", SDL_GetError());
                }
            } else if (!Svga_TrueColorLayers.empty()) {
                if (!SDL_UpdateTexture(
                        sdlAlphaMaskTexture, bounds,
                        &sdlAlphaMaskBuffer[static_cast<size_t>(bounds->y) * Svga_ScreenWidth + bounds->x],
                        Svga_ScreenWidth)) {
                    SDL_Log("SDL_UpdateTexture(AlphaMask) failed: %s.", SDL_GetError());
                }
            }
        }
        Svga_GpuPaletteActive = true;
        return;
    }

    Uint32* source_pixels = &((Uint32*)sdlWindowSurface->pixels)[bounds->x + sdlWindowSurface->w * bounds->y];
    void* target_pixels = nullptr;
    int32_t target_pitch = 0;

    if (SDL_LockTexture(sdlTexture, bounds, &target_pixels, &target_pitch)) {
        for (int32_t h = 0; h < bounds->h; ++h) {
            SDL_memcpy(target_pixels, source_pixels, bounds->w * sizeof(Uint32));
            source_pixels += sdlWindowSurface->w;
            target_pixels = &(static_cast<Uint32*>(target_pixels)[target_pitch / sizeof(Uint32)]);
        }

        SDL_UnlockTexture(sdlTexture);

    } else {
        SDL_Log("SDL_LockTexture failed: %s.", SDL_GetError());
    }
}

// Stage 4: Mark render as dirty (actual rendering happens in BackgroundProcess).
static inline void svga_stage_render(void) { Svga_RenderDirty = true; }

static inline void svga_snapshot_map_scroll_if_overlaps(const SDL_Rect* bounds) {
    if (!bounds || GameManager_GameState < GAME_STATE_8_IN_GAME || Gfx_MapScalingFactor <= 0) {
        return;
    }
    WindowInfo* map_win = WindowManager_GetWindow(WINDOW_MAIN_MAP);
    if (!map_win) {
        return;
    }
    const int32_t bx2 = bounds->x + bounds->w;
    const int32_t by2 = bounds->y + bounds->h;
    if (bounds->x <= map_win->window.lrx && bx2 > map_win->window.ulx && bounds->y <= map_win->window.lry &&
        by2 > map_win->window.uly) {
        Svga_PresentedMapUlx = Gfx_MapWindowUlx;
        Svga_PresentedMapUly = Gfx_MapWindowUly;
        Svga_PresentedMapScale = Gfx_MapScalingFactor;
    }
}

void Svga_Blit(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
               uint32_t subH, uint32_t dstX, uint32_t dstY) {
    SDL_assert(sdlPaletteSurface && SDL_BYTESPERPIXEL(sdlPaletteSurface->format) == sizeof(uint8_t));

    const Uint64 t0 = SDL_GetTicksNS();
    const bool pal_changed = Svga_PaletteChanged;

    svga_stage_index8_to_palette(srcBuf, srcW, srcH, subX, subY, subW, subH, dstX, dstY);

    SDL_Rect bounds = {static_cast<int32_t>(dstX), static_cast<int32_t>(dstY), static_cast<int32_t>(subW),
                       static_cast<int32_t>(subH)};

    svga_snapshot_map_scroll_if_overlaps(&bounds);
    svga_stage_palette_to_rgb(&bounds);
    svga_stage_rgb_to_texture(&bounds);
    svga_stage_render();

    const Uint64 dt_ns = SDL_GetTicksNS() - t0;
    if (dt_ns >= 8000000ULL) {
        SDL_Log("Perf: Svga_Blit %.2f ms (bounds=%dx%d, pal_changed=%d)",
                static_cast<double>(dt_ns) / 1000000.0, bounds.w, bounds.h, pal_changed ? 1 : 0);
    }
}

void Svga_BlitIndex8ToRGB(uint8_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
                          uint32_t subH, uint32_t dstX, uint32_t dstY) {
    SDL_assert(sdlPaletteSurface && SDL_BYTESPERPIXEL(sdlPaletteSurface->format) == sizeof(uint8_t));

    const Uint64 t0 = SDL_GetTicksNS();
    const bool pal_changed = Svga_PaletteChanged;

    svga_stage_index8_to_palette(srcBuf, srcW, srcH, subX, subY, subW, subH, dstX, dstY);

    SDL_Rect bounds = {static_cast<int32_t>(dstX), static_cast<int32_t>(dstY), static_cast<int32_t>(subW),
                       static_cast<int32_t>(subH)};

    svga_snapshot_map_scroll_if_overlaps(&bounds);
    svga_stage_palette_to_rgb(&bounds);

    const Uint64 dt_ns = SDL_GetTicksNS() - t0;
    if (dt_ns >= 8000000ULL) {
        SDL_Log("Perf: Svga_BlitIndex8ToRGB %.2f ms (bounds=%dx%d, pal_changed=%d)",
                static_cast<double>(dt_ns) / 1000000.0, bounds.w, bounds.h, pal_changed ? 1 : 0);
    }
}

void Svga_BlitRGBA(uint32_t* srcBuf, uint32_t srcW, uint32_t srcH, uint32_t subX, uint32_t subY, uint32_t subW,
                   uint32_t subH, uint32_t dstX, uint32_t dstY, uint32_t finalizeX, uint32_t finalizeY,
                   uint32_t finalizeW, uint32_t finalizeH) {
    SDL_assert(sdlWindowSurface);

    uint32_t* src = &srcBuf[subX + srcW * subY];
    uint32_t* dst = &((uint32_t*)sdlWindowSurface->pixels)[dstX + sdlWindowSurface->w * dstY];
    const uint32_t dst_pitch = sdlWindowSurface->w;

    for (uint32_t y = 0; y < subH; ++y) {
        for (uint32_t x = 0; x < subW; ++x) {
            uint32_t pixel = src[x];
            uint8_t alpha = (pixel >> 24) & 0xFF;

            if (alpha != 0) {
                dst[x] = pixel;
            }
        }

        src += srcW;
        dst += dst_pitch;
    }

    // Finalize the full frame region (not just the overlay region)
    SDL_Rect bounds = {static_cast<int32_t>(finalizeX), static_cast<int32_t>(finalizeY),
                       static_cast<int32_t>(finalizeW), static_cast<int32_t>(finalizeH)};

    if (Svga_GpuPaletteEnabled) {
        if (!sdlRgbaTexture) {
            sdlRgbaTexture = SDL_CreateTexture(sdlRenderer, SVGA_FRAME_PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING,
                                               Svga_ScreenWidth, Svga_ScreenHeight);
            if (sdlRgbaTexture) {
                SDL_SetTextureBlendMode(sdlRgbaTexture, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(sdlRgbaTexture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
            }
        }
        if (sdlRgbaTexture && bounds.w > 0 && bounds.h > 0) {
            if (!SDL_BlitSurfaceUnchecked(sdlPaletteSurface, &bounds, sdlWindowSurface, &bounds)) {
                SDL_Log("SDL_BlitSurface(Movie) failed: %s.", SDL_GetError());
            }

            uint32_t* msrc = &srcBuf[subX + srcW * subY];
            uint32_t* mdst = &((uint32_t*)sdlWindowSurface->pixels)[dstX + sdlWindowSurface->w * dstY];
            const uint32_t mdst_pitch = sdlWindowSurface->w;
            for (uint32_t y = 0; y < subH; ++y) {
                for (uint32_t x = 0; x < subW; ++x) {
                    const uint32_t pixel = msrc[x];
                    if (((pixel >> 24) & 0xFF) != 0) {
                        mdst[x] = pixel;
                    }
                }
                msrc += srcW;
                mdst += mdst_pitch;
            }

            if (!SDL_UpdateTexture(
                    sdlRgbaTexture, &bounds,
                    &static_cast<const uint32_t*>(sdlWindowSurface->pixels)[bounds.x + sdlWindowSurface->w * bounds.y],
                    sdlWindowSurface->pitch)) {
                SDL_Log("SDL_UpdateTexture(RGBA) failed: %s.", SDL_GetError());
            }
        }
        Svga_GpuPaletteActive = false;
        svga_stage_render();
        return;
    }

    svga_stage_rgb_to_texture(&bounds);
    svga_stage_render();
}

void Svga_BlitFinalize(uint32_t dstX, uint32_t dstY, uint32_t width, uint32_t height) {
    SDL_Rect bounds = {static_cast<int32_t>(dstX), static_cast<int32_t>(dstY), static_cast<int32_t>(width),
                       static_cast<int32_t>(height)};

    svga_stage_rgb_to_texture(&bounds);
    svga_stage_render();
}

/* A reset of the render device frees the texture, and a loss frees the renderer as well. Both are made again, and the
 * new texture gets the whole picture, which the window surface still holds.
 */
bool Svga_RestoreRenderer(bool device_lost) {
    bool result;

    if (sdlGpuPaletteState && sdlRenderer) {
        SDL_DestroyGPURenderState(sdlGpuPaletteState);
        sdlGpuPaletteState = nullptr;
    }
    if (sdlAlphaSampler && sdlGpuDevice) {
        SDL_ReleaseGPUSampler(sdlGpuDevice, sdlAlphaSampler);
        sdlAlphaSampler = nullptr;
    }
    if (sdlPaletteShader && sdlGpuDevice) {
        SDL_ReleaseGPUShader(sdlGpuDevice, sdlPaletteShader);
        sdlPaletteShader = nullptr;
    }
    if (sdlAlphaMaskTexture) {
        SDL_DestroyTexture(sdlAlphaMaskTexture);
        sdlAlphaMaskTexture = nullptr;
    }
    if (sdlTexture) {
        SDL_DestroyTexture(sdlTexture);
        sdlTexture = nullptr;
    }

    if (device_lost) {
        if (sdlRenderer) {
            SDL_DestroyRenderer(sdlRenderer);
            sdlRenderer = nullptr;
        }
        if (sdlGpuDevice) {
            SDL_DestroyGPUDevice(sdlGpuDevice);
            sdlGpuDevice = nullptr;
        }

        result = Svga_CreateRenderer();

    } else {
        result = true;
    }

    if (result) {
        result = Svga_CreateTexture();
    }

    if (result) {
        SDL_Rect bounds = {0, 0, sdlWindowSurface->w, sdlWindowSurface->h};

        svga_stage_rgb_to_texture(&bounds);
        svga_stage_render();
    }

    return result;
}

static void svga_render_button_overlay(const SvgaButtonOverlay& ov, float origin_x, float origin_y, float off_x,
                                       float off_y, float scale_x, float scale_y, uint8_t fade) {
    SDL_Texture* tex = nullptr;
    if (ov.is_disabled) {
        tex = ov.is_down ? (ov.down_disabled_tex ? ov.down_disabled_tex : ov.up_disabled_tex) : ov.up_disabled_tex;
    }
    if (!tex) {
        tex = ov.is_down ? ov.down_tex : ov.up_tex;
    }
    SDL_Texture* cap = ov.is_down ? ov.caption_down_tex : ov.caption_up_tex;
    if ((tex || cap || ov.icon_tex) && ov.dst.w > 0.0f && ov.dst.h > 0.0f) {
        const SDL_FRect dst = {
            origin_x + (ov.dst.x - off_x) * scale_x,
            origin_y + (ov.dst.y - off_y) * scale_y,
            ov.dst.w * scale_x,
            ov.dst.h * scale_y,
        };
        if (tex) {
            SDL_SetTextureColorMod(tex, fade, fade, fade);
            SDL_RenderTexture(sdlRenderer, tex, nullptr, &dst);
        }
        if (ov.icon_tex && ov.icon_dst.w > 0.0f && ov.icon_dst.h > 0.0f) {
            const float y_shift = ov.is_down ? 1.0f : 0.0f;
            const SDL_FRect idst = {
                origin_x + (ov.icon_dst.x - off_x) * scale_x,
                origin_y + (ov.icon_dst.y + y_shift - off_y) * scale_y,
                ov.icon_dst.w * scale_x,
                ov.icon_dst.h * scale_y,
            };
            SDL_SetTextureColorMod(ov.icon_tex, fade, fade, fade);
            SDL_RenderTexture(sdlRenderer, ov.icon_tex, nullptr, &idst);
        }
        if (cap) {
            SDL_SetTextureColorMod(cap, fade, fade, fade);
            SDL_RenderTexture(sdlRenderer, cap, nullptr, &dst);
        }
    }
}

static void svga_render_main_map_fog(uint8_t fade) {
    const int32_t map_scale = (Svga_PresentedMapScale > 0) ? Svga_PresentedMapScale : Gfx_MapScalingFactor;
    const int32_t map_ulx = (Svga_PresentedMapScale > 0) ? Svga_PresentedMapUlx : Gfx_MapWindowUlx;
    const int32_t map_uly = (Svga_PresentedMapScale > 0) ? Svga_PresentedMapUly : Gfx_MapWindowUly;

    if (!Svga_MainMapFogEnabled || GameManager_AllVisible || GameManager_GameState < GAME_STATE_8_IN_GAME ||
        GameManager_PlayerTeam >= PLAYER_TEAM_MAX || map_scale <= 0) {
        return;
    }

    const auto& heat_map = UnitsManager_TeamInfo[GameManager_PlayerTeam].heat_map;
    if (!heat_map) {
        return;
    }

    const int32_t map_w = ResourceManager_MapSize.x;
    const int32_t map_h = ResourceManager_MapSize.y;
    if (map_w <= 0 || map_h <= 0) {
        return;
    }

    WindowInfo* map_win = WindowManager_GetWindow(WINDOW_MAIN_MAP);
    if (!map_win) {
        return;
    }

    const int32_t win_w = map_win->window.lrx - map_win->window.ulx + 1;
    const int32_t win_h = map_win->window.lry - map_win->window.uly + 1;
    if (win_w <= 0 || win_h <= 0) {
        return;
    }

    const int64_t tile_denom = static_cast<int64_t>(GFX_MAP_TILE_SIZE) * static_cast<int64_t>(GFX_SCALE_DENOMINATOR);
    const int32_t tx_min = std::clamp<int32_t>(
        static_cast<int32_t>((static_cast<int64_t>(map_ulx) * map_scale) / tile_denom), 0, map_w - 1);
    const int32_t tx_max = std::clamp<int32_t>(
        static_cast<int32_t>((static_cast<int64_t>(map_ulx + win_w) * map_scale) / tile_denom), 0, map_w - 1);
    const int32_t ty_min = std::clamp<int32_t>(
        static_cast<int32_t>((static_cast<int64_t>(map_uly) * map_scale) / tile_denom), 0, map_h - 1);
    const int32_t ty_max = std::clamp<int32_t>(
        static_cast<int32_t>((static_cast<int64_t>(map_uly + win_h) * map_scale) / tile_denom), 0, map_h - 1);

    const auto& cells = heat_map->GetCells();
    if (cells.size() < static_cast<size_t>(map_w) * static_cast<size_t>(map_h)) {
        return;
    }

    const SDL_Rect clip = {map_win->window.ulx, map_win->window.uly, win_w, win_h};
    SDL_SetRenderClipRect(sdlRenderer, &clip);
    SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
    const Uint8 alpha =
        static_cast<Uint8>((static_cast<uint32_t>(Svga_MainMapFogAlpha) * static_cast<uint32_t>(fade)) / 255u);
    const SDL_Rect clip_rect = {map_win->window.ulx, map_win->window.uly, win_w, win_h};
    SDL_SetRenderClipRect(sdlRenderer, &clip_rect);
    SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, alpha);

    static const uint8_t kFogExcludedWindows[] = {
        WINDOW_ENDTURN_BUTTON,      WINDOW_TURN_COUNTER_DISPLAY, WINDOW_TURN_TIMER_DISPLAY,
        WINDOW_COORDINATES_DISPLAY, WINDOW_UNIT_DESCRIPTION_DISPLAY, WINDOW_MESSAGE_BOX,
        WINDOW_POPUP_BUTTONS,
    };
    std::vector<SDL_FRect> exclusions;
    exclusions.reserve(sizeof(kFogExcludedWindows) / sizeof(kFogExcludedWindows[0]));
    for (uint8_t eid : kFogExcludedWindows) {
        WindowInfo* ew = WindowManager_GetWindow(eid);
        if (ew && ew->window.ulx >= 0 && ew->window.uly >= 0 && ew->window.lrx > ew->window.ulx &&
            ew->window.lry > ew->window.uly) {
            exclusions.push_back({static_cast<float>(ew->window.ulx), static_cast<float>(ew->window.uly),
                                  static_cast<float>(ew->window.lrx - ew->window.ulx + 1),
                                  static_cast<float>(ew->window.lry - ew->window.uly + 1)});
        }
    }

    auto fill_excluding = [&](auto& self, float fx0, float fy0, float fx1, float fy1, size_t idx) -> void {
        if (fx1 <= fx0 || fy1 <= fy0) {
            return;
        }
        while (idx < exclusions.size()) {
            const SDL_FRect& ex = exclusions[idx++];
            const float ex1 = ex.x + ex.w;
            const float ey1 = ex.y + ex.h;
            if (fx0 < ex1 && fx1 > ex.x && fy0 < ey1 && fy1 > ex.y) {
                if (fy0 < ex.y) {
                    self(self, fx0, fy0, fx1, ex.y, idx);
                }
                if (fy1 > ey1) {
                    self(self, fx0, ey1, fx1, fy1, idx);
                }
                const float mid_y0 = std::max(fy0, ex.y);
                const float mid_y1 = std::min(fy1, ey1);
                if (fx0 < ex.x) {
                    self(self, fx0, mid_y0, ex.x, mid_y1, idx);
                }
                if (fx1 > ex1) {
                    self(self, ex1, mid_y0, fx1, mid_y1, idx);
                }
                return;
            }
        }
        const SDL_FRect rect = {fx0, fy0, fx1 - fx0, fy1 - fy0};
        SDL_RenderFillRect(sdlRenderer, &rect);
    };

    auto tile_to_x = [&](int32_t tx) -> float {
        const int32_t px = static_cast<int32_t>((static_cast<int64_t>(tx) * tile_denom) / map_scale) - map_ulx;
        return static_cast<float>(map_win->window.ulx + px);
    };
    auto tile_to_y = [&](int32_t ty) -> float {
        const int32_t py = static_cast<int32_t>((static_cast<int64_t>(ty) * tile_denom) / map_scale) - map_uly;
        return static_cast<float>(map_win->window.uly + py);
    };

    for (int32_t ty = ty_min; ty <= ty_max; ++ty) {
        const float y0 = tile_to_y(ty);
        const float y1 = tile_to_y(ty + 1);
        const float h = y1 - y0;
        if (h <= 0.0f) {
            continue;
        }

        int32_t tx = tx_min;
        while (tx <= tx_max) {
            while (tx <= tx_max && cells[static_cast<size_t>(ty) * map_w + tx].complete != 0) {
                ++tx;
            }
            if (tx > tx_max) {
                break;
            }
            const int32_t run_start = tx;
            while (tx <= tx_max && cells[static_cast<size_t>(ty) * map_w + tx].complete == 0) {
                ++tx;
            }
            const float x0 = tile_to_x(run_start);
            const float x1 = tile_to_x(tx);
            if (x1 > x0) {
                if (exclusions.empty()) {
                    const SDL_FRect rect = {x0, y0, x1 - x0, h};
                    SDL_RenderFillRect(sdlRenderer, &rect);
                } else {
                    fill_excluding(fill_excluding, x0, y0, x1, y1, 0);
                }
            }
        }
    }

    SDL_SetRenderClipRect(sdlRenderer, nullptr);
}

void Svga_BackgroundProcess(void) {
    uint32_t elapsed = timer_elapsed_time(Svga_BackgroundTimer);
    bool should_present = Svga_RenderDirty || elapsed >= TIMER_FPS_TO_MS(Svga_DisplayRefreshRate);

    if (should_present) {
        const Uint64 t_bg_start = SDL_GetTicksNS();
        Svga_BackgroundTimer = timer_get();
        Svga_RenderDirty = false;

        SDL_FRect zoom_src;
        SDL_FRect zoom_dst;
        const bool use_zoom = Svga_GetMenuZoomRects(&zoom_src, &zoom_dst);

        if (use_zoom || !Svga_TrueColorLayers.empty() || !Svga_PanelOverlays.empty() || !Svga_ButtonOverlays.empty()) {
            SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
            SDL_RenderClear(sdlRenderer);
        }

        const bool suppress_sidebars = !Svga_DialogZoomStack.empty() && Svga_DialogZoomStack.back().suppress_sidebars;
        if (use_zoom && zoom_dst.x > 0.0f && !suppress_sidebars && Svga_WidescreenSidebarsEnabled) {
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float win_h = static_cast<float>(Svga_ScreenHeight);
            const SDL_FRect left_bar = {0.0f, 0.0f, zoom_dst.x, win_h};
            const float right_x = zoom_dst.x + zoom_dst.w;
            const SDL_FRect right_bar = {right_x, 0.0f, static_cast<float>(Svga_ScreenWidth) - right_x, win_h};

            auto render_sidebar = [&](const char* filename, const SDL_FRect& dst) {
                if (dst.w <= 0.0f || dst.h <= 0.0f) {
                    return;
                }
                SDL_Texture* tex = CustomAssets_GetNamedTexture("ui_big", filename);
                if (!tex) {
                    return;
                }
                float tex_w = 0.0f;
                float tex_h = 0.0f;
                SDL_GetTextureSize(tex, &tex_w, &tex_h);
                if (tex_w <= 0.0f || tex_h <= 0.0f) {
                    return;
                }
                const float dst_aspect = dst.w / dst.h;
                const float tex_aspect = tex_w / tex_h;
                SDL_FRect src = {0.0f, 0.0f, tex_w, tex_h};
                if (tex_aspect > dst_aspect) {
                    src.w = tex_h * dst_aspect;
                    src.x = (tex_w - src.w) * 0.5f;
                } else {
                    src.h = tex_w / dst_aspect;
                    src.y = (tex_h - src.h) * 0.5f;
                }
                SDL_SetTextureColorMod(tex, fade, fade, fade);
                SDL_RenderTexture(sdlRenderer, tex, &src, &dst);
            };

            render_sidebar("SIDEBAR_L.png", left_bar);
            render_sidebar("SIDEBAR_R.png", right_bar);
        }

        if (!Svga_TrueColorLayers.empty()) {
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float scale_x = use_zoom ? (zoom_dst.w / zoom_src.w) : 1.0f;
            const float scale_y = use_zoom ? (zoom_dst.h / zoom_src.h) : 1.0f;

            for (const auto& layer : Svga_TrueColorLayers) {
                const bool is_modal_layer = std::any_of(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                                                        [&layer](const SvgaModalOverlay& ov) {
                                                            return ov.win_id == layer.win_id;
                                                        });
                if (is_modal_layer) {
                    continue;
                }
                if (layer.texture) {
                    if (use_zoom && layer.is_3slice) {
                        continue;
                    }
                    SDL_SetTextureColorMod(layer.texture, fade, fade, fade);
                    if (layer.is_3slice) {
                        float tex_w = 0.0f;
                        float tex_h = 0.0f;
                        SDL_GetTextureSize(layer.texture, &tex_w, &tex_h);
                        const float src_l_w = tex_w * (180.0f / static_cast<float>(SVGA_DEFAULT_WIDTH));
                        const float src_r_w = tex_w * (19.0f / static_cast<float>(SVGA_DEFAULT_WIDTH));
                        const float src_m_w = tex_w - src_l_w - src_r_w;

                        const float dst_l_w = static_cast<float>(layer.left_dst_w);
                        const float dst_r_w = static_cast<float>(layer.right_dst_w);
                        const float dst_m_w = static_cast<float>(layer.dst_w) - dst_l_w - dst_r_w;
                        const float dst_h = static_cast<float>(layer.dst_h);

                        const SDL_FRect s0 = {0.0f, 0.0f, src_l_w, tex_h};
                        const SDL_FRect d0 = {0.0f, 0.0f, dst_l_w, dst_h};
                        SDL_RenderTexture(sdlRenderer, layer.texture, &s0, &d0);

                        const SDL_FRect s1 = {src_l_w, 0.0f, src_m_w, tex_h};
                        const SDL_FRect d1 = {dst_l_w, 0.0f, dst_m_w, dst_h};
                        SDL_RenderTexture(sdlRenderer, layer.texture, &s1, &d1);

                        const SDL_FRect s2 = {src_l_w + src_m_w, 0.0f, src_r_w, tex_h};
                        const SDL_FRect d2 = {dst_l_w + dst_m_w, 0.0f, dst_r_w, dst_h};
                        SDL_RenderTexture(sdlRenderer, layer.texture, &s2, &d2);
                    } else {
                        SDL_FRect dst = {static_cast<float>(layer.dst_x), static_cast<float>(layer.dst_y),
                                         static_cast<float>(layer.dst_w), static_cast<float>(layer.dst_h)};
                        bool rendered_widescreen = false;
                        if (layer.allow_fullscreen_widescreen) {
                            float tex_w = 0.0f;
                            float tex_h = 0.0f;
                            SDL_GetTextureSize(layer.texture, &tex_w, &tex_h);
                            if (tex_h > 0.0f && (tex_w / tex_h) > 1.4f) {
                                const float screen_w = static_cast<float>(Svga_ScreenWidth);
                                const float screen_h = static_cast<float>(Svga_ScreenHeight);
                                const float tex_aspect = tex_w / tex_h;
                                const float screen_aspect = screen_w / screen_h;
                                if (tex_aspect > screen_aspect) {
                                    dst.w = screen_w;
                                    dst.h = screen_w / tex_aspect;
                                    dst.x = 0.0f;
                                    dst.y = (screen_h - dst.h) * 0.5f;
                                } else {
                                    dst.h = screen_h;
                                    dst.w = screen_h * tex_aspect;
                                    dst.x = (screen_w - dst.w) * 0.5f;
                                    dst.y = 0.0f;
                                }
                                rendered_widescreen = true;
                            }
                        }
                        if (!rendered_widescreen && use_zoom) {
                            dst.x = zoom_dst.x + (dst.x - zoom_src.x) * scale_x;
                            dst.y = zoom_dst.y + (dst.y - zoom_src.y) * scale_y;
                            dst.w *= scale_x;
                            dst.h *= scale_y;
                        }
                        SDL_RenderTexture(sdlRenderer, layer.texture, layer.has_src ? &layer.src : nullptr, &dst);
                    }
                }
            }
        }

        auto render_button_overlays = [&]() {
            if (Svga_ButtonOverlays.empty()) {
                return;
            }
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float scale_x = use_zoom ? (zoom_dst.w / zoom_src.w) : 1.0f;
            const float scale_y = use_zoom ? (zoom_dst.h / zoom_src.h) : 1.0f;
            const int32_t active_zoom_win =
                (use_zoom && !Svga_DialogZoomStack.empty()) ? Svga_DialogZoomStack.back().win_id : -1;

            for (const auto& ov : Svga_ButtonOverlays) {
                const bool is_modal_btn = std::any_of(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                                                      [&ov](const SvgaModalOverlay& m) { return m.win_id == ov.win_id; });
                if (is_modal_btn) {
                    continue;
                }

                if (use_zoom) {
                    if (active_zoom_win >= 0) {
                        if (ov.win_id != active_zoom_win) {
                            continue;
                        }
                    } else {
                        const bool is_hud_btn =
                            std::any_of(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                                        [&ov](const SvgaTrueColorLayer& l) {
                                            return l.win_id == ov.win_id && l.is_3slice;
                                        });
                        if (is_hud_btn) {
                            continue;
                        }
                    }
                }

                const bool covered_by_newer_layer =
                    std::any_of(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                                [&ov](const SvgaTrueColorLayer& l) {
                                    return l.win_id > ov.win_id && !l.is_3slice &&
                                           ov.dst.x < static_cast<float>(l.dst_x + l.dst_w) &&
                                           (ov.dst.x + ov.dst.w) > static_cast<float>(l.dst_x) &&
                                           ov.dst.y < static_cast<float>(l.dst_y + l.dst_h) &&
                                           (ov.dst.y + ov.dst.h) > static_cast<float>(l.dst_y);
                                });
                if (covered_by_newer_layer) {
                    continue;
                }

                svga_render_button_overlay(ov, use_zoom ? zoom_dst.x : 0.0f, use_zoom ? zoom_dst.y : 0.0f,
                                           use_zoom ? zoom_src.x : 0.0f, use_zoom ? zoom_src.y : 0.0f,
                                           use_zoom ? scale_x : 1.0f, use_zoom ? scale_y : 1.0f, fade);
            }
        };

        if (use_zoom) {
            render_button_overlays();
        }

        auto render_panel_overlays = [&](bool above) {
            if (Svga_PanelOverlays.empty()) {
                return;
            }
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float scale_x = (use_zoom && zoom_src.w > 0.0f) ? (zoom_dst.w / zoom_src.w) : 1.0f;
            const float scale_y = (use_zoom && zoom_src.h > 0.0f) ? (zoom_dst.h / zoom_src.h) : 1.0f;
            for (const auto& ov : Svga_PanelOverlays) {
                if (ov.above_sdl_texture == above && ov.texture && ov.dst.w > 0.0f && ov.dst.h > 0.0f) {
                    SDL_FRect dst = ov.dst;
                    if (use_zoom) {
                        dst.x = zoom_dst.x + (dst.x - zoom_src.x) * scale_x;
                        dst.y = zoom_dst.y + (dst.y - zoom_src.y) * scale_y;
                        dst.w *= scale_x;
                        dst.h *= scale_y;
                    }
                    SDL_SetTextureColorMod(ov.texture, fade, fade, fade);
                    SDL_RenderTexture(sdlRenderer, ov.texture, &ov.src, &dst);
                }
            }
        };

        render_panel_overlays(false);

        // Ensure the current texture state is rendered before presenting
        if (Svga_GpuPaletteEnabled && Svga_GpuPaletteActive && sdlGpuPaletteState) {
            if (Svga_GpuPaletteUniformDirty) {
                SDL_SetGPURenderStateFragmentUniforms(sdlGpuPaletteState, 0, Svga_GpuPaletteUniform,
                                                      sizeof(Svga_GpuPaletteUniform));
                Svga_GpuPaletteUniformDirty = false;
            }
            SDL_SetGPURenderState(sdlRenderer, sdlGpuPaletteState);
            if (!SDL_RenderTexture(sdlRenderer, sdlTexture, use_zoom ? &zoom_src : nullptr,
                                   use_zoom ? &zoom_dst : nullptr)) {
                SDL_Log("SDL_RenderTexture failed: %s.", SDL_GetError());
            }
            SDL_SetGPURenderState(sdlRenderer, nullptr);
        } else if (Svga_GpuPaletteEnabled && !Svga_GpuPaletteActive && sdlRgbaTexture) {
            if (!SDL_RenderTexture(sdlRenderer, sdlRgbaTexture, use_zoom ? &zoom_src : nullptr,
                                   use_zoom ? &zoom_dst : nullptr)) {
                SDL_Log("SDL_RenderTexture(RGBA) failed: %s.", SDL_GetError());
            }
        } else {
            if (!SDL_RenderTexture(sdlRenderer, sdlTexture, use_zoom ? &zoom_src : nullptr,
                                   use_zoom ? &zoom_dst : nullptr)) {
                SDL_Log("SDL_RenderTexture failed: %s.", SDL_GetError());
            }
        }

        if (GameManager_GameState < GAME_STATE_8_IN_GAME) {
            Renderer3D_ResetWorld();
        }
        if (!use_zoom && Renderer3D_IsEnabled() && GameManager_GameState >= GAME_STATE_8_IN_GAME) {
            if (WindowInfo* map_win = WindowManager_GetWindow(WINDOW_MAIN_MAP)) {
                const int32_t win_w = map_win->window.lrx - map_win->window.ulx + 1;
                const int32_t win_h = map_win->window.lry - map_win->window.uly + 1;
                if (SDL_Texture* tex_3d = Renderer3D_RenderMainMap(win_w, win_h)) {
                    const uint8_t fade = Svga_ComputeFadeBrightness();
                    const SDL_FRect dst_3d = {
                        static_cast<float>(map_win->window.ulx),
                        static_cast<float>(map_win->window.uly),
                        static_cast<float>(win_w),
                        static_cast<float>(win_h),
                    };
                    SDL_SetTextureColorMod(tex_3d, fade, fade, fade);
                    SDL_RenderTexture(sdlRenderer, tex_3d, nullptr, &dst_3d);
                    Renderer3D_RenderOverlays2D(sdlRenderer);

                    // Re-draw 2D HUD display boxes that sit inside WINDOW_MAIN_MAP (without container gaps)
                    static const uint8_t kHudOver3DWindows[] = {
                        WINDOW_TURN_COUNTER_DISPLAY,     WINDOW_TURN_TIMER_DISPLAY,
                        WINDOW_COORDINATES_DISPLAY,      WINDOW_UNIT_DESCRIPTION_DISPLAY,
                    };
                    auto blit_coord_hud_masked = [&](WindowInfo* hw) {
                        const int32_t w = hw->window.lrx - hw->window.ulx + 1;
                        const int32_t h = hw->window.lry - hw->window.uly + 1;
                        const auto* hdr = reinterpret_cast<const ImageSimpleHeader*>(ResourceManager_LoadResource(XYPOS));
                        if (!hdr || hdr->width <= 0 || hdr->height <= 0 || !sdlPaletteSurface) {
                            return false;
                        }
                        const SDL_Palette* pal = SDL_GetSurfacePalette(sdlPaletteSurface);
                        if (!pal || !pal->colors) {
                            return false;
                        }
                        if (sdlCoordHudTex) {
                            float tw = 0.0f, th = 0.0f;
                            if (!SDL_GetTextureSize(sdlCoordHudTex, &tw, &th) || static_cast<int32_t>(tw) != w ||
                                static_cast<int32_t>(th) != h) {
                                SDL_DestroyTexture(sdlCoordHudTex);
                                sdlCoordHudTex = nullptr;
                            }
                        }
                        if (!sdlCoordHudTex) {
                            sdlCoordHudTex = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_RGBA8888,
                                                               SDL_TEXTUREACCESS_STREAMING, w, h);
                            if (!sdlCoordHudTex) {
                                return false;
                            }
                            SDL_SetTextureBlendMode(sdlCoordHudTex, SDL_BLENDMODE_BLEND);
                            SDL_SetTextureScaleMode(sdlCoordHudTex, SDL_SCALEMODE_NEAREST);
                        }
                        static std::vector<uint32_t> rgba;
                        rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
                        const uint8_t* mask_px = reinterpret_cast<const uint8_t*>(hdr + 1);
                        const uint8_t* pal_px = static_cast<const uint8_t*>(sdlPaletteSurface->pixels);
                        const int32_t pal_pitch = sdlPaletteSurface->pitch;
                        for (int32_t dy = 0; dy < h; ++dy) {
                            const int32_t sy = (dy * hdr->height) / h;
                            const uint8_t* mask_row = mask_px + sy * hdr->width;
                            const uint8_t* src_row = pal_px + (hw->window.uly + dy) * pal_pitch + hw->window.ulx;
                            uint32_t* dst_row = rgba.data() + static_cast<size_t>(dy) * w;
                            for (int32_t dx = 0; dx < w; ++dx) {
                                const int32_t sx = (dx * hdr->width) / w;
                                if (mask_row[sx] == hdr->transparent_color) {
                                    dst_row[dx] = 0u;
                                } else {
                                    const SDL_Color& c = pal->colors[src_row[dx]];
                                    dst_row[dx] = (static_cast<uint32_t>(c.r) << 24) |
                                                  (static_cast<uint32_t>(c.g) << 16) |
                                                  (static_cast<uint32_t>(c.b) << 8) | 0xFFu;
                                }
                            }
                        }
                        SDL_UpdateTexture(sdlCoordHudTex, nullptr, rgba.data(), w * static_cast<int32_t>(sizeof(uint32_t)));
                        const SDL_FRect r = {static_cast<float>(hw->window.ulx), static_cast<float>(hw->window.uly),
                                             static_cast<float>(w), static_cast<float>(h)};
                        SDL_RenderTexture(sdlRenderer, sdlCoordHudTex, nullptr, &r);
                        return true;
                    };
                    auto blit_hud_win = [&](uint8_t wid) {
                        WindowInfo* hw = WindowManager_GetWindow(wid);
                        if (!hw || hw->window.lrx < hw->window.ulx || hw->window.lry < hw->window.uly) {
                            return;
                        }
                        if (wid == WINDOW_COORDINATES_DISPLAY && blit_coord_hud_masked(hw)) {
                            return;
                        }
                        const SDL_FRect r = {
                            static_cast<float>(hw->window.ulx),
                            static_cast<float>(hw->window.uly),
                            static_cast<float>(hw->window.lrx - hw->window.ulx + 1),
                            static_cast<float>(hw->window.lry - hw->window.uly + 1),
                        };
                        if (Svga_GpuPaletteEnabled && Svga_GpuPaletteActive && sdlGpuPaletteState) {
                            SDL_SetGPURenderState(sdlRenderer, sdlGpuPaletteState);
                            SDL_RenderTexture(sdlRenderer, sdlTexture, &r, &r);
                            SDL_SetGPURenderState(sdlRenderer, nullptr);
                        } else if (Svga_GpuPaletteEnabled && !Svga_GpuPaletteActive && sdlRgbaTexture) {
                            SDL_RenderTexture(sdlRenderer, sdlRgbaTexture, &r, &r);
                        } else {
                            SDL_RenderTexture(sdlRenderer, sdlTexture, &r, &r);
                        }
                    };
                    for (uint8_t wid : kHudOver3DWindows) {
                        blit_hud_win(wid);
                    }
                    if (const int32_t popup_count = GameManager_GetPopupButtonCount(); popup_count > 0) {
                        if (WindowInfo* pw = WindowManager_GetWindow(WINDOW_POPUP_BUTTONS)) {
                            const int32_t total_w = pw->window.lrx - pw->window.ulx;
                            const int32_t total_h = pw->window.lry - pw->window.uly;
                            const auto* btn_hdr =
                                reinterpret_cast<const ImageSimpleHeader*>(ResourceManager_LoadResource(UNTBTN_U));
                            const SDL_Palette* pal = sdlPaletteSurface ? SDL_GetSurfacePalette(sdlPaletteSurface) : nullptr;
                            if (total_w > 0 && total_h > 0 && btn_hdr && btn_hdr->width > 0 && btn_hdr->height > 0 &&
                                pal && pal->colors) {
                                if (sdlPopupHudTex) {
                                    float tw = 0.0f, th = 0.0f;
                                    if (!SDL_GetTextureSize(sdlPopupHudTex, &tw, &th) ||
                                        static_cast<int32_t>(tw) != total_w || static_cast<int32_t>(th) != total_h) {
                                        SDL_DestroyTexture(sdlPopupHudTex);
                                        sdlPopupHudTex = nullptr;
                                    }
                                }
                                if (!sdlPopupHudTex) {
                                    sdlPopupHudTex = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_RGBA8888,
                                                                       SDL_TEXTUREACCESS_STREAMING, total_w, total_h);
                                    if (sdlPopupHudTex) {
                                        SDL_SetTextureBlendMode(sdlPopupHudTex, SDL_BLENDMODE_BLEND);
                                        SDL_SetTextureScaleMode(sdlPopupHudTex, SDL_SCALEMODE_NEAREST);
                                    }
                                }
                                if (sdlPopupHudTex) {
                                    static std::vector<uint32_t> popup_rgba;
                                    popup_rgba.assign(static_cast<size_t>(total_w) * static_cast<size_t>(total_h), 0u);
                                    const uint8_t* mask_px = reinterpret_cast<const uint8_t*>(btn_hdr + 1);
                                    const uint8_t* pal_px = static_cast<const uint8_t*>(sdlPaletteSurface->pixels);
                                    const int32_t pal_pitch = sdlPaletteSurface->pitch;
                                    const int32_t pad = std::max<int32_t>(1, (total_w - btn_hdr->width) / 2);
                                    for (int32_t i = 0; i < popup_count; ++i) {
                                        const int32_t by0 = pad + i * (btn_hdr->height + pad);
                                        for (int32_t dy = 0; dy < btn_hdr->height; ++dy) {
                                            const int32_t py = by0 + dy;
                                            if (py < 0 || py >= total_h) {
                                                continue;
                                            }
                                            const uint8_t* mask_row = mask_px + dy * btn_hdr->width;
                                            const uint8_t* src_row =
                                                pal_px + (pw->window.uly + py) * pal_pitch + pw->window.ulx + pad;
                                            uint32_t* dst_row = popup_rgba.data() + static_cast<size_t>(py) * total_w + pad;
                                            for (int32_t dx = 0; dx < btn_hdr->width; ++dx) {
                                                if (pad + dx >= total_w) {
                                                    break;
                                                }
                                                if (mask_row[dx] != btn_hdr->transparent_color) {
                                                    const SDL_Color& c = pal->colors[src_row[dx]];
                                                    dst_row[dx] = (static_cast<uint32_t>(c.r) << 24) |
                                                                  (static_cast<uint32_t>(c.g) << 16) |
                                                                  (static_cast<uint32_t>(c.b) << 8) | 0xFFu;
                                                }
                                            }
                                        }
                                    }
                                    SDL_UpdateTexture(sdlPopupHudTex, nullptr, popup_rgba.data(),
                                                      total_w * static_cast<int32_t>(sizeof(uint32_t)));
                                    const SDL_FRect pr = {
                                        static_cast<float>(pw->window.ulx),
                                        static_cast<float>(pw->window.uly),
                                        static_cast<float>(total_w),
                                        static_cast<float>(total_h),
                                    };
                                    SDL_RenderTexture(sdlRenderer, sdlPopupHudTex, nullptr, &pr);
                                }
                            }
                        }
                    }
                    if (MessageManager_MessageBox_IsActive) {
                        if (WindowInfo* mw = WindowManager_GetWindow(WINDOW_MESSAGE_BOX)) {
                            if (mw->window.lrx >= mw->window.ulx && mw->window.lry >= mw->window.uly) {
                                const SDL_FRect mr = {
                                    static_cast<float>(mw->window.ulx),
                                    static_cast<float>(mw->window.uly),
                                    static_cast<float>(mw->window.lrx - mw->window.ulx + 1),
                                    static_cast<float>(mw->window.lry - mw->window.uly + 1),
                                };
                                SDL_SetRenderDrawBlendMode(sdlRenderer, SDL_BLENDMODE_BLEND);
                                SDL_SetRenderDrawColor(sdlRenderer, 10, 14, 20, 195);
                                SDL_RenderFillRect(sdlRenderer, &mr);
                                SDL_SetRenderDrawColor(sdlRenderer, 85, 100, 115, 220);
                                SDL_RenderRect(sdlRenderer, &mr);
                            }
                        }
                    }
                }
            }
        }
        if (!use_zoom && GameManager_GameState >= GAME_STATE_8_IN_GAME) {
            if (WindowInfo* fw = WindowManager_GetWindow(WINDOW_CORNER_FLIC)) {
                const int32_t fw_w = fw->window.lrx - fw->window.ulx + 1;
                const int32_t fw_h = fw->window.lry - fw->window.uly + 1;
                Renderer3D_DrawCornerTurretPreview(sdlRenderer, fw->window.ulx, fw->window.uly, fw_w, fw_h);
            }
            Renderer3D_DrawPreviewTuner(sdlRenderer);
        }

        if (!use_zoom) {
            svga_render_main_map_fog(Svga_ComputeFadeBrightness());
            render_panel_overlays(true);
            render_button_overlays();
        } else {
            render_panel_overlays(true);
        }

        if (!Svga_IconOverlays.empty()) {
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float scale_x = (use_zoom && zoom_src.w > 0.0f) ? (zoom_dst.w / zoom_src.w) : 1.0f;
            const float scale_y = (use_zoom && zoom_src.h > 0.0f) ? (zoom_dst.h / zoom_src.h) : 1.0f;
            const int32_t active_zoom_win =
                (use_zoom && !Svga_DialogZoomStack.empty()) ? Svga_DialogZoomStack.back().win_id : -1;
            for (const auto& icon : Svga_IconOverlays) {
                const bool is_modal_icon = std::any_of(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                                                       [&icon](const SvgaModalOverlay& m) {
                                                           return m.win_id == icon.win_id;
                                                       });
                if (is_modal_icon) {
                    continue;
                }
                if (use_zoom && active_zoom_win >= 0 && icon.win_id != active_zoom_win) {
                    continue;
                }
                const bool covered_by_newer_layer =
                    std::any_of(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                                [&icon](const SvgaTrueColorLayer& l) {
                                    return l.win_id > icon.win_id && !l.is_3slice &&
                                           icon.dst.x < static_cast<float>(l.dst_x + l.dst_w) &&
                                           (icon.dst.x + icon.dst.w) > static_cast<float>(l.dst_x) &&
                                           icon.dst.y < static_cast<float>(l.dst_y + l.dst_h) &&
                                           (icon.dst.y + icon.dst.h) > static_cast<float>(l.dst_y);
                                });
                if (covered_by_newer_layer) {
                    continue;
                }
                if (icon.texture && icon.dst.w > 0.0f && icon.dst.h > 0.0f) {
                    SDL_FRect dst = icon.dst;
                    if (use_zoom) {
                        dst.x = zoom_dst.x + (dst.x - zoom_src.x) * scale_x;
                        dst.y = zoom_dst.y + (dst.y - zoom_src.y) * scale_y;
                        dst.w *= scale_x;
                        dst.h *= scale_y;
                    }
                    SDL_SetTextureColorMod(icon.texture, fade, fade, fade);
                    SDL_RenderTexture(sdlRenderer, icon.texture, nullptr, &dst);
                }
            }
        }

        if (!Svga_TextOverlays.empty()) {
            const uint8_t fade = Svga_ComputeFadeBrightness();
            const float scale_x = (use_zoom && zoom_src.w > 0.0f) ? (zoom_dst.w / zoom_src.w) : 1.0f;
            const float scale_y = (use_zoom && zoom_src.h > 0.0f) ? (zoom_dst.h / zoom_src.h) : 1.0f;
            const int32_t active_zoom_win =
                (use_zoom && !Svga_DialogZoomStack.empty()) ? Svga_DialogZoomStack.back().win_id : -1;
            for (const auto& txt : Svga_TextOverlays) {
                const bool is_modal_txt = std::any_of(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                                                      [&txt](const SvgaModalOverlay& m) { return m.win_id == txt.win_id; });
                if (is_modal_txt) {
                    continue;
                }
                if (use_zoom && active_zoom_win >= 0 && txt.win_id != active_zoom_win) {
                    continue;
                }
                const bool covered_by_newer_layer =
                    std::any_of(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                                [&txt](const SvgaTrueColorLayer& l) {
                                    return l.win_id > txt.win_id && !l.is_3slice &&
                                           txt.dst.x < static_cast<float>(l.dst_x + l.dst_w) &&
                                           (txt.dst.x + txt.dst.w) > static_cast<float>(l.dst_x) &&
                                           txt.dst.y < static_cast<float>(l.dst_y + l.dst_h) &&
                                           (txt.dst.y + txt.dst.h) > static_cast<float>(l.dst_y);
                                });
                if (covered_by_newer_layer) {
                    continue;
                }
                if (txt.texture && txt.dst.w > 0.0f && txt.dst.h > 0.0f) {
                    SDL_FRect dst = txt.dst;
                    if (use_zoom) {
                        dst.x = zoom_dst.x + (dst.x - zoom_src.x) * scale_x;
                        dst.y = zoom_dst.y + (dst.y - zoom_src.y) * scale_y;
                        dst.w *= scale_x;
                        dst.h *= scale_y;
                    }
                    SDL_SetTextureColorMod(txt.texture, fade, fade, fade);
                    SDL_RenderTexture(sdlRenderer, txt.texture, nullptr, &dst);
                }
            }
        }

        if (!use_zoom && !Svga_ModalOverlays.empty() && sdlWindowSurface) {
            const uint8_t fade = Svga_ComputeFadeBrightness();

            for (auto& ov : Svga_ModalOverlays) {
                if (!ov.texture) {
                    ov.texture = SDL_CreateTexture(sdlRenderer, SVGA_FRAME_PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING,
                                                   ov.src_w, ov.src_h);
                    if (ov.texture) {
                        SDL_SetTextureBlendMode(ov.texture, SDL_BLENDMODE_BLEND);
                        SDL_SetTextureScaleMode(ov.texture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
                    }
                }

                const SDL_FRect dst = {ov.dst_x, ov.dst_y, ov.dst_w, ov.dst_h};

                if (ov.src_w > 0 && ov.src_h > 0) {
                    const float m_scale_x = ov.dst_w / static_cast<float>(ov.src_w);
                    const float m_scale_y = ov.dst_h / static_cast<float>(ov.src_h);
                    for (const auto& layer : Svga_TrueColorLayers) {
                        if (layer.win_id == ov.win_id && layer.texture) {
                            const SDL_FRect layer_dst = {
                                ov.dst_x + static_cast<float>(layer.dst_x - ov.src_x) * m_scale_x,
                                ov.dst_y + static_cast<float>(layer.dst_y - ov.src_y) * m_scale_y,
                                static_cast<float>(layer.dst_w) * m_scale_x,
                                static_cast<float>(layer.dst_h) * m_scale_y};
                            SDL_SetTextureColorMod(layer.texture, fade, fade, fade);
                            SDL_RenderTexture(sdlRenderer, layer.texture, layer.has_src ? &layer.src : nullptr,
                                              &layer_dst);
                        }
                    }
                }

                if (!Svga_ButtonOverlays.empty() && ov.src_w > 0 && ov.src_h > 0) {
                    const float m_scale_x = ov.dst_w / static_cast<float>(ov.src_w);
                    const float m_scale_y = ov.dst_h / static_cast<float>(ov.src_h);
                    for (const auto& btn : Svga_ButtonOverlays) {
                        if (btn.win_id != ov.win_id) {
                            continue;
                        }
                        svga_render_button_overlay(btn, ov.dst_x, ov.dst_y, static_cast<float>(ov.src_x),
                                                   static_cast<float>(ov.src_y), m_scale_x, m_scale_y, fade);
                    }
                }

                if (ov.texture) {
                    void* target_pixels = nullptr;
                    int32_t target_pitch = 0;
                    if (SDL_LockTexture(ov.texture, nullptr, &target_pixels, &target_pitch)) {
                        const uint32_t* src_pixels =
                            &static_cast<const Uint32*>(sdlWindowSurface->pixels)[ov.src_x + sdlWindowSurface->w * ov.src_y];
                        for (int32_t h = 0; h < ov.src_h; ++h) {
                            SDL_memcpy(target_pixels, src_pixels, static_cast<size_t>(ov.src_w) * sizeof(Uint32));
                            src_pixels += sdlWindowSurface->w;
                            target_pixels = &(static_cast<Uint32*>(target_pixels)[target_pitch / sizeof(Uint32)]);
                        }
                        SDL_UnlockTexture(ov.texture);
                    }
                    SDL_RenderTexture(sdlRenderer, ov.texture, nullptr, &dst);
                }

                if (!Svga_IconOverlays.empty() && ov.src_w > 0 && ov.src_h > 0) {
                    const float m_scale_x = ov.dst_w / static_cast<float>(ov.src_w);
                    const float m_scale_y = ov.dst_h / static_cast<float>(ov.src_h);
                    for (const auto& icon : Svga_IconOverlays) {
                        if (icon.win_id != ov.win_id || !icon.texture || icon.dst.w <= 0.0f || icon.dst.h <= 0.0f) {
                            continue;
                        }
                        const SDL_FRect idst = {
                            ov.dst_x + (icon.dst.x - static_cast<float>(ov.src_x)) * m_scale_x,
                            ov.dst_y + (icon.dst.y - static_cast<float>(ov.src_y)) * m_scale_y,
                            icon.dst.w * m_scale_x,
                            icon.dst.h * m_scale_y,
                        };
                        SDL_SetTextureColorMod(icon.texture, fade, fade, fade);
                        SDL_RenderTexture(sdlRenderer, icon.texture, nullptr, &idst);
                    }
                }

                if (!Svga_TextOverlays.empty() && ov.src_w > 0 && ov.src_h > 0) {
                    const float m_scale_x = ov.dst_w / static_cast<float>(ov.src_w);
                    const float m_scale_y = ov.dst_h / static_cast<float>(ov.src_h);
                    for (const auto& txt : Svga_TextOverlays) {
                        if (txt.win_id != ov.win_id || !txt.texture || txt.dst.w <= 0.0f || txt.dst.h <= 0.0f) {
                            continue;
                        }
                        const SDL_FRect tdst = {
                            ov.dst_x + (txt.dst.x - static_cast<float>(ov.src_x)) * m_scale_x,
                            ov.dst_y + (txt.dst.y - static_cast<float>(ov.src_y)) * m_scale_y,
                            txt.dst.w * m_scale_x,
                            txt.dst.h * m_scale_y,
                        };
                        SDL_SetTextureColorMod(txt.texture, fade, fade, fade);
                        SDL_RenderTexture(sdlRenderer, txt.texture, nullptr, &tdst);
                    }
                }
            }
        }

        const Uint64 t_before_present = SDL_GetTicksNS();
        if (!SDL_RenderPresent(sdlRenderer)) {
            SDL_Log("SDL_RenderPresent failed: %s.", SDL_GetError());
        }
        const Uint64 t_bg_end = SDL_GetTicksNS();
        const Uint64 total_ns = t_bg_end - t_bg_start;
        if (total_ns >= 8000000ULL) {
            SDL_Log("Perf: Svga_BackgroundProcess %.2f ms (draw=%.2f ms, present=%.2f ms, modal=%u)",
                    static_cast<double>(total_ns) / 1000000.0,
                    static_cast<double>(t_before_present - t_bg_start) / 1000000.0,
                    static_cast<double>(t_bg_end - t_before_present) / 1000000.0,
                    static_cast<unsigned>(Svga_ModalOverlays.size()));
        }
    }
}

int32_t Svga_WarpMouse(int32_t logical_x, int32_t logical_y) {
    int32_t result;

    if (mouse_get_lock() == MOUSE_LOCK_LOCKED) {
        float window_x, window_y;

        Svga_LogicalToWindowCoordinates(static_cast<float>(logical_x), static_cast<float>(logical_y), &window_x,
                                        &window_y);

        SDL_WarpMouseInWindow(sdlWindow, window_x, window_y);
        result = true;

    } else {
        result = false;
    }

    return result;
}

void Svga_RefreshSystemPalette(bool force) {
    if (force || (timer_elapsed_time(Svga_RenderTimer) >= TIMER_FPS_TO_MS(Svga_DisplayRefreshRate))) {
        Svga_RenderTimer = timer_get();

        if (Svga_GpuPaletteEnabled) {
            if (auto palette = SDL_GetSurfacePalette(sdlPaletteSurface); palette && palette->colors) {
                const int32_t ncolors = std::min(palette->ncolors, PALETTE_SIZE);
                for (int32_t i = 0; i < ncolors; ++i) {
                    Svga_GpuPaletteUniform[i][0] = static_cast<float>(palette->colors[i].r) / 255.0f;
                    Svga_GpuPaletteUniform[i][1] = static_cast<float>(palette->colors[i].g) / 255.0f;
                    Svga_GpuPaletteUniform[i][2] = static_cast<float>(palette->colors[i].b) / 255.0f;
                    Svga_GpuPaletteUniform[i][3] = 1.0f;
                }
                Svga_GpuPaletteUniformDirty = true;
                Svga_RenderDirty = true;
            }

            if (!Svga_ModalOverlays.empty()) {
                Svga_PaletteChanged = true;
                uint8_t srcBuf;
                Svga_Blit(&srcBuf, 0, 0, 0, 0, 0, 0, 0, 0);
            }
            return;
        }

        Svga_PaletteChanged = true;

        uint8_t srcBuf;

        Svga_Blit(&srcBuf, 0, 0, 0, 0, 0, 0, 0, 0);
    }
}

void Svga_SetPaletteColor(int32_t index, SDL_Color* color) {
    auto palette = SDL_GetSurfacePalette(sdlPaletteSurface);
    SDL_Color opaque_color = color ? *color : SDL_Color{0, 0, 0, SDL_ALPHA_OPAQUE};
    opaque_color.a = SDL_ALPHA_OPAQUE;

    if (!palette || !SDL_SetPaletteColors(palette, &opaque_color, index, 1)) {
        SDL_Log("SDL_SetPaletteColors failed: %s.", SDL_GetError());
    }

    if (Svga_GpuPaletteEnabled && index >= 0 && index < PALETTE_SIZE) {
        Svga_GpuPaletteUniform[index][0] = static_cast<float>(opaque_color.r) / 255.0f;
        Svga_GpuPaletteUniform[index][1] = static_cast<float>(opaque_color.g) / 255.0f;
        Svga_GpuPaletteUniform[index][2] = static_cast<float>(opaque_color.b) / 255.0f;
        Svga_GpuPaletteUniform[index][3] = 1.0f;
        Svga_GpuPaletteUniformDirty = true;
        Svga_RenderDirty = true;

        if (!Svga_ModalOverlays.empty()) {
            Svga_RefreshSystemPalette(index == PALETTE_SIZE - 1);
        }
        return;
    }

    Svga_RefreshSystemPalette(index == PALETTE_SIZE - 1);
}

void Svga_SetPalette(SDL_Palette* palette) {
    if (palette && palette->colors) {
        for (int32_t i = 0; i < palette->ncolors; ++i) {
            palette->colors[i].a = SDL_ALPHA_OPAQUE;
        }
    }

    if (!SDL_SetSurfacePalette(sdlPaletteSurface, palette)) {
        SDL_Log("SDL_SetSurfacePalette failed: %s.", SDL_GetError());
    }

    if (Svga_GpuPaletteEnabled && sdlTexture) {
        SDL_SetTexturePalette(sdlTexture, palette);
    }

    Svga_RefreshSystemPalette(true);
}

SDL_Palette* Svga_GetPalette(void) { return SDL_GetSurfacePalette(sdlPaletteSurface); }

int32_t Svga_GetScreenWidth(void) { return Svga_ScreenWidth; }

int32_t Svga_GetScreenHeight(void) { return Svga_ScreenHeight; }

int32_t Svga_GetScreenRefreshRate(void) { return Svga_DisplayRefreshRate; }

bool Svga_IsFullscreen(void) { return (sdlWindow && (SDL_GetWindowFlags(sdlWindow) & (SDL_WINDOW_FULLSCREEN))); }

bool Svga_GetWindowFlags(uint32_t* flags) {
    bool result{false};

    if (flags && sdlWindow) {
        *flags = SDL_GetWindowFlags(sdlWindow);

        result = true;
    }

    return result;
}

SDL_Window* Svga_GetWindow(void) { return sdlWindow; }

SDL_Renderer* Svga_GetRenderer(void) { return sdlRenderer; }

void Svga_WindowToLogicalCoordinates(float window_x, float window_y, float* logical_x, float* logical_y) {
    if (sdlRenderer && logical_x && logical_y) {
        if (!SDL_RenderCoordinatesFromWindow(sdlRenderer, window_x, window_y, logical_x, logical_y)) {
            // just pass through the coordinates as a fallback
            *logical_x = window_x;
            *logical_y = window_y;
        }

        SDL_FRect zoom_src;
        SDL_FRect zoom_dst;
        if (Svga_GetMenuZoomRects(&zoom_src, &zoom_dst)) {
            *logical_x = zoom_src.x + (*logical_x - zoom_dst.x) * (zoom_src.w / zoom_dst.w);
            *logical_y = zoom_src.y + (*logical_y - zoom_dst.y) * (zoom_src.h / zoom_dst.h);
        } else if (!Svga_ModalOverlays.empty()) {
            const auto& ov = Svga_ModalOverlays.back();
            if (*logical_x >= ov.dst_x && *logical_x <= ov.dst_x + ov.dst_w && *logical_y >= ov.dst_y &&
                *logical_y <= ov.dst_y + ov.dst_h) {
                *logical_x = static_cast<float>(ov.src_x) +
                             (*logical_x - ov.dst_x) * (static_cast<float>(ov.src_w) / ov.dst_w);
                *logical_y = static_cast<float>(ov.src_y) +
                             (*logical_y - ov.dst_y) * (static_cast<float>(ov.src_h) / ov.dst_h);
            }
        }

    } else if (logical_x && logical_y) {
        *logical_x = window_x;
        *logical_y = window_y;
    }
}

void Svga_LogicalToWindowCoordinates(float logical_x, float logical_y, float* window_x, float* window_y) {
    if (sdlRenderer && window_x && window_y) {
        SDL_FRect zoom_src;
        SDL_FRect zoom_dst;
        if (Svga_GetMenuZoomRects(&zoom_src, &zoom_dst)) {
            logical_x = zoom_dst.x + (logical_x - zoom_src.x) * (zoom_dst.w / zoom_src.w);
            logical_y = zoom_dst.y + (logical_y - zoom_src.y) * (zoom_dst.h / zoom_src.h);
        } else if (!Svga_ModalOverlays.empty()) {
            const auto& ov = Svga_ModalOverlays.back();
            if (logical_x >= ov.src_x && logical_x <= ov.src_x + ov.src_w && logical_y >= ov.src_y &&
                logical_y <= ov.src_y + ov.src_h) {
                logical_x = ov.dst_x + (logical_x - static_cast<float>(ov.src_x)) *
                                           (ov.dst_w / static_cast<float>(ov.src_w));
                logical_y = ov.dst_y + (logical_y - static_cast<float>(ov.src_y)) *
                                           (ov.dst_h / static_cast<float>(ov.src_h));
            }
        }

        if (!SDL_RenderCoordinatesToWindow(sdlRenderer, logical_x, logical_y, window_x, window_y)) {
            // just pass through the coordinates as a fallback
            *window_x = logical_x;
            *window_y = logical_y;
        }

    } else if (window_x && window_y) {
        *window_x = logical_x;
        *window_y = logical_y;
    }
}

bool Svga_GetPaletteSurfaceData(uint8_t* buffer, int32_t buffer_size, uint8_t* palette_out) {
    if (!sdlPaletteSurface || !buffer) {
        return false;
    }

    const int32_t required_size = sdlPaletteSurface->w * sdlPaletteSurface->h;

    if (buffer_size < required_size) {
        return false;
    }

    // Copy the palette surface pixels (indexed format)
    const uint8_t* src = static_cast<uint8_t*>(sdlPaletteSurface->pixels);

    for (int32_t y = 0; y < sdlPaletteSurface->h; ++y) {
        SDL_memcpy(&buffer[y * sdlPaletteSurface->w], &src[y * sdlPaletteSurface->pitch], sdlPaletteSurface->w);
    }

    // Copy the palette if requested
    if (palette_out) {
        SDL_Palette* palette = SDL_GetSurfacePalette(sdlPaletteSurface);

        if (palette && palette->colors) {
            for (int32_t i = 0; i < PALETTE_SIZE && i < palette->ncolors; ++i) {
                // Convert from SDL_Color (0-255) to the game's 6-bit palette format (0-63)
                palette_out[PALETTE_STRIDE * i + 0] = palette->colors[i].r / 4;
                palette_out[PALETTE_STRIDE * i + 1] = palette->colors[i].g / 4;
                palette_out[PALETTE_STRIDE * i + 2] = palette->colors[i].b / 4;
            }
        }
    }

    return true;
}

/* Switches between a window and the full screen mode of the settings. The next start opens in the new mode, and the
 * full screen mode stays the one to come back to.
 */
void Svga_ToggleFullscreen(void) {
    if (sdlWindow) {
        auto settings = ResourceManager_GetSettings();
        int32_t new_mode;
        SDL_Rect bounds;

        if (Svga_ScreenMode == WINDOW_MODE_WINDOWED) {
            new_mode = settings->GetNumericValue("fullscreen_mode");

        } else {
            new_mode = WINDOW_MODE_WINDOWED;
        }

        if (!SDL_GetDisplayBounds(Svga_DisplayID, &bounds)) {
            SDL_Log("SDL_GetDisplayBounds failed: %s.", SDL_GetError());
            return;
        }

        switch (new_mode) {
            case WINDOW_MODE_WINDOWED: {
                if (!SDL_SetWindowFullscreen(sdlWindow, false)) {
                    SDL_Log("SDL_SetWindowFullscreen(false) failed: %s.", SDL_GetError());
                    return;
                }

                // Ensure window has a border (might have been borderless)
                if (!SDL_SetWindowBordered(sdlWindow, true)) {
                    SDL_Log("SDL_SetWindowBordered failed: %s.", SDL_GetError());
                }

                // Set window size to logical resolution (aspect ratio corrected)
                if (!SDL_SetWindowSize(sdlWindow, Svga_ScreenWidth, Svga_ScreenHeight)) {
                    SDL_Log("SDL_SetWindowSize failed: %s.", SDL_GetError());
                }

                // Center the window on the display
                if (!SDL_SetWindowPosition(sdlWindow, SDL_WINDOWPOS_CENTERED_DISPLAY(Svga_DisplayIndex),
                                           SDL_WINDOWPOS_CENTERED_DISPLAY(Svga_DisplayIndex))) {
                    SDL_Log("SDL_SetWindowPosition failed: %s.", SDL_GetError());
                }
            } break;

            case WINDOW_MODE_FULLSCREEN: {
                // Set window size to desktop resolution before going fullscreen
                if (!SDL_SetWindowSize(sdlWindow, bounds.w, bounds.h)) {
                    SDL_Log("SDL_SetWindowSize failed: %s.", SDL_GetError());
                }

                // Enter exclusive fullscreen mode
                if (!SDL_SetWindowFullscreen(sdlWindow, true)) {
                    SDL_Log("SDL_SetWindowFullscreen(true) failed: %s.", SDL_GetError());
                    return;
                }
            } break;

            case WINDOW_MODE_BORDERLESS: {
                // Set window size to desktop resolution before going fullscreen
                if (!SDL_SetWindowSize(sdlWindow, bounds.w, bounds.h)) {
                    SDL_Log("SDL_SetWindowSize failed: %s.", SDL_GetError());
                }

                // Enter borderless fullscreen mode (uses SDL_WINDOW_FULLSCREEN in SDL3, but with borderless behavior)
                if (!SDL_SetWindowFullscreen(sdlWindow, true)) {
                    SDL_Log("SDL_SetWindowFullscreen(true) failed: %s.", SDL_GetError());
                    return;
                }
            } break;

            default: {
                SDL_Log("Svga_ToggleFullscreen: Unknown mode %d.", new_mode);
                return;
            }
        }

        Svga_ScreenMode = new_mode;
        settings->SetNumericValue("screen_mode", new_mode);

        // Update mouse mode for fullscreen state
        mouse_set_fullscreen_mode(new_mode != WINDOW_MODE_WINDOWED);

        // Regenerate hardware cursors at new scale
        Cursor_UpdateScale();

        // Force a full screen refresh to ensure proper display
        Svga_RefreshSystemPalette(true);
    }
}

SDL_ScaleMode Svga_GetTextureScaleMode(void) { return Svga_ScaleQualityToMode(Svga_ScaleQuality); }

void Svga_SetScaleQuality(int32_t quality) {
    Svga_ScaleQuality = quality;
    const SDL_ScaleMode mode = Svga_ScaleQualityToMode(Svga_ScaleQuality);

    if (sdlTexture && !Svga_GpuPaletteEnabled) {
        SDL_SetTextureScaleMode(sdlTexture, mode);
    }

    if (sdlRgbaTexture) {
        SDL_SetTextureScaleMode(sdlRgbaTexture, mode);
    }

    for (auto& layer : Svga_TrueColorLayers) {
        if (layer.texture) {
            SDL_SetTextureScaleMode(layer.texture, mode);
        }
    }

    for (auto& ov : Svga_ModalOverlays) {
        if (ov.texture) {
            SDL_SetTextureScaleMode(ov.texture, mode);
        }
    }

    Svga_RenderDirty = true;
}

void Svga_SetTrueColorLayer(int32_t win_id, SDL_Texture* texture, int32_t dst_x, int32_t dst_y, int32_t dst_w,
                            int32_t dst_h, const uint8_t* bg_indices, int32_t bg_w, int32_t bg_h) {
    if (dst_w >= 600 && dst_h >= 440) {
        Svga_RemoveTrueColorLayer(win_id);
    } else {
        Svga_RemoveTrueColorLayerInRect(win_id, dst_x, dst_y, dst_w, dst_h);
    }

    if (!texture || !bg_indices || dst_w <= 0 || dst_h <= 0 || bg_w <= 0 || bg_h <= 0) {
        return;
    }

    SvgaTrueColorLayer layer;
    layer.win_id = win_id;
    layer.texture = texture;
    layer.has_src = false;
    layer.src = {0.0f, 0.0f, 0.0f, 0.0f};
    layer.dst_x = dst_x;
    layer.dst_y = dst_y;
    layer.dst_w = dst_w;
    layer.dst_h = dst_h;
    layer.bg_w = bg_w;
    layer.bg_h = bg_h;
    layer.is_3slice = false;
    layer.allow_fullscreen_widescreen = false;
    layer.left_dst_w = 0;
    layer.right_dst_w = 0;
    layer.bg_indices.assign(bg_indices, bg_indices + static_cast<size_t>(bg_w) * static_cast<size_t>(bg_h));

    SDL_SetTextureScaleMode(layer.texture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
    Svga_TrueColorLayers.push_back(std::move(layer));
    Svga_RenderDirty = true;
}

void Svga_SetTrueColorLayerRegion(int32_t win_id, SDL_Texture* texture, float src_x, float src_y, float src_w,
                                  float src_h, int32_t dst_x, int32_t dst_y, int32_t dst_w, int32_t dst_h,
                                  const uint8_t* bg_indices, int32_t bg_w, int32_t bg_h) {
    if (dst_w >= 600 && dst_h >= 440) {
        Svga_RemoveTrueColorLayer(win_id);
    } else {
        Svga_RemoveTrueColorLayerInRect(win_id, dst_x, dst_y, dst_w, dst_h);
    }

    if (!texture || !bg_indices || dst_w <= 0 || dst_h <= 0 || bg_w <= 0 || bg_h <= 0 || src_w <= 0.0f ||
        src_h <= 0.0f) {
        return;
    }

    SvgaTrueColorLayer layer;
    layer.win_id = win_id;
    layer.texture = texture;
    layer.has_src = true;
    layer.src = {src_x, src_y, src_w, src_h};
    layer.dst_x = dst_x;
    layer.dst_y = dst_y;
    layer.dst_w = dst_w;
    layer.dst_h = dst_h;
    layer.bg_w = bg_w;
    layer.bg_h = bg_h;
    layer.is_3slice = false;
    layer.allow_fullscreen_widescreen = false;
    layer.left_dst_w = 0;
    layer.right_dst_w = 0;
    layer.bg_indices.assign(bg_indices, bg_indices + static_cast<size_t>(bg_w) * static_cast<size_t>(bg_h));

    SDL_SetTextureScaleMode(layer.texture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
    Svga_TrueColorLayers.push_back(std::move(layer));
    Svga_RenderDirty = true;
}

void Svga_SetTrueColorLayer3Slice(int32_t win_id, SDL_Texture* texture, int32_t dst_w, int32_t dst_h,
                                  int32_t left_dst_w, int32_t right_dst_w, const uint8_t* bg_indices, int32_t bg_w,
                                  int32_t bg_h, const Rect* exclude_rects, int32_t exclude_count) {
    Svga_RemoveTrueColorLayer(win_id);

    if (!texture || !bg_indices || dst_w <= 0 || dst_h <= 0 || bg_w <= 0 || bg_h <= 0) {
        return;
    }

    SvgaTrueColorLayer layer;
    layer.win_id = win_id;
    layer.texture = texture;
    layer.has_src = false;
    layer.src = {0.0f, 0.0f, 0.0f, 0.0f};
    layer.dst_x = 0;
    layer.dst_y = 0;
    layer.dst_w = dst_w;
    layer.dst_h = dst_h;
    layer.bg_w = bg_w;
    layer.bg_h = bg_h;
    layer.is_3slice = true;
    layer.allow_fullscreen_widescreen = false;
    layer.left_dst_w = left_dst_w;
    layer.right_dst_w = right_dst_w;
    if (exclude_rects && exclude_count > 0) {
        layer.exclude_rects.assign(exclude_rects, exclude_rects + exclude_count);
    }
    layer.bg_indices.assign(bg_indices, bg_indices + static_cast<size_t>(bg_w) * static_cast<size_t>(bg_h));

    SDL_SetTextureScaleMode(layer.texture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
    Svga_TrueColorLayers.push_back(std::move(layer));
    Svga_RenderDirty = true;
}

void Svga_RemoveTrueColorLayer(int32_t win_id) {
    bool removed_hud = false;
    const auto old_size = Svga_TrueColorLayers.size();
    Svga_TrueColorLayers.erase(std::remove_if(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                                              [win_id, &removed_hud](const SvgaTrueColorLayer& l) {
                                                  if (l.win_id == win_id) {
                                                      if (l.is_3slice) {
                                                          removed_hud = true;
                                                      }
                                                      return true;
                                                  }
                                                  return false;
                                              }),
                               Svga_TrueColorLayers.end());
    if (Svga_TrueColorLayers.size() != old_size) {
        if (removed_hud) {
            Svga_ClearPanelOverlays();
        }
        for (auto& ov : Svga_ButtonOverlays) {
            if (ov.win_id == win_id) {
                svga_destroy_button_overlay_captions(ov);
            }
        }
        Svga_ButtonOverlays.erase(std::remove_if(Svga_ButtonOverlays.begin(), Svga_ButtonOverlays.end(),
                                                 [win_id](const SvgaButtonOverlay& ov) { return ov.win_id == win_id; }),
                                  Svga_ButtonOverlays.end());
        Svga_IconOverlays.erase(std::remove_if(Svga_IconOverlays.begin(), Svga_IconOverlays.end(),
                                               [win_id](const SvgaIconOverlay& ov) { return ov.win_id == win_id; }),
                                Svga_IconOverlays.end());
        if (Svga_GpuPaletteEnabled && Svga_TrueColorLayers.empty() && !sdlAlphaMaskBuffer.empty()) {
            std::fill(sdlAlphaMaskBuffer.begin(), sdlAlphaMaskBuffer.end(), 255u);
            Svga_AlphaMaskNeedsFullUpload = true;
        }
        Svga_RenderDirty = true;
    }
    Svga_ClearTextOverlaysForWindow(win_id);
}

void Svga_RemoveTrueColorLayerInRect(int32_t win_id, int32_t dst_x, int32_t dst_y, int32_t dst_w, int32_t dst_h) {
    if (dst_w <= 0 || dst_h <= 0) {
        return;
    }
    const int32_t x2 = dst_x + dst_w;
    const int32_t y2 = dst_y + dst_h;
    const auto old_size = Svga_TrueColorLayers.size();
    Svga_TrueColorLayers.erase(
        std::remove_if(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                       [win_id, dst_x, dst_y, dst_w, dst_h, x2, y2](const SvgaTrueColorLayer& l) {
                           if (l.win_id != win_id || l.is_3slice) {
                               return false;
                           }
                           return l.dst_x >= dst_x && (l.dst_x + l.dst_w) <= x2 && l.dst_y >= dst_y &&
                                  (l.dst_y + l.dst_h) <= y2;
                       }),
        Svga_TrueColorLayers.end());
    if (Svga_TrueColorLayers.size() != old_size) {
        Svga_RenderDirty = true;
    }
}

void Svga_SetTrueColorLayerFullscreenWidescreen(int32_t win_id, bool enabled) {
    for (auto& l : Svga_TrueColorLayers) {
        if (l.win_id == win_id && !l.is_3slice && l.dst_w >= 600 && l.dst_h >= 440) {
            if (l.allow_fullscreen_widescreen != enabled) {
                l.allow_fullscreen_widescreen = enabled;
                Svga_RenderDirty = true;
            }
        }
    }
}

void Svga_ClearTrueColorLayers(void) {
    if (!Svga_TrueColorLayers.empty() || !Svga_PanelOverlays.empty() || !Svga_ButtonOverlays.empty() ||
        !Svga_IconOverlays.empty()) {
        Svga_TrueColorLayers.clear();
        Svga_PanelOverlays.clear();
        Svga_IconOverlays.clear();
        for (auto& ov : Svga_ButtonOverlays) {
            svga_destroy_button_overlay_captions(ov);
        }
        Svga_ButtonOverlays.clear();
        if (Svga_GpuPaletteEnabled && !sdlAlphaMaskBuffer.empty()) {
            std::fill(sdlAlphaMaskBuffer.begin(), sdlAlphaMaskBuffer.end(), 255u);
            Svga_AlphaMaskNeedsFullUpload = true;
        }
        Svga_RenderDirty = true;
    }
}

bool Svga_HasTrueColorLayer(int32_t win_id) {
    return std::any_of(Svga_TrueColorLayers.begin(), Svga_TrueColorLayers.end(),
                       [win_id](const SvgaTrueColorLayer& l) { return l.win_id == win_id; });
}

bool Svga_IsZoomedWindow(int32_t win_id) {
    if (Svga_ScreenWidth <= SVGA_DEFAULT_WIDTH || Svga_ScreenHeight <= SVGA_DEFAULT_HEIGHT) {
        return false;
    }
    if (Svga_HasModalOverlay(win_id)) {
        return true;
    }
    if (!Svga_DialogZoomStack.empty()) {
        return Svga_DialogZoomStack.back().win_id == win_id;
    }
    if (!Svga_MenuZoom) {
        return false;
    }
    for (const auto& l : Svga_TrueColorLayers) {
        if (l.win_id == win_id && l.is_3slice) {
            return false;
        }
    }
    return true;
}

bool Svga_IsButtonOverlayAllowed(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height) {
    const int32_t lrx = ulx + width - 1;
    const int32_t lry = uly + height - 1;
    for (const auto& l : Svga_TrueColorLayers) {
        if (l.win_id == win_id) {
            for (const auto& ex : l.exclude_rects) {
                if (ulx <= ex.lrx && lrx >= ex.ulx && uly <= ex.lry && lry >= ex.uly) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}

bool Svga_RestoreTrueColorBackground(int32_t win_id, int32_t dst_x, int32_t dst_y, int32_t width, int32_t height,
                                     uint8_t* dst_buf, int32_t dst_pitch) {
    if (!dst_buf || width <= 0 || height <= 0 || dst_pitch <= 0) {
        return false;
    }

    for (auto it = Svga_TrueColorLayers.rbegin(); it != Svga_TrueColorLayers.rend(); ++it) {
        const auto& l = *it;
        if (l.win_id == win_id && !l.bg_indices.empty()) {
            const int32_t x0 = std::max(dst_x, l.dst_x);
            const int32_t y0 = std::max(dst_y, l.dst_y);
            const int32_t x1 = std::min(dst_x + width, l.dst_x + std::min(l.dst_w, l.bg_w));
            const int32_t y1 = std::min(dst_y + height, l.dst_y + std::min(l.dst_h, l.bg_h));
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }
            const int32_t copy_w = x1 - x0;
            for (int32_t y = y0; y < y1; ++y) {
                const uint8_t* src_row = l.bg_indices.data() + static_cast<size_t>(y - l.dst_y) * l.bg_w + (x0 - l.dst_x);
                uint8_t* out_row = dst_buf + (y - dst_y) * dst_pitch + (x0 - dst_x);
                std::memcpy(out_row, src_row, static_cast<size_t>(copy_w));
            }
            return true;
        }
    }
    return false;
}

void Svga_SetMenuZoom(bool enabled) {
    if (Svga_MenuZoom != enabled) {
        Svga_MenuZoom = enabled;
        Svga_RenderDirty = true;
    }
}

bool Svga_IsMenuZoom(void) { return Svga_MenuZoom; }

void Svga_PushDialogZoom(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height) {
    Svga_PopDialogZoom(win_id);
    Svga_DialogZoomStack.push_back({win_id, ulx, uly, width, height, false});
    Svga_RenderDirty = true;
}

void Svga_SetDialogZoomSidebarSuppressed(int32_t win_id, bool suppressed) {
    for (auto& z : Svga_DialogZoomStack) {
        if (z.win_id == win_id) {
            if (z.suppress_sidebars != suppressed) {
                z.suppress_sidebars = suppressed;
                Svga_RenderDirty = true;
            }
            return;
        }
    }
}

void Svga_PopDialogZoom(int32_t win_id) {
    const auto old_size = Svga_DialogZoomStack.size();
    Svga_DialogZoomStack.erase(std::remove_if(Svga_DialogZoomStack.begin(), Svga_DialogZoomStack.end(),
                                              [win_id](const SvgaDialogZoom& z) { return z.win_id == win_id; }),
                               Svga_DialogZoomStack.end());
    if (Svga_DialogZoomStack.size() != old_size) {
        Svga_RenderDirty = true;
    }
}

void Svga_SetModalOverlay(int32_t win_id, int32_t ulx, int32_t uly, int32_t width, int32_t height, float scale) {
    Svga_ClearModalOverlay(win_id);

    if (scale <= 1.01f || width <= 0 || height <= 0 || Svga_ScreenWidth <= SVGA_DEFAULT_WIDTH ||
        Svga_ScreenHeight <= SVGA_DEFAULT_HEIGHT) {
        return;
    }

    const int32_t src_x = std::clamp(ulx, 0, Svga_ScreenWidth - 1);
    const int32_t src_y = std::clamp(uly, 0, Svga_ScreenHeight - 1);
    const int32_t src_w = std::min(width, Svga_ScreenWidth - src_x);
    const int32_t src_h = std::min(height, Svga_ScreenHeight - src_y);
    if (src_w <= 0 || src_h <= 0) {
        return;
    }

    const float max_scale_x = static_cast<float>(Svga_ScreenWidth) / static_cast<float>(src_w);
    const float max_scale_y = static_cast<float>(Svga_ScreenHeight) / static_cast<float>(src_h);
    const float clamped_scale = std::min(scale, std::min(max_scale_x, max_scale_y));
    const float dst_w = static_cast<float>(src_w) * clamped_scale;
    const float dst_h = static_cast<float>(src_h) * clamped_scale;

    const float cx = static_cast<float>(src_x) + static_cast<float>(src_w) * 0.5f;
    const float cy = static_cast<float>(src_y) + static_cast<float>(src_h) * 0.5f;
    const float dst_x = std::clamp(cx - dst_w * 0.5f, 0.0f, static_cast<float>(Svga_ScreenWidth) - dst_w);
    const float dst_y = std::clamp(cy - dst_h * 0.5f, 0.0f, static_cast<float>(Svga_ScreenHeight) - dst_h);

    SvgaModalOverlay ov;
    ov.win_id = win_id;
    ov.src_x = src_x;
    ov.src_y = src_y;
    ov.src_w = src_w;
    ov.src_h = src_h;
    ov.dst_x = dst_x;
    ov.dst_y = dst_y;
    ov.dst_w = dst_w;
    ov.dst_h = dst_h;
    ov.texture = nullptr;
    Svga_ModalOverlays.push_back(ov);
    Svga_RenderDirty = true;
}

void Svga_ClearModalOverlay(int32_t win_id) {
    const auto old_size = Svga_ModalOverlays.size();
    for (auto& ov : Svga_ModalOverlays) {
        if (ov.win_id == win_id && ov.texture) {
            SDL_DestroyTexture(ov.texture);
            ov.texture = nullptr;
        }
    }
    Svga_ModalOverlays.erase(std::remove_if(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                                            [win_id](const SvgaModalOverlay& ov) { return ov.win_id == win_id; }),
                             Svga_ModalOverlays.end());
    if (Svga_ModalOverlays.size() != old_size) {
        Svga_RemoveTrueColorLayer(win_id);
        Svga_IconOverlays.erase(std::remove_if(Svga_IconOverlays.begin(), Svga_IconOverlays.end(),
                                               [win_id](const SvgaIconOverlay& ov) { return ov.win_id == win_id; }),
                                Svga_IconOverlays.end());
        if (Svga_GpuPaletteEnabled && Svga_TrueColorLayers.empty() && !sdlAlphaMaskBuffer.empty()) {
            std::fill(sdlAlphaMaskBuffer.begin(), sdlAlphaMaskBuffer.end(), 255u);
            Svga_AlphaMaskNeedsFullUpload = true;
        }
        Svga_RenderDirty = true;
    }
    Svga_ClearTextOverlaysForWindow(win_id);
}

bool Svga_HasModalOverlay(int32_t win_id) {
    return std::any_of(Svga_ModalOverlays.begin(), Svga_ModalOverlays.end(),
                       [win_id](const SvgaModalOverlay& ov) { return ov.win_id == win_id; });
}

void Svga_SetIconOverlay(int32_t win_id, SDL_Texture* texture, float dst_x, float dst_y, float dst_w, float dst_h) {
    if (!texture || dst_w <= 0.0f || dst_h <= 0.0f) {
        return;
    }
    SDL_SetTextureScaleMode(texture, Svga_ScaleQualityToMode(Svga_ScaleQuality));
    for (auto& ov : Svga_IconOverlays) {
        if (ov.win_id == win_id && ov.dst.x == dst_x && ov.dst.y == dst_y && ov.dst.w == dst_w &&
            ov.dst.h == dst_h) {
            if (ov.texture != texture) {
                ov.texture = texture;
                Svga_RenderDirty = true;
            }
            return;
        }
    }
    SvgaIconOverlay ov;
    ov.win_id = win_id;
    ov.texture = texture;
    ov.dst = {dst_x, dst_y, dst_w, dst_h};
    Svga_IconOverlays.push_back(ov);
    Svga_RenderDirty = true;
}

void Svga_ClearIconOverlaysInRect(int32_t win_id, float x, float y, float w, float h) {
    if (w <= 0.0f || h <= 0.0f || Svga_IconOverlays.empty()) {
        return;
    }
    const float x2 = x + w;
    const float y2 = y + h;
    const auto old_size = Svga_IconOverlays.size();
    Svga_IconOverlays.erase(std::remove_if(Svga_IconOverlays.begin(), Svga_IconOverlays.end(),
                                           [win_id, x, y, x2, y2](const SvgaIconOverlay& ov) {
                                               return ov.win_id == win_id && ov.dst.x < x2 &&
                                                      (ov.dst.x + ov.dst.w) > x && ov.dst.y < y2 &&
                                                      (ov.dst.y + ov.dst.h) > y;
                                           }),
                            Svga_IconOverlays.end());
    if (Svga_IconOverlays.size() != old_size) {
        Svga_RenderDirty = true;
    }
}

void Svga_SetTextOverlay(int32_t win_id, SDL_Texture* texture, float dst_x, float dst_y, float dst_w, float dst_h) {
    if (!texture || dst_w <= 0.0f || dst_h <= 0.0f) {
        if (texture) {
            SDL_DestroyTexture(texture);
        }
        return;
    }
    Svga_TextOverlays.erase(
        std::remove_if(Svga_TextOverlays.begin(), Svga_TextOverlays.end(),
                       [win_id, dst_x, dst_y](const SvgaIconOverlay& ov) {
                           if (ov.win_id == win_id && std::abs(ov.dst.x - dst_x) < 1.0f &&
                               std::abs(ov.dst.y - dst_y) < 1.0f) {
                               if (ov.texture) {
                                   SDL_DestroyTexture(ov.texture);
                               }
                               return true;
                           }
                           return false;
                       }),
        Svga_TextOverlays.end());
    SvgaIconOverlay ov;
    ov.win_id = win_id;
    ov.texture = texture;
    ov.dst = {dst_x, dst_y, dst_w, dst_h};
    Svga_TextOverlays.push_back(ov);
    Svga_RenderDirty = true;
}

void Svga_ClearTextOverlaysInRect(int32_t win_id, float x, float y, float w, float h) {
    if (w <= 0.0f || h <= 0.0f || Svga_TextOverlays.empty()) {
        return;
    }
    const float x2 = x + w;
    const float y2 = y + h;
    const auto old_size = Svga_TextOverlays.size();
    Svga_TextOverlays.erase(std::remove_if(Svga_TextOverlays.begin(), Svga_TextOverlays.end(),
                                           [win_id, x, y, x2, y2](const SvgaIconOverlay& ov) {
                                               if (ov.win_id == win_id && ov.dst.x < (x2 - 4.0f) &&
                                                   (ov.dst.x + ov.dst.w) > (x + 4.0f) && ov.dst.y < y2 &&
                                                   (ov.dst.y + ov.dst.h) > y) {
                                                   if (ov.texture) {
                                                       SDL_DestroyTexture(ov.texture);
                                                   }
                                                   return true;
                                               }
                                               return false;
                                           }),
                            Svga_TextOverlays.end());
    if (Svga_TextOverlays.size() != old_size) {
        Svga_RenderDirty = true;
    }
}

void Svga_ClearTextOverlaysForWindow(int32_t win_id) {
    if (Svga_TextOverlays.empty()) {
        return;
    }
    const auto old_size = Svga_TextOverlays.size();
    Svga_TextOverlays.erase(std::remove_if(Svga_TextOverlays.begin(), Svga_TextOverlays.end(),
                                           [win_id](const SvgaIconOverlay& ov) {
                                               if (ov.win_id == win_id) {
                                                   if (ov.texture) {
                                                       SDL_DestroyTexture(ov.texture);
                                                   }
                                                   return true;
                                               }
                                               return false;
                                           }),
                            Svga_TextOverlays.end());
    if (Svga_TextOverlays.size() != old_size) {
        Svga_RenderDirty = true;
    }
}

SDL_Texture* Svga_CreateRgbaTextureFromSurface(SDL_Surface* surface) {
    if (!sdlRenderer || !surface) {
        return nullptr;
    }
    SDL_Texture* tex = SDL_CreateTextureFromSurface(sdlRenderer, surface);
    if (tex) {
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    }
    return tex;
}

void Svga_GetPaletteColorRgb(uint8_t index, uint8_t* r, uint8_t* g, uint8_t* b) {
    if (Svga_GpuPaletteEnabled) {
        if (r) *r = static_cast<uint8_t>(std::clamp(Svga_GpuPaletteUniform[index][0] * 255.0f + 0.5f, 0.0f, 255.0f));
        if (g) *g = static_cast<uint8_t>(std::clamp(Svga_GpuPaletteUniform[index][1] * 255.0f + 0.5f, 0.0f, 255.0f));
        if (b) *b = static_cast<uint8_t>(std::clamp(Svga_GpuPaletteUniform[index][2] * 255.0f + 0.5f, 0.0f, 255.0f));
        return;
    }
    if (sdlPaletteSurface) {
        if (auto palette = SDL_GetSurfacePalette(sdlPaletteSurface); palette && index < palette->ncolors) {
            if (r) *r = palette->colors[index].r;
            if (g) *g = palette->colors[index].g;
            if (b) *b = palette->colors[index].b;
            return;
        }
    }
    if (r) *r = 255;
    if (g) *g = 255;
    if (b) *b = 255;
}

bool Svga_FindWindowAtBuffer(const uint8_t* ptr, int32_t pitch, int32_t* out_win_id, int32_t* out_screen_x,
                             int32_t* out_screen_y) {
    if (!ptr || pitch <= 0) {
        return false;
    }
    auto check_win = [&](int32_t win_id) -> bool {
        if (win_id <= 0 || win_id >= 50) {
            return false;
        }
        const uint8_t* wbuf = win_get_buf(win_id);
        const int32_t ww = win_width(win_id);
        const int32_t wh = win_height(win_id);
        if (!wbuf || ww <= 0 || wh <= 0 || pitch != ww) {
            return false;
        }
        const ptrdiff_t diff = ptr - wbuf;
        if (diff < 0 || diff >= static_cast<ptrdiff_t>(ww) * static_cast<ptrdiff_t>(wh)) {
            return false;
        }
        Rect wr = {0, 0, 0, 0};
        if (win_get_rect(win_id, &wr) != 0) {
            return false;
        }
        if (out_win_id) {
            *out_win_id = win_id;
        }
        if (out_screen_x) {
            *out_screen_x = wr.ulx + static_cast<int32_t>(diff % ww);
        }
        if (out_screen_y) {
            *out_screen_y = wr.uly + static_cast<int32_t>(diff / ww);
        }
        return true;
    };

    for (auto it = Svga_ModalOverlays.rbegin(); it != Svga_ModalOverlays.rend(); ++it) {
        if (check_win(it->win_id)) {
            return true;
        }
    }
    for (auto it = Svga_TrueColorLayers.rbegin(); it != Svga_TrueColorLayers.rend(); ++it) {
        if (check_win(it->win_id)) {
            return true;
        }
    }
    if (GameManager_GameState >= GAME_STATE_8_IN_GAME) {
        static const uint8_t kHudTextWindows[] = {
            WINDOW_STAT_WINDOW, WINDOW_STAT_ROW_1, WINDOW_STAT_ROW_2,
            WINDOW_STAT_ROW_3,  WINDOW_STAT_ROW_4, WINDOW_CORNER_FLIC,
        };
        for (uint8_t wid_enum : kHudTextWindows) {
            WindowInfo* w = WindowManager_GetWindow(wid_enum);
            if (w && check_win(w->id)) {
                return true;
            }
        }
    }
    return false;
}

bool Svga_UseNativeTextForWindow(int32_t win_id, float* out_scale) {
    if (win_id <= 0 || !Text_UseNativeFonts()) {
        return false;
    }
    if (Svga_IsZoomedWindow(win_id)) {
        if (out_scale) {
            const int32_t sw = Svga_GetScreenWidth();
            const int32_t sh = Svga_GetScreenHeight();
            *out_scale = (sw >= sh) ? (static_cast<float>(sh) / 480.0f) : (static_cast<float>(sw) / 640.0f);
        }
        return true;
    }
    WindowInfo* main_win = WindowManager_GetWindow(WINDOW_MAIN_WINDOW);
    if (main_win && Svga_HasTrueColorLayer(main_win->id)) {
        if (out_scale) {
            *out_scale = 1.0f;
        }
        return true;
    }
    return false;
}

bool Svga_IsInMainMapRect(int32_t sx, int32_t sy) {
    WindowInfo* map_win = WindowManager_GetWindow(WINDOW_MAIN_MAP);
    if (!map_win) {
        return false;
    }
    return sx >= map_win->window.ulx && sx <= map_win->window.lrx && sy >= map_win->window.uly &&
           sy <= map_win->window.lry;
}

void Svga_SetMainMapFogEnabled(bool enabled) {
    if (Svga_MainMapFogEnabled != enabled) {
        Svga_MainMapFogEnabled = enabled;
        Svga_RenderDirty = true;
    }
}

void Svga_SetMainMapFogAlpha(int32_t alpha) {
    const int32_t clamped = std::clamp<int32_t>(alpha, 20, 230);
    if (Svga_MainMapFogAlpha != clamped) {
        Svga_MainMapFogAlpha = clamped;
        Svga_RenderDirty = true;
    }
}

void Svga_SetWidescreenSidebarsEnabled(bool enabled) {
    if (Svga_WidescreenSidebarsEnabled != enabled) {
        Svga_WidescreenSidebarsEnabled = enabled;
        Svga_RenderDirty = true;
    }
}

void Svga_SetPanelOverlay(int32_t slot, SDL_Texture* texture, float src_x, float src_y, float src_w, float src_h,
                          float dst_x, float dst_y, float dst_w, float dst_h, bool above_sdl_texture) {
    Svga_PanelOverlays.erase(std::remove_if(Svga_PanelOverlays.begin(), Svga_PanelOverlays.end(),
                                            [slot](const SvgaPanelOverlay& ov) { return ov.slot == slot; }),
                             Svga_PanelOverlays.end());

    if (texture && dst_w > 0.0f && dst_h > 0.0f && src_w > 0.0f && src_h > 0.0f) {
        SvgaPanelOverlay ov;
        ov.slot = slot;
        ov.texture = texture;
        ov.src = {src_x, src_y, src_w, src_h};
        ov.dst = {dst_x, dst_y, dst_w, dst_h};
        ov.above_sdl_texture = above_sdl_texture;
        Svga_PanelOverlays.push_back(ov);
    }

    Svga_RenderDirty = true;
}

void Svga_ClearPanelOverlays(void) {
    if (!Svga_PanelOverlays.empty()) {
        Svga_PanelOverlays.clear();
        Svga_RenderDirty = true;
    }
}

void Svga_SetButtonOverlay(int32_t bid, int32_t win_id, SDL_Texture* up_tex, SDL_Texture* down_tex, int32_t dst_x,
                           int32_t dst_y, int32_t dst_w, int32_t dst_h, bool is_down) {
    Svga_RemoveButtonOverlay(bid);

    if ((!up_tex && !down_tex) || dst_w <= 0 || dst_h <= 0) {
        return;
    }

    SvgaButtonOverlay ov;
    ov.bid = bid;
    ov.win_id = win_id;
    ov.up_tex = up_tex ? up_tex : down_tex;
    ov.down_tex = down_tex ? down_tex : up_tex;
    ov.down_owned = false;
    ov.up_disabled_tex = nullptr;
    ov.down_disabled_tex = nullptr;
    ov.up_disabled_owned = false;
    ov.down_disabled_owned = false;
    ov.caption_up_tex = nullptr;
    ov.caption_down_tex = nullptr;
    ov.icon_tex = nullptr;
    ov.icon_owned = false;
    ov.icon_dst = {0.0f, 0.0f, 0.0f, 0.0f};
    ov.dst = {static_cast<float>(dst_x), static_cast<float>(dst_y), static_cast<float>(dst_w),
              static_cast<float>(dst_h)};
    ov.is_down = is_down;
    ov.is_disabled = false;
    Svga_ButtonOverlays.push_back(ov);
    Svga_RenderDirty = true;
}

void Svga_SetButtonOverlayCaptions(int32_t bid, const uint8_t* cap_up_indices, const uint8_t* cap_down_indices,
                                   int32_t cap_w, int32_t cap_h) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.caption_up_tex) {
                SDL_DestroyTexture(ov.caption_up_tex);
                ov.caption_up_tex = nullptr;
            }
            if (ov.caption_down_tex) {
                SDL_DestroyTexture(ov.caption_down_tex);
                ov.caption_down_tex = nullptr;
            }
            ov.caption_up_tex = Svga_CreateIndexedSpriteTexture(cap_up_indices, cap_w, cap_h, 0);
            ov.caption_down_tex = Svga_CreateIndexedSpriteTexture(cap_down_indices, cap_w, cap_h, 0);
            Svga_RenderDirty = true;
            return;
        }
    }
}

void Svga_SetButtonOverlayCaptionTextures(int32_t bid, SDL_Texture* up_tex, SDL_Texture* down_tex) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            svga_destroy_button_overlay_captions(ov);
            ov.caption_up_tex = up_tex;
            ov.caption_down_tex = down_tex;
            Svga_RenderDirty = true;
            return;
        }
    }
    if (up_tex) {
        SDL_DestroyTexture(up_tex);
    }
    if (down_tex) {
        SDL_DestroyTexture(down_tex);
    }
}

void Svga_SetButtonOverlayDownCaptionTexture(int32_t bid, SDL_Texture* down_tex) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.caption_down_tex) {
                SDL_DestroyTexture(ov.caption_down_tex);
            }
            ov.caption_down_tex = down_tex;
            Svga_RenderDirty = true;
            return;
        }
    }
    if (down_tex) {
        SDL_DestroyTexture(down_tex);
    }
}

void Svga_SetButtonOverlayIcon(int32_t bid, SDL_Texture* icon_tex, bool icon_owned, float dst_x, float dst_y,
                               float dst_w, float dst_h) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.icon_tex && ov.icon_owned) {
                SDL_DestroyTexture(ov.icon_tex);
            }
            ov.icon_tex = icon_tex;
            ov.icon_owned = icon_owned;
            ov.icon_dst = {dst_x, dst_y, dst_w, dst_h};
            Svga_RenderDirty = true;
            return;
        }
    }
    if (icon_tex && icon_owned) {
        SDL_DestroyTexture(icon_tex);
    }
}

void Svga_SetButtonOverlayDisabledTextures(int32_t bid, SDL_Texture* up_disabled_tex, bool up_owned,
                                           SDL_Texture* down_disabled_tex, bool down_owned) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.up_disabled_tex && ov.up_disabled_owned) {
                SDL_DestroyTexture(ov.up_disabled_tex);
            }
            if (ov.down_disabled_tex && ov.down_disabled_owned) {
                SDL_DestroyTexture(ov.down_disabled_tex);
            }
            ov.up_disabled_tex = up_disabled_tex;
            ov.up_disabled_owned = up_owned;
            ov.down_disabled_tex = down_disabled_tex ? down_disabled_tex : up_disabled_tex;
            ov.down_disabled_owned = down_disabled_tex ? down_owned : false;
            Svga_RenderDirty = true;
            return;
        }
    }
    if (up_disabled_tex && up_owned) {
        SDL_DestroyTexture(up_disabled_tex);
    }
    if (down_disabled_tex && down_owned) {
        SDL_DestroyTexture(down_disabled_tex);
    }
}

void Svga_SetButtonOverlayDownTexture(int32_t bid, SDL_Texture* down_tex, bool down_owned) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.down_tex && ov.down_owned) {
                SDL_DestroyTexture(ov.down_tex);
            }
            ov.down_tex = down_tex ? down_tex : ov.up_tex;
            ov.down_owned = down_tex ? down_owned : false;
            Svga_RenderDirty = true;
            return;
        }
    }
    if (down_tex && down_owned) {
        SDL_DestroyTexture(down_tex);
    }
}

void Svga_SetButtonOverlayDisabled(int32_t bid, bool is_disabled) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.is_disabled != is_disabled) {
                ov.is_disabled = is_disabled;
                Svga_RenderDirty = true;
            }
            return;
        }
    }
}

bool Svga_HasButtonOverlay(int32_t bid) {
    return std::any_of(Svga_ButtonOverlays.begin(), Svga_ButtonOverlays.end(),
                       [bid](const SvgaButtonOverlay& ov) { return ov.bid == bid; });
}

void Svga_SetButtonOverlayDown(int32_t bid, bool is_down) {
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            if (ov.is_down != is_down) {
                ov.is_down = is_down;
                Svga_RenderDirty = true;
            }
            return;
        }
    }
}

void Svga_RemoveButtonOverlay(int32_t bid) {
    const auto old_size = Svga_ButtonOverlays.size();
    for (auto& ov : Svga_ButtonOverlays) {
        if (ov.bid == bid) {
            svga_destroy_button_overlay_captions(ov);
        }
    }
    Svga_ButtonOverlays.erase(std::remove_if(Svga_ButtonOverlays.begin(), Svga_ButtonOverlays.end(),
                                             [bid](const SvgaButtonOverlay& ov) { return ov.bid == bid; }),
                              Svga_ButtonOverlays.end());
    if (Svga_ButtonOverlays.size() != old_size) {
        Svga_RenderDirty = true;
    }
}
