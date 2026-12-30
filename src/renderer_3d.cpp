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

#include "renderer_3d.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "access.hpp"
#include "airpath.hpp"
#include "bloom_shaders_dxil.hpp"
#include "game_manager.hpp"
#include "gfx.hpp"
#include "groundpath.hpp"
#include "light_shaders_dxil.hpp"
#include "model_loader_3d.hpp"
#include "model_shaders_dxil.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "shadow_shaders_dxil.hpp"
#include "ssao_shaders_dxil.hpp"
#include "ssgi_shaders_dxil.hpp"
#include "svga.h"
#include "terrain_shaders_dxil.hpp"
#include "water_shaders_dxil.hpp"
#include "text.hpp"
#include "unitinfo.hpp"
#include "units_manager.hpp"
#include "unitvalues.hpp"
#include "window_manager.hpp"
#include "world.hpp"

namespace {

struct TerrainVertex {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
};

struct Mat4 {
    float m[16];  // Column-major: col * 4 + row
};

struct TerrainVsUniforms {
    Mat4 mvp;
    Mat4 light_mvp;
};

struct ModelVsUniforms {
    Mat4 mvp;
    Mat4 model;
    Mat4 light_mvp;
};

struct ModelPsUniforms {
    float base_color_factor[4];
    float light_dir[4];
    float team_tint[4];
    float pbr_factors[4];
    float emissive_factor[4];
    float cam_pos[4];
    float point_light_count[4];
    float pl_pos_rad[8][4];
    float pl_col_int[8][4];
};

struct FramePointLights {
    int count = 0;
    float pos_rad[8][4]{};
    float col_int[8][4]{};
    bool active = false;
};
FramePointLights g_frame_point_lights;

Mat4 Mat4Identity() {
    Mat4 out{};
    out.m[0] = 1.0f;
    out.m[5] = 1.0f;
    out.m[10] = 1.0f;
    out.m[15] = 1.0f;
    return out;
}

Mat4 Mat4Mul(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            out.m[col * 4 + row] = sum;
        }
    }
    return out;
}

Mat4 Mat4Translate(float x, float y, float z) {
    Mat4 out = Mat4Identity();
    out.m[12] = x;
    out.m[13] = y;
    out.m[14] = z;
    return out;
}

Mat4 Mat4Scale(float sx, float sy, float sz) {
    Mat4 out{};
    out.m[0] = sx;
    out.m[5] = sy;
    out.m[10] = sz;
    out.m[15] = 1.0f;
    return out;
}

Mat4 Mat4RotateY(float radians) {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    Mat4 out = Mat4Identity();
    out.m[0] = c;
    out.m[2] = -s;
    out.m[8] = s;
    out.m[10] = c;
    return out;
}

Mat4 Mat4Perspective(float fov_y_rad, float aspect, float z_near, float z_far) {
    const float f = 1.0f / std::tan(fov_y_rad * 0.5f);
    Mat4 out{};
    out.m[0] = f / aspect;
    out.m[5] = f;
    out.m[10] = z_far / (z_near - z_far);
    out.m[11] = -1.0f;
    out.m[14] = (z_near * z_far) / (z_near - z_far);
    return out;
}

Mat4 Mat4Ortho(float left, float right, float bottom, float top, float z_near, float z_far) {
    Mat4 out{};
    out.m[0] = 2.0f / (right - left);
    out.m[5] = 2.0f / (top - bottom);
    out.m[10] = 1.0f / (z_near - z_far);
    out.m[12] = -(right + left) / (right - left);
    out.m[13] = -(top + bottom) / (top - bottom);
    out.m[14] = z_near / (z_near - z_far);
    out.m[15] = 1.0f;
    return out;
}

Mat4 Mat4LookAt(float ex, float ey, float ez, float tx, float ty, float tz, float ux, float uy, float uz) {
    float fx = tx - ex;
    float fy = ty - ey;
    float fz = tz - ez;
    const float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (flen > 1e-6f) {
        fx /= flen;
        fy /= flen;
        fz /= flen;
    }

    float sx = fy * uz - fz * uy;
    float sy = fz * ux - fx * uz;
    float sz = fx * uy - fy * ux;
    const float slen = std::sqrt(sx * sx + sy * sy + sz * sz);
    if (slen > 1e-6f) {
        sx /= slen;
        sy /= slen;
        sz /= slen;
    }

    const float uux = sy * fz - sz * fy;
    const float uuy = sz * fx - sx * fz;
    const float uuz = sx * fy - sy * fx;

    Mat4 out{};
    out.m[0] = sx;
    out.m[4] = sy;
    out.m[8] = sz;
    out.m[12] = -(sx * ex + sy * ey + sz * ez);

    out.m[1] = uux;
    out.m[5] = uuy;
    out.m[9] = uuz;
    out.m[13] = -(uux * ex + uuy * ey + uuz * ez);

    out.m[2] = -fx;
    out.m[6] = -fy;
    out.m[10] = -fz;
    out.m[14] = (fx * ex + fy * ey + fz * ez);

    out.m[15] = 1.0f;
    return out;
}

bool Mat4Invert(const Mat4& m, Mat4& inv_out) {
    const float* a = m.m;
    float inv[16];

    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] +
             a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] -
             a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] +
             a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] -
              a[12] * a[5] * a[10] + a[12] * a[6] * a[9];

    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] -
             a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] +
             a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] -
             a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] +
              a[12] * a[1] * a[10] - a[12] * a[2] * a[9];

    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] +
             a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] -
             a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] +
              a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] -
              a[12] * a[1] * a[6] + a[12] * a[2] * a[5];

    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] -
             a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] +
             a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] -
              a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] +
              a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

    float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (std::fabs(det) < 1e-8f) {
        return false;
    }
    det = 1.0f / det;
    for (int i = 0; i < 16; ++i) {
        inv_out.m[i] = inv[i] * det;
    }
    return true;
}

void UnprojectPoint(const Mat4& inv_vp, float ndc_x, float ndc_y, float ndc_z, float& ox, float& oy, float& oz) {
    const float* m = inv_vp.m;
    const float x = m[0] * ndc_x + m[4] * ndc_y + m[8] * ndc_z + m[12];
    const float y = m[1] * ndc_x + m[5] * ndc_y + m[9] * ndc_z + m[13];
    const float z = m[2] * ndc_x + m[6] * ndc_y + m[10] * ndc_z + m[14];
    const float w = m[3] * ndc_x + m[7] * ndc_y + m[11] * ndc_z + m[15];
    const float inv_w = (std::fabs(w) > 1e-6f) ? (1.0f / w) : 1.0f;
    ox = x * inv_w;
    oy = y * inv_w;
    oz = z * inv_w;
}

bool g_enabled = false;
bool g_top_down = false;
bool g_angled_ortho = false;
int32_t g_debug_mode = 0;

static bool IsActiveOrtho() {
    if (g_top_down) {
        return ResourceManager_GetSettings()->GetNumericValue("top_ortho") != 0;
    }
    return g_angled_ortho;
}

Mat4 ComputeCameraVP(int32_t width, int32_t height) {
    const float scale_to_tiles =
        static_cast<float>(Gfx_MapScalingFactor) /
        (static_cast<float>(GFX_MAP_TILE_SIZE) * static_cast<float>(GFX_SCALE_DENOMINATOR));
    const float target_x =
        (static_cast<float>(Gfx_MapWindowUlx) + 0.5f * static_cast<float>(width)) * scale_to_tiles;
    const float target_z =
        (static_cast<float>(Gfx_MapWindowUly) + 0.5f * static_cast<float>(height)) * scale_to_tiles;
    const float visible_h = std::max(2.0f, static_cast<float>(height) * scale_to_tiles);

    constexpr float kFovY = 45.0f * (3.14159265f / 180.0f);
    constexpr float kPitch = 58.0f * (3.14159265f / 180.0f);
    const float cam_dist = (0.5f * visible_h) / std::tan(0.5f * kFovY);
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const bool use_ortho = IsActiveOrtho();
    const float ortho_half_h = g_top_down ? (0.5f * visible_h) : (0.5f * visible_h * std::sin(kPitch));
    const float ortho_half_w = ortho_half_h * aspect;
    const Mat4 proj = use_ortho ? Mat4Ortho(-ortho_half_w, ortho_half_w, -ortho_half_h, ortho_half_h, 0.2f, 200.0f)
                                : Mat4Perspective(kFovY, aspect, 0.2f, 200.0f);

    if (g_top_down) {
        const Mat4 view = Mat4LookAt(target_x, cam_dist, target_z, target_x, 0.0f, target_z, 0.0f, 0.0f, -1.0f);
        return Mat4Mul(proj, view);
    }

    const float cam_x = target_x;
    const float cam_y = cam_dist * std::sin(kPitch);
    const float cam_z = target_z + cam_dist * std::cos(kPitch);
    const Mat4 view = Mat4LookAt(cam_x, cam_y, cam_z, target_x, 0.0f, target_z, 0.0f, 1.0f, 0.0f);
    return Mat4Mul(proj, view);
}

SDL_GPUDevice* g_device = nullptr;
SDL_Renderer* g_renderer = nullptr;
std::string g_last_error;

SDL_GPUTexture* g_color_gpu_tex = nullptr;
SDL_GPUTexture* g_hdr_color_tex = nullptr;
SDL_GPUTexture* g_msaa_color_tex = nullptr;
SDL_GPUTexture* g_bloom_tex_a = nullptr;
SDL_GPUTexture* g_bloom_tex_b = nullptr;
int32_t g_bloom_w = 0;
int32_t g_bloom_h = 0;
SDL_GPUTextureFormat g_hdr_format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
SDL_GPUTexture* g_depth_gpu_tex = nullptr;
SDL_GPUTextureFormat g_depth_format = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
SDL_GPUSampleCount g_sample_count = SDL_GPU_SAMPLECOUNT_1;
SDL_Texture* g_color_sdl_tex = nullptr;
SDL_Texture* g_steam_sdl_tex = nullptr;
int32_t g_tex_width = 0;
int32_t g_tex_height = 0;

SDL_GPUShader* g_fullscreen_vs = nullptr;
SDL_GPUShader* g_bloom_extract_ps = nullptr;
SDL_GPUShader* g_bloom_blur_ps = nullptr;
SDL_GPUShader* g_bloom_composite_ps = nullptr;
SDL_GPUGraphicsPipeline* g_bloom_extract_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_bloom_blur_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_bloom_composite_pipeline = nullptr;
SDL_GPUSampler* g_linear_clamp_sampler = nullptr;
SDL_GPUGraphicsPipeline* g_preview_model_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_preview_model_blend_pipeline = nullptr;
SDL_GPUShader* g_ssao_normal_ps = nullptr;
SDL_GPUShader* g_terrain_ssao_normal_ps = nullptr;
SDL_GPUShader* g_ssao_ps = nullptr;
SDL_GPUShader* g_ssao_composite_ps = nullptr;
SDL_GPUGraphicsPipeline* g_ssao_normal_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_terrain_ssao_normal_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_ssao_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_ssao_composite_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_main_ssao_composite_pipeline = nullptr;
SDL_GPUShader* g_ssgi_ps = nullptr;
SDL_GPUShader* g_ssgi_composite_ps = nullptr;
SDL_GPUGraphicsPipeline* g_ssgi_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_ssgi_composite_pipeline = nullptr;
SDL_GPUShader* g_light_vs = nullptr;
SDL_GPUShader* g_light_ps = nullptr;
SDL_GPUGraphicsPipeline* g_deferred_light_pipeline = nullptr;
SDL_GPUBuffer* g_light_vb = nullptr;
SDL_GPUBuffer* g_light_ib = nullptr;
static constexpr int32_t kMaxDeferredLights = 256;

struct LightQuadVertex {
    float ndc_x, ndc_y;
    float px, py, pz, rad;
    float r, g, b, intensity;
    float sx, sy, sz, spot_cos;
};

SDL_GPUTexture* g_main_normal_tex = nullptr;
SDL_GPUTexture* g_main_ssao_depth_tex = nullptr;
SDL_GPUTexture* g_main_ssao_tex = nullptr;
SDL_GPUTexture* g_main_ssgi_tex = nullptr;
int32_t g_last_deferred_light_count = 0;

SDL_GPUTexture* g_preview_gpu_tex = nullptr;
SDL_GPUTexture* g_preview_msaa_tex = nullptr;
SDL_GPUTexture* g_preview_depth_tex = nullptr;
SDL_GPUTexture* g_preview_normal_tex = nullptr;
SDL_GPUTexture* g_preview_ssao_depth_tex = nullptr;
SDL_GPUTexture* g_preview_ssao_tex = nullptr;
SDL_Texture* g_preview_sdl_tex = nullptr;
int32_t g_preview_w = 0;
int32_t g_preview_h = 0;

SDL_GPUShader* g_terrain_vs = nullptr;
SDL_GPUShader* g_terrain_ps = nullptr;
SDL_GPUGraphicsPipeline* g_terrain_pipeline = nullptr;
SDL_GPUSampler* g_terrain_sampler = nullptr;

SDL_GPUShader* g_model_vs = nullptr;
SDL_GPUShader* g_model_ps = nullptr;
SDL_GPUGraphicsPipeline* g_model_pipeline = nullptr;
SDL_GPUGraphicsPipeline* g_model_blend_pipeline = nullptr;
SDL_GPUTexture* g_white_tex = nullptr;
SDL_GPUTexture* g_flat_normal_tex = nullptr;
SDL_GPUBuffer* g_decal_vb = nullptr;
SDL_GPUBuffer* g_decal_ib = nullptr;
std::unordered_map<uint64_t, SDL_GPUTexture*> g_decal_gpu_cache;
struct DecalGpuEntry {
    SDL_GPUTexture* tex{nullptr};
    int16_t width{0};
    int16_t height{0};
    int16_t hotx{0};
    int16_t hoty{0};
};
std::unordered_map<uint64_t, DecalGpuEntry> g_decal_entry_cache;

constexpr Uint32 kShadowMapSize = 2048;
SDL_GPUTexture* g_shadow_tex = nullptr;
SDL_GPUSampler* g_shadow_sampler = nullptr;
SDL_GPUShader* g_shadow_vs = nullptr;
SDL_GPUShader* g_shadow_ps = nullptr;
SDL_GPUGraphicsPipeline* g_shadow_pipeline = nullptr;

const World* g_terrain_world = nullptr;
int32_t g_terrain_map_w = 0;
int32_t g_terrain_map_h = 0;
SDL_GPUTexture* g_terrain_tex = nullptr;
SDL_GPUTexture* g_water_depth_tex = nullptr;
float g_terrain_water_rgb[3] = {0.20f, 0.35f, 0.55f};
float g_terrain_shore_rgb[3] = {0.42f, 0.34f, 0.24f};
SDL_GPUBuffer* g_terrain_vb = nullptr;
SDL_GPUBuffer* g_terrain_ib = nullptr;
Uint32 g_terrain_index_count = 0;
SDL_GPUBuffer* g_water_vb = nullptr;
SDL_GPUBuffer* g_water_ib = nullptr;
SDL_GPUShader* g_water_vs = nullptr;
SDL_GPUShader* g_water_ps = nullptr;
SDL_GPUGraphicsPipeline* g_water_pipeline = nullptr;

LoadedModel g_box_model;
bool g_box_ready = false;
LoadedModel g_pad_1x1;
bool g_pad_1x1_ready = false;
LoadedModel g_pad_2x2;
bool g_pad_2x2_ready = false;
LoadedModel g_base_block;
bool g_base_block_ready = false;
LoadedModel g_connector_arm;
bool g_connector_arm_ready = false;
LoadedModel g_preview_platform;
bool g_preview_platform_ready = false;
CpuTexture g_preview_bg_cpu;
bool g_preview_bg_ready = false;
SDL_Texture* g_preview_bg_tex = nullptr;
std::unordered_map<int32_t, LoadedModel> g_unit_models;
std::unordered_set<int32_t> g_logged_unmapped_types;
bool g_models_loaded = false;

struct PreloadState {
    std::thread thread;
    std::mutex mutex;
    bool started = false;
    std::atomic<bool> done{false};
    bool shared_uploaded = false;
    bool has_pad_1x1 = false;
    CpuLoadedModel pad_1x1;
    bool has_pad_2x2 = false;
    CpuLoadedModel pad_2x2;
    bool has_base_block = false;
    CpuLoadedModel base_block;
    bool has_connector_arm = false;
    CpuLoadedModel connector_arm;
    bool has_preview_platform = false;
    CpuLoadedModel preview_platform;
    bool has_preview_bg = false;
    CpuTexture preview_bg;
    std::vector<std::pair<int32_t, CpuLoadedModel>> units;
};
PreloadState g_preload;

void StartAsyncPreload() {
    if (g_preload.started) {
        return;
    }
    g_preload.started = true;
    const std::filesystem::path root = Renderer3D_GetModelsPath();

    g_preload.thread = std::thread([root]() {
        auto try_decode = [&](const char* rel_path, CpuLoadedModel& out_cpu) -> bool {
            const std::filesystem::path full_path = root / rel_path;
            std::error_code ec;
            if (!std::filesystem::exists(full_path, ec)) {
                return false;
            }
            return ModelLoader3D_DecodeGlb(full_path, out_cpu);
        };

        CpuLoadedModel p1, p2, bb, ca, pp;
        const bool ok1 = try_decode("buildings/pad_1x1.glb", p1);
        const bool ok2 = try_decode("buildings/pad_2x2.glb", p2);
        const bool okb = try_decode("buildings/BaseBlock.glb", bb);
        const bool okc = try_decode("buildings/Connector_2.glb", ca);
        const bool okpp = try_decode("platform/platform.glb", pp);
        CpuTexture pbg;
        bool okpbg = false;
        {
            std::error_code ec;
            const std::filesystem::path png_path = root / "platform/background.png";
            const std::filesystem::path jpg_path = root / "platform/background.jpeg";
            if (std::filesystem::exists(png_path, ec)) {
                okpbg = ModelLoader3D_DecodeImage(png_path, pbg, 512);
            }
            if (!okpbg && std::filesystem::exists(jpg_path, ec)) {
                okpbg = ModelLoader3D_DecodeImage(jpg_path, pbg, 512);
            }
        }

        struct ModelMapping {
            ResourceID unit_type;
            const char* rel_path;
        };
        static const ModelMapping kMappings[] = {
            {UNIT_START, "buildings/GoldRefinery.glb"},
            {MININGST, "buildings/mining_station.glb"},
            {POWERSTN, "buildings/Power_Station.glb"},
            {POWGEN, "buildings/Power_Gen.glb"},
            {RADAR, "buildings/Radar.glb"},
            {ADUMP, "buildings/Storage.glb"},
            {FDUMP, "buildings/FuelDepot.glb"},
            {GOLDSM, "buildings/GoldVault.glb"},
            {DEPOT, "buildings/Depot.glb"},
            {LIGHTPLT, "buildings/Light_Vehicle_Plant.glb"},
            {LANDPLT, "buildings/Heavy_Vehicle_Plant.glb"},
            {AIRPLT, "buildings/AirplaneFactory.glb"},
            {HABITAT, "buildings/Habitat.glb"},
            {RESEARCH, "buildings/Research.glb"},
            {GUNTURRT, "buildings/GunTurret.glb"},
            {ANTIAIR, "buildings/AATurret.glb"},
            {ARTYTRRT, "buildings/Artillery.glb"},
            {ANTIMSSL, "buildings/MissileTurret.glb"},
            {BRIDGE, "buildings/Bridge.glb"},
            {CNCT_4W, "buildings/Connector_1.glb"},
            {ROAD, "buildings/Road.glb"},
            {WTRPLTFM, "buildings/Waterplatform.glb"},
            {LRGRUBLE, "buildings/CraterScrap.glb"},
            {SMLRUBLE, "buildings/CraterScrap.glb"},
            {CONSTRCT, "units/Constructor.glb"},
            {SCOUT, "units/scout.glb"},
            {TANK, "units/Tank.glb"},
            {MISSLLCH, "units/MissileCrawler.glb"},
            {ROCKTLCH, "units/RocketLauncher.glb"},
            {SCANNER, "units/Scanner.glb"},
            {SURVEYOR, "units/Surveyor.glb"},
            {ENGINEER, "units/Engineer.glb"},
            {CORVETTE, "units/Corvette.glb"},
            {FIGHTER, "units/Fighter.glb"},
            {BOMBER, "units/Ground_Attack_Plane.glb"},
            {AIRTRANS, "units/AirTransporterV7.glb"},
            {AWAC, "units/Awac.glb"},
        };

        std::vector<std::pair<int32_t, CpuLoadedModel>> decoded_units;
        for (const auto& entry : kMappings) {
            CpuLoadedModel cpu;
            if (try_decode(entry.rel_path, cpu)) {
                decoded_units.emplace_back(static_cast<int32_t>(entry.unit_type), std::move(cpu));
            }
        }

        std::lock_guard<std::mutex> lock(g_preload.mutex);
        if (ok1) {
            g_preload.has_pad_1x1 = true;
            g_preload.pad_1x1 = std::move(p1);
        }
        if (ok2) {
            g_preload.has_pad_2x2 = true;
            g_preload.pad_2x2 = std::move(p2);
        }
        if (okb) {
            g_preload.has_base_block = true;
            g_preload.base_block = std::move(bb);
        }
        if (okc) {
            g_preload.has_connector_arm = true;
            g_preload.connector_arm = std::move(ca);
        }
        if (okpp) {
            g_preload.has_preview_platform = true;
            g_preload.preview_platform = std::move(pp);
        }
        if (okpbg) {
            g_preload.has_preview_bg = true;
            g_preload.preview_bg = std::move(pbg);
        }
        g_preload.units = std::move(decoded_units);
        g_preload.done.store(true);
        SDL_Log("Renderer3D: background model decode complete (%u unit/building models).",
                static_cast<unsigned>(g_preload.units.size()));
    });
}

void StopAsyncPreload() {
    if (g_preload.thread.joinable()) {
        g_preload.thread.join();
    }
    std::lock_guard<std::mutex> lock(g_preload.mutex);
    g_preload.pad_1x1 = {};
    g_preload.pad_2x2 = {};
    g_preload.base_block = {};
    g_preload.connector_arm = {};
    g_preload.preview_platform = {};
    g_preload.preview_bg = {};
    g_preload.units.clear();
    g_preload.started = false;
    g_preload.done.store(false);
    g_preload.shared_uploaded = false;
    g_preload.has_pad_1x1 = false;
    g_preload.has_pad_2x2 = false;
    g_preload.has_base_block = false;
    g_preload.has_connector_arm = false;
}

void DestroyModelResources() {
    for (auto& [id, model] : g_unit_models) {
        ModelLoader3D_Destroy(g_device, model);
    }
    g_unit_models.clear();
    g_models_loaded = false;

    ModelLoader3D_Destroy(g_device, g_preview_platform);
    g_preview_platform_ready = false;
    g_preview_bg_cpu = {};
    g_preview_bg_ready = false;
    ModelLoader3D_Destroy(g_device, g_connector_arm);
    g_connector_arm_ready = false;
    ModelLoader3D_Destroy(g_device, g_base_block);
    g_base_block_ready = false;
    ModelLoader3D_Destroy(g_device, g_pad_2x2);
    g_pad_2x2_ready = false;
    ModelLoader3D_Destroy(g_device, g_pad_1x1);
    g_pad_1x1_ready = false;
    ModelLoader3D_Destroy(g_device, g_box_model);
    g_box_ready = false;

    if (g_device && g_white_tex) {
        SDL_ReleaseGPUTexture(g_device, g_white_tex);
        g_white_tex = nullptr;
    }
    if (g_device && g_flat_normal_tex) {
        SDL_ReleaseGPUTexture(g_device, g_flat_normal_tex);
        g_flat_normal_tex = nullptr;
    }
}

void DestroyTerrainResources() {
    if (g_device) {
        if (g_water_ib) {
            SDL_ReleaseGPUBuffer(g_device, g_water_ib);
            g_water_ib = nullptr;
        }
        if (g_water_vb) {
            SDL_ReleaseGPUBuffer(g_device, g_water_vb);
            g_water_vb = nullptr;
        }
        if (g_water_depth_tex) {
            SDL_ReleaseGPUTexture(g_device, g_water_depth_tex);
            g_water_depth_tex = nullptr;
        }
        if (g_terrain_ib) {
            SDL_ReleaseGPUBuffer(g_device, g_terrain_ib);
            g_terrain_ib = nullptr;
        }
        if (g_terrain_vb) {
            SDL_ReleaseGPUBuffer(g_device, g_terrain_vb);
            g_terrain_vb = nullptr;
        }
        if (g_terrain_tex) {
            SDL_ReleaseGPUTexture(g_device, g_terrain_tex);
            g_terrain_tex = nullptr;
        }
    }
    g_terrain_index_count = 0;
    g_terrain_world = nullptr;
}

void DestroyPipelineResources() {
    if (g_device) {
        if (g_shadow_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_shadow_pipeline);
            g_shadow_pipeline = nullptr;
        }
        if (g_shadow_sampler) {
            SDL_ReleaseGPUSampler(g_device, g_shadow_sampler);
            g_shadow_sampler = nullptr;
        }
        if (g_shadow_tex) {
            SDL_ReleaseGPUTexture(g_device, g_shadow_tex);
            g_shadow_tex = nullptr;
        }
        if (g_shadow_vs) {
            SDL_ReleaseGPUShader(g_device, g_shadow_vs);
            g_shadow_vs = nullptr;
        }
        if (g_shadow_ps) {
            SDL_ReleaseGPUShader(g_device, g_shadow_ps);
            g_shadow_ps = nullptr;
        }
        if (g_ssgi_composite_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssgi_composite_pipeline);
            g_ssgi_composite_pipeline = nullptr;
        }
        if (g_ssgi_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssgi_pipeline);
            g_ssgi_pipeline = nullptr;
        }
        if (g_ssgi_composite_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssgi_composite_ps);
            g_ssgi_composite_ps = nullptr;
        }
        if (g_ssgi_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssgi_ps);
            g_ssgi_ps = nullptr;
        }
        if (g_light_ib) {
            SDL_ReleaseGPUBuffer(g_device, g_light_ib);
            g_light_ib = nullptr;
        }
        if (g_light_vb) {
            SDL_ReleaseGPUBuffer(g_device, g_light_vb);
            g_light_vb = nullptr;
        }
        if (g_deferred_light_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_deferred_light_pipeline);
            g_deferred_light_pipeline = nullptr;
        }
        if (g_light_ps) {
            SDL_ReleaseGPUShader(g_device, g_light_ps);
            g_light_ps = nullptr;
        }
        if (g_light_vs) {
            SDL_ReleaseGPUShader(g_device, g_light_vs);
            g_light_vs = nullptr;
        }
        if (g_main_ssao_composite_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_main_ssao_composite_pipeline);
            g_main_ssao_composite_pipeline = nullptr;
        }
        if (g_ssao_composite_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssao_composite_pipeline);
            g_ssao_composite_pipeline = nullptr;
        }
        if (g_ssao_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssao_pipeline);
            g_ssao_pipeline = nullptr;
        }
        if (g_terrain_ssao_normal_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_terrain_ssao_normal_pipeline);
            g_terrain_ssao_normal_pipeline = nullptr;
        }
        if (g_ssao_normal_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssao_normal_pipeline);
            g_ssao_normal_pipeline = nullptr;
        }
        if (g_terrain_ssao_normal_ps) {
            SDL_ReleaseGPUShader(g_device, g_terrain_ssao_normal_ps);
            g_terrain_ssao_normal_ps = nullptr;
        }
        if (g_ssao_composite_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssao_composite_ps);
            g_ssao_composite_ps = nullptr;
        }
        if (g_ssao_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssao_ps);
            g_ssao_ps = nullptr;
        }
        if (g_ssao_normal_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssao_normal_ps);
            g_ssao_normal_ps = nullptr;
        }
        if (g_preview_model_blend_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_preview_model_blend_pipeline);
            g_preview_model_blend_pipeline = nullptr;
        }
        if (g_preview_model_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_preview_model_pipeline);
            g_preview_model_pipeline = nullptr;
        }
        if (g_bloom_composite_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_bloom_composite_pipeline);
            g_bloom_composite_pipeline = nullptr;
        }
        if (g_bloom_blur_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_bloom_blur_pipeline);
            g_bloom_blur_pipeline = nullptr;
        }
        if (g_bloom_extract_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_bloom_extract_pipeline);
            g_bloom_extract_pipeline = nullptr;
        }
        if (g_linear_clamp_sampler) {
            SDL_ReleaseGPUSampler(g_device, g_linear_clamp_sampler);
            g_linear_clamp_sampler = nullptr;
        }
        if (g_bloom_composite_ps) {
            SDL_ReleaseGPUShader(g_device, g_bloom_composite_ps);
            g_bloom_composite_ps = nullptr;
        }
        if (g_bloom_blur_ps) {
            SDL_ReleaseGPUShader(g_device, g_bloom_blur_ps);
            g_bloom_blur_ps = nullptr;
        }
        if (g_bloom_extract_ps) {
            SDL_ReleaseGPUShader(g_device, g_bloom_extract_ps);
            g_bloom_extract_ps = nullptr;
        }
        if (g_fullscreen_vs) {
            SDL_ReleaseGPUShader(g_device, g_fullscreen_vs);
            g_fullscreen_vs = nullptr;
        }
        if (g_model_blend_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_model_blend_pipeline);
            g_model_blend_pipeline = nullptr;
        }
        if (g_model_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_model_pipeline);
            g_model_pipeline = nullptr;
        }
        if (g_model_vs) {
            SDL_ReleaseGPUShader(g_device, g_model_vs);
            g_model_vs = nullptr;
        }
        if (g_model_ps) {
            SDL_ReleaseGPUShader(g_device, g_model_ps);
            g_model_ps = nullptr;
        }
        for (auto& kv : g_decal_gpu_cache) {
            if (kv.second) {
                SDL_ReleaseGPUTexture(g_device, kv.second);
            }
        }
        g_decal_gpu_cache.clear();
        for (auto& kv : g_decal_entry_cache) {
            if (kv.second.tex) {
                SDL_ReleaseGPUTexture(g_device, kv.second.tex);
            }
        }
        g_decal_entry_cache.clear();
        if (g_decal_vb) {
            SDL_ReleaseGPUBuffer(g_device, g_decal_vb);
            g_decal_vb = nullptr;
        }
        if (g_decal_ib) {
            SDL_ReleaseGPUBuffer(g_device, g_decal_ib);
            g_decal_ib = nullptr;
        }
        if (g_water_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_water_pipeline);
            g_water_pipeline = nullptr;
        }
        if (g_water_vs) {
            SDL_ReleaseGPUShader(g_device, g_water_vs);
            g_water_vs = nullptr;
        }
        if (g_water_ps) {
            SDL_ReleaseGPUShader(g_device, g_water_ps);
            g_water_ps = nullptr;
        }
        if (g_terrain_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_terrain_pipeline);
            g_terrain_pipeline = nullptr;
        }
        if (g_terrain_sampler) {
            SDL_ReleaseGPUSampler(g_device, g_terrain_sampler);
            g_terrain_sampler = nullptr;
        }
        if (g_terrain_vs) {
            SDL_ReleaseGPUShader(g_device, g_terrain_vs);
            g_terrain_vs = nullptr;
        }
        if (g_terrain_ps) {
            SDL_ReleaseGPUShader(g_device, g_terrain_ps);
            g_terrain_ps = nullptr;
        }
    }
}

void DestroyTargets() {
    if (g_color_sdl_tex) {
        SDL_DestroyTexture(g_color_sdl_tex);
        g_color_sdl_tex = nullptr;
    }
    if (g_preview_bg_tex) {
        SDL_DestroyTexture(g_preview_bg_tex);
        g_preview_bg_tex = nullptr;
    }
    if (g_steam_sdl_tex) {
        SDL_DestroyTexture(g_steam_sdl_tex);
        g_steam_sdl_tex = nullptr;
    }
    if (g_device && g_depth_gpu_tex) {
        SDL_ReleaseGPUTexture(g_device, g_depth_gpu_tex);
        g_depth_gpu_tex = nullptr;
    }
    if (g_device && g_main_ssgi_tex) {
        SDL_ReleaseGPUTexture(g_device, g_main_ssgi_tex);
        g_main_ssgi_tex = nullptr;
    }
    if (g_device && g_main_ssao_tex) {
        SDL_ReleaseGPUTexture(g_device, g_main_ssao_tex);
        g_main_ssao_tex = nullptr;
    }
    if (g_device && g_main_ssao_depth_tex) {
        SDL_ReleaseGPUTexture(g_device, g_main_ssao_depth_tex);
        g_main_ssao_depth_tex = nullptr;
    }
    if (g_device && g_main_normal_tex) {
        SDL_ReleaseGPUTexture(g_device, g_main_normal_tex);
        g_main_normal_tex = nullptr;
    }
    if (g_device && g_bloom_tex_b) {
        SDL_ReleaseGPUTexture(g_device, g_bloom_tex_b);
        g_bloom_tex_b = nullptr;
    }
    if (g_device && g_bloom_tex_a) {
        SDL_ReleaseGPUTexture(g_device, g_bloom_tex_a);
        g_bloom_tex_a = nullptr;
    }
    g_bloom_w = 0;
    g_bloom_h = 0;
    if (g_device && g_msaa_color_tex) {
        SDL_ReleaseGPUTexture(g_device, g_msaa_color_tex);
        g_msaa_color_tex = nullptr;
    }
    if (g_device && g_hdr_color_tex) {
        SDL_ReleaseGPUTexture(g_device, g_hdr_color_tex);
        g_hdr_color_tex = nullptr;
    }
    if (g_device && g_color_gpu_tex) {
        SDL_ReleaseGPUTexture(g_device, g_color_gpu_tex);
        g_color_gpu_tex = nullptr;
    }
    g_tex_width = 0;
    g_tex_height = 0;
    if (g_preview_sdl_tex) {
        SDL_DestroyTexture(g_preview_sdl_tex);
        g_preview_sdl_tex = nullptr;
    }
    if (g_device && g_preview_ssao_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_ssao_tex);
        g_preview_ssao_tex = nullptr;
    }
    if (g_device && g_preview_ssao_depth_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_ssao_depth_tex);
        g_preview_ssao_depth_tex = nullptr;
    }
    if (g_device && g_preview_normal_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_normal_tex);
        g_preview_normal_tex = nullptr;
    }
    if (g_device && g_preview_depth_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_depth_tex);
        g_preview_depth_tex = nullptr;
    }
    if (g_device && g_preview_msaa_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_msaa_tex);
        g_preview_msaa_tex = nullptr;
    }
    if (g_device && g_preview_gpu_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_gpu_tex);
        g_preview_gpu_tex = nullptr;
    }
    g_preview_w = 0;
    g_preview_h = 0;
}

bool EnsureTargets(int32_t width, int32_t height) {
    if (!g_device || !g_renderer || width <= 0 || height <= 0) {
        return false;
    }
    if (g_color_sdl_tex && g_tex_width == width && g_tex_height == height) {
        return true;
    }

    DestroyTargets();

    if (SDL_GPUTextureSupportsFormat(g_device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
        g_hdr_format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    } else {
        g_hdr_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    }

    if (SDL_GPUTextureSupportsSampleCount(g_device, g_hdr_format, SDL_GPU_SAMPLECOUNT_4)) {
        g_sample_count = SDL_GPU_SAMPLECOUNT_4;
    } else if (SDL_GPUTextureSupportsSampleCount(g_device, g_hdr_format, SDL_GPU_SAMPLECOUNT_2)) {
        g_sample_count = SDL_GPU_SAMPLECOUNT_2;
    } else {
        g_sample_count = SDL_GPU_SAMPLECOUNT_1;
    }

    SDL_GPUTextureCreateInfo color_info{};
    color_info.type = SDL_GPU_TEXTURETYPE_2D;
    color_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    color_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    color_info.width = static_cast<Uint32>(width);
    color_info.height = static_cast<Uint32>(height);
    color_info.layer_count_or_depth = 1;
    color_info.num_levels = 1;
    color_info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    g_color_gpu_tex = SDL_CreateGPUTexture(g_device, &color_info);
    if (!g_color_gpu_tex) {
        g_last_error = std::string("SDL_CreateGPUTexture(color): ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTargets();
        return false;
    }

    SDL_GPUTextureCreateInfo hdr_info = color_info;
    hdr_info.format = g_hdr_format;
    g_hdr_color_tex = SDL_CreateGPUTexture(g_device, &hdr_info);
    if (!g_hdr_color_tex) {
        g_last_error = std::string("SDL_CreateGPUTexture(hdr): ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTargets();
        return false;
    }

    g_bloom_w = std::max(1, width / 2);
    g_bloom_h = std::max(1, height / 2);
    SDL_GPUTextureCreateInfo bloom_info = hdr_info;
    bloom_info.width = static_cast<Uint32>(g_bloom_w);
    bloom_info.height = static_cast<Uint32>(g_bloom_h);
    g_bloom_tex_a = SDL_CreateGPUTexture(g_device, &bloom_info);
    g_bloom_tex_b = SDL_CreateGPUTexture(g_device, &bloom_info);
    {
        SDL_GPUTextureCreateInfo mni{};
        mni.type = SDL_GPU_TEXTURETYPE_2D;
        mni.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        mni.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        mni.width = static_cast<Uint32>(g_bloom_w);
        mni.height = static_cast<Uint32>(g_bloom_h);
        mni.layer_count_or_depth = 1;
        mni.num_levels = 1;
        mni.sample_count = SDL_GPU_SAMPLECOUNT_1;
        g_main_normal_tex = SDL_CreateGPUTexture(g_device, &mni);
        g_main_ssao_tex = SDL_CreateGPUTexture(g_device, &mni);

        SDL_GPUTextureCreateInfo sgi = bloom_info; // R16G16B16A16_FLOAT half-res
        g_main_ssgi_tex = SDL_CreateGPUTexture(g_device, &sgi);

        SDL_GPUTextureCreateInfo msdi{};
        msdi.type = SDL_GPU_TEXTURETYPE_2D;
        msdi.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        msdi.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        msdi.width = static_cast<Uint32>(g_bloom_w);
        msdi.height = static_cast<Uint32>(g_bloom_h);
        msdi.layer_count_or_depth = 1;
        msdi.num_levels = 1;
        msdi.sample_count = SDL_GPU_SAMPLECOUNT_1;
        g_main_ssao_depth_tex = SDL_CreateGPUTexture(g_device, &msdi);
    }
    if (!g_bloom_tex_a || !g_bloom_tex_b) {
        g_last_error = std::string("SDL_CreateGPUTexture(bloom): ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTargets();
        return false;
    }

    if (g_sample_count != SDL_GPU_SAMPLECOUNT_1) {
        SDL_GPUTextureCreateInfo msaa_info = hdr_info;
        msaa_info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        msaa_info.sample_count = g_sample_count;
        g_msaa_color_tex = SDL_CreateGPUTexture(g_device, &msaa_info);
        if (!g_msaa_color_tex) {
            g_sample_count = SDL_GPU_SAMPLECOUNT_1;
        }
    }

    SDL_GPUTextureCreateInfo depth_info{};
    depth_info.type = SDL_GPU_TEXTURETYPE_2D;
    depth_info.format = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    depth_info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    depth_info.width = static_cast<Uint32>(width);
    depth_info.height = static_cast<Uint32>(height);
    depth_info.layer_count_or_depth = 1;
    depth_info.num_levels = 1;
    depth_info.sample_count = g_sample_count;

    g_depth_format = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    g_depth_gpu_tex = SDL_CreateGPUTexture(g_device, &depth_info);
    if (!g_depth_gpu_tex) {
        g_depth_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        depth_info.format = g_depth_format;
        g_depth_gpu_tex = SDL_CreateGPUTexture(g_device, &depth_info);
    }
    if (!g_depth_gpu_tex) {
        g_last_error = std::string("SDL_CreateGPUTexture(depth): ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTargets();
        return false;
    }

    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, g_color_gpu_tex);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, height);
    SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
    g_color_sdl_tex = SDL_CreateTextureWithProperties(g_renderer, props);
    SDL_DestroyProperties(props);

    if (!g_color_sdl_tex) {
        g_last_error = std::string("SDL_CreateTextureWithProperties: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTargets();
        return false;
    }

    SDL_SetTextureBlendMode(g_color_sdl_tex, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(g_color_sdl_tex, SDL_SCALEMODE_LINEAR);
    g_tex_width = width;
    g_tex_height = height;

    SDL_Log("Renderer3D: initialized %dx%d offscreen 3D target (MSAA=%dx).", width, height,
            static_cast<int>(1 << static_cast<int>(g_sample_count)));
    return true;
}

bool EnsurePipelines() {
    if (g_terrain_pipeline && g_water_pipeline && g_model_pipeline && g_model_blend_pipeline &&
        g_preview_model_pipeline && g_preview_model_blend_pipeline && g_bloom_extract_pipeline &&
        g_bloom_blur_pipeline && g_bloom_composite_pipeline && g_shadow_pipeline && g_terrain_sampler &&
        g_shadow_tex && g_shadow_sampler) {
        return true;
    }
    if (!g_device) {
        return false;
    }

    DestroyPipelineResources();

    SDL_GPUShaderCreateInfo vs_info{};
    vs_info.code = kTerrainVsDxil;
    vs_info.code_size = kTerrainVsDxilSize;
    vs_info.entrypoint = "main";
    vs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    vs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    vs_info.num_uniform_buffers = 1;
    g_terrain_vs = SDL_CreateGPUShader(g_device, &vs_info);

    SDL_GPUShaderCreateInfo ps_info{};
    ps_info.code = kTerrainPsDxil;
    ps_info.code_size = kTerrainPsDxilSize;
    ps_info.entrypoint = "main";
    ps_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    ps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    ps_info.num_samplers = 3;
    ps_info.num_uniform_buffers = 1;
    g_terrain_ps = SDL_CreateGPUShader(g_device, &ps_info);

    SDL_GPUShaderCreateInfo wvs_info{};
    wvs_info.code = kWaterVsDxil;
    wvs_info.code_size = kWaterVsDxilSize;
    wvs_info.entrypoint = "main";
    wvs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    wvs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    wvs_info.num_uniform_buffers = 1;
    g_water_vs = SDL_CreateGPUShader(g_device, &wvs_info);

    SDL_GPUShaderCreateInfo wps_info{};
    wps_info.code = kWaterPsDxil;
    wps_info.code_size = kWaterPsDxilSize;
    wps_info.entrypoint = "main";
    wps_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    wps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    wps_info.num_samplers = 3;
    wps_info.num_uniform_buffers = 1;
    g_water_ps = SDL_CreateGPUShader(g_device, &wps_info);

    SDL_GPUShaderCreateInfo mvs_info{};
    mvs_info.code = kModelVsDxil;
    mvs_info.code_size = kModelVsDxilSize;
    mvs_info.entrypoint = "main";
    mvs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    mvs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    mvs_info.num_uniform_buffers = 1;
    g_model_vs = SDL_CreateGPUShader(g_device, &mvs_info);

    SDL_GPUShaderCreateInfo mps_info{};
    mps_info.code = kModelPsDxil;
    mps_info.code_size = kModelPsDxilSize;
    mps_info.entrypoint = "main";
    mps_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    mps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    mps_info.num_samplers = 5;
    mps_info.num_uniform_buffers = 1;
    g_model_ps = SDL_CreateGPUShader(g_device, &mps_info);

    SDL_GPUShaderCreateInfo svs_info{};
    svs_info.code = kShadowVsDxil;
    svs_info.code_size = kShadowVsDxilSize;
    svs_info.entrypoint = "main";
    svs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    svs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    svs_info.num_uniform_buffers = 1;
    g_shadow_vs = SDL_CreateGPUShader(g_device, &svs_info);

    SDL_GPUShaderCreateInfo sps_info{};
    sps_info.code = kShadowPsDxil;
    sps_info.code_size = kShadowPsDxilSize;
    sps_info.entrypoint = "main";
    sps_info.format = SDL_GPU_SHADERFORMAT_DXIL;
    sps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    g_shadow_ps = SDL_CreateGPUShader(g_device, &sps_info);

    if (!g_terrain_vs || !g_terrain_ps || !g_water_vs || !g_water_ps || !g_model_vs || !g_model_ps || !g_shadow_vs ||
        !g_shadow_ps) {
        g_last_error = std::string("SDL_CreateGPUShader: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyPipelineResources();
        return false;
    }

    SDL_GPUSamplerCreateInfo samp_info{};
    samp_info.min_filter = SDL_GPU_FILTER_LINEAR;
    samp_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    samp_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    samp_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samp_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samp_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samp_info.enable_anisotropy = true;
    samp_info.max_anisotropy = 8.0f;
    g_terrain_sampler = SDL_CreateGPUSampler(g_device, &samp_info);
    if (!g_terrain_sampler) {
        g_last_error = std::string("SDL_CreateGPUSampler: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyPipelineResources();
        return false;
    }

    SDL_GPUColorTargetDescription color_desc{};
    color_desc.format = g_hdr_format;

    // Terrain & Water pipelines
    {
        SDL_GPUVertexBufferDescription vb_desc{};
        vb_desc.slot = 0;
        vb_desc.pitch = sizeof(TerrainVertex);
        vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

        SDL_GPUVertexAttribute attrs[3]{};
        attrs[0].location = 0;
        attrs[0].buffer_slot = 0;
        attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[0].offset = 0;

        attrs[1].location = 1;
        attrs[1].buffer_slot = 0;
        attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[1].offset = sizeof(float) * 3;

        attrs[2].location = 2;
        attrs[2].buffer_slot = 0;
        attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        attrs[2].offset = sizeof(float) * 6;

        SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
        pipe_info.vertex_shader = g_terrain_vs;
        pipe_info.fragment_shader = g_terrain_ps;
        pipe_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        pipe_info.vertex_input_state.num_vertex_buffers = 1;
        pipe_info.vertex_input_state.vertex_attributes = attrs;
        pipe_info.vertex_input_state.num_vertex_attributes = 3;
        pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        pipe_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        pipe_info.depth_stencil_state.enable_depth_test = true;
        pipe_info.depth_stencil_state.enable_depth_write = true;
        pipe_info.target_info.color_target_descriptions = &color_desc;
        pipe_info.target_info.num_color_targets = 1;
        pipe_info.target_info.depth_stencil_format = g_depth_format;
        pipe_info.target_info.has_depth_stencil_target = true;
        pipe_info.multisample_state.sample_count = g_sample_count;

        g_terrain_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        SDL_GPUColorTargetDescription water_desc = color_desc;
        water_desc.blend_state.enable_blend = true;
        water_desc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        water_desc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        water_desc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        water_desc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        water_desc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        water_desc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        pipe_info.vertex_shader = g_water_vs;
        pipe_info.fragment_shader = g_water_ps;
        pipe_info.target_info.color_target_descriptions = &water_desc;
        pipe_info.depth_stencil_state.enable_depth_write = false;
        g_water_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        // Terrain 1x Normal+Depth pipeline for main-view SSAO
        SDL_GPUShaderCreateInfo tn_info{};
        tn_info.code = kTerrainNormalPsDxil;
        tn_info.code_size = kTerrainNormalPsDxilSize;
        tn_info.entrypoint = "main";
        tn_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        tn_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        g_terrain_ssao_normal_ps = SDL_CreateGPUShader(g_device, &tn_info);
        if (g_terrain_ssao_normal_ps) {
            SDL_GPUColorTargetDescription tn_ct{};
            tn_ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            SDL_GPUGraphicsPipelineCreateInfo tnp = pipe_info;
            tnp.vertex_shader = g_terrain_vs;
            tnp.fragment_shader = g_terrain_ssao_normal_ps;
            tnp.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
            tnp.depth_stencil_state.enable_depth_test = true;
            tnp.depth_stencil_state.enable_depth_write = true;
            tnp.target_info.color_target_descriptions = &tn_ct;
            tnp.target_info.num_color_targets = 1;
            tnp.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
            tnp.target_info.has_depth_stencil_target = true;
            g_terrain_ssao_normal_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &tnp);
        }
    }

    // Model pipeline
    {
        SDL_GPUVertexBufferDescription vb_desc{};
        vb_desc.slot = 0;
        vb_desc.pitch = sizeof(ModelVertex);
        vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

        SDL_GPUVertexAttribute attrs[4]{};
        attrs[0].location = 0;
        attrs[0].buffer_slot = 0;
        attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[0].offset = 0;

        attrs[1].location = 1;
        attrs[1].buffer_slot = 0;
        attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[1].offset = sizeof(float) * 3;

        attrs[2].location = 2;
        attrs[2].buffer_slot = 0;
        attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        attrs[2].offset = sizeof(float) * 6;

        attrs[3].location = 3;
        attrs[3].buffer_slot = 0;
        attrs[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        attrs[3].offset = sizeof(float) * 8;

        SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
        pipe_info.vertex_shader = g_model_vs;
        pipe_info.fragment_shader = g_model_ps;
        pipe_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        pipe_info.vertex_input_state.num_vertex_buffers = 1;
        pipe_info.vertex_input_state.vertex_attributes = attrs;
        pipe_info.vertex_input_state.num_vertex_attributes = 4;
        pipe_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        pipe_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        pipe_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        pipe_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        pipe_info.depth_stencil_state.enable_depth_test = true;
        pipe_info.depth_stencil_state.enable_depth_write = true;
        pipe_info.target_info.color_target_descriptions = &color_desc;
        pipe_info.target_info.num_color_targets = 1;
        pipe_info.target_info.depth_stencil_format = g_depth_format;
        pipe_info.target_info.has_depth_stencil_target = true;
        pipe_info.multisample_state.sample_count = g_sample_count;

        g_model_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        SDL_GPUColorTargetDescription blend_desc = color_desc;
        blend_desc.blend_state.enable_blend = true;
        blend_desc.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        blend_desc.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        blend_desc.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        blend_desc.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        blend_desc.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        blend_desc.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        pipe_info.target_info.color_target_descriptions = &blend_desc;
        pipe_info.depth_stencil_state.enable_depth_write = false;
        g_model_blend_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        // Preview pipelines target R8G8B8A8_UNORM directly
        SDL_GPUColorTargetDescription prev_desc{};
        prev_desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        pipe_info.target_info.color_target_descriptions = &prev_desc;
        pipe_info.depth_stencil_state.enable_depth_write = true;
        g_preview_model_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        SDL_GPUColorTargetDescription prev_blend_desc = prev_desc;
        prev_blend_desc.blend_state = blend_desc.blend_state;
        pipe_info.target_info.color_target_descriptions = &prev_blend_desc;
        pipe_info.depth_stencil_state.enable_depth_write = false;
        pipe_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
        g_preview_model_blend_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &pipe_info);

        // SSAO 1x Normal+Depth pre-pass pipeline
        SDL_GPUShaderCreateInfo sn_info{};
        sn_info.code = kSsaoNormalPsDxil;
        sn_info.code_size = kSsaoNormalPsDxilSize;
        sn_info.entrypoint = "main";
        sn_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        sn_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        g_ssao_normal_ps = SDL_CreateGPUShader(g_device, &sn_info);
        if (g_ssao_normal_ps) {
            SDL_GPUGraphicsPipelineCreateInfo np = pipe_info;
            np.fragment_shader = g_ssao_normal_ps;
            np.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            np.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
            np.depth_stencil_state.enable_depth_test = true;
            np.depth_stencil_state.enable_depth_write = true;
            np.target_info.color_target_descriptions = &prev_desc;
            np.target_info.num_color_targets = 1;
            np.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
            np.target_info.has_depth_stencil_target = true;
            g_ssao_normal_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &np);
        }
    }

    // Bloom / Post-process pipelines
    {
        SDL_GPUShaderCreateInfo fvs_info{};
        fvs_info.code = kFullscreenVsDxil;
        fvs_info.code_size = kFullscreenVsDxilSize;
        fvs_info.entrypoint = "main";
        fvs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        fvs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
        g_fullscreen_vs = SDL_CreateGPUShader(g_device, &fvs_info);

        SDL_GPUShaderCreateInfo be_info{};
        be_info.code = kBloomExtractPsDxil;
        be_info.code_size = kBloomExtractPsDxilSize;
        be_info.entrypoint = "main";
        be_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        be_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        be_info.num_samplers = 1;
        g_bloom_extract_ps = SDL_CreateGPUShader(g_device, &be_info);

        SDL_GPUShaderCreateInfo bb_info{};
        bb_info.code = kBloomBlurPsDxil;
        bb_info.code_size = kBloomBlurPsDxilSize;
        bb_info.entrypoint = "main";
        bb_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        bb_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        bb_info.num_samplers = 1;
        bb_info.num_uniform_buffers = 1;
        g_bloom_blur_ps = SDL_CreateGPUShader(g_device, &bb_info);

        SDL_GPUShaderCreateInfo bc_info{};
        bc_info.code = kBloomCompositePsDxil;
        bc_info.code_size = kBloomCompositePsDxilSize;
        bc_info.entrypoint = "main";
        bc_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        bc_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        bc_info.num_samplers = 2;
        g_bloom_composite_ps = SDL_CreateGPUShader(g_device, &bc_info);

        SDL_GPUSamplerCreateInfo ls_info{};
        ls_info.min_filter = SDL_GPU_FILTER_LINEAR;
        ls_info.mag_filter = SDL_GPU_FILTER_LINEAR;
        ls_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        ls_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        ls_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        ls_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        g_linear_clamp_sampler = SDL_CreateGPUSampler(g_device, &ls_info);

        if (g_fullscreen_vs && g_bloom_extract_ps && g_bloom_blur_ps && g_bloom_composite_ps &&
            g_linear_clamp_sampler) {
            SDL_GPUColorTargetDescription hdr_ct{};
            hdr_ct.format = g_hdr_format;
            SDL_GPUColorTargetDescription ldr_ct{};
            ldr_ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

            SDL_GPUGraphicsPipelineCreateInfo bp{};
            bp.vertex_shader = g_fullscreen_vs;
            bp.fragment_shader = g_bloom_extract_ps;
            bp.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            bp.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            bp.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            bp.target_info.num_color_targets = 1;
            bp.target_info.color_target_descriptions = &hdr_ct;
            g_bloom_extract_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &bp);

            bp.fragment_shader = g_bloom_blur_ps;
            g_bloom_blur_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &bp);

            bp.fragment_shader = g_bloom_composite_ps;
            bp.target_info.color_target_descriptions = &ldr_ct;
            g_bloom_composite_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &bp);
        }

        // SSAO compute & bilateral-composite pipelines
        SDL_GPUShaderCreateInfo sp_info{};
        sp_info.code = kSsaoPsDxil;
        sp_info.code_size = kSsaoPsDxilSize;
        sp_info.entrypoint = "main";
        sp_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        sp_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        sp_info.num_samplers = 2;
        sp_info.num_uniform_buffers = 1;
        g_ssao_ps = SDL_CreateGPUShader(g_device, &sp_info);

        SDL_GPUShaderCreateInfo sc_info{};
        sc_info.code = kSsaoCompositePsDxil;
        sc_info.code_size = kSsaoCompositePsDxilSize;
        sc_info.entrypoint = "main";
        sc_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        sc_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        sc_info.num_samplers = 2;
        sc_info.num_uniform_buffers = 1;
        g_ssao_composite_ps = SDL_CreateGPUShader(g_device, &sc_info);

        if (g_fullscreen_vs && g_ssao_ps && g_ssao_composite_ps) {
            SDL_GPUColorTargetDescription ssao_ct{};
            ssao_ct.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

            SDL_GPUGraphicsPipelineCreateInfo gp{};
            gp.vertex_shader = g_fullscreen_vs;
            gp.fragment_shader = g_ssao_ps;
            gp.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            gp.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            gp.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            gp.target_info.num_color_targets = 1;
            gp.target_info.color_target_descriptions = &ssao_ct;
            g_ssao_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &gp);

            SDL_GPUColorTargetDescription comp_ct = ssao_ct;
            comp_ct.blend_state.enable_blend = true;
            comp_ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            comp_ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_COLOR;
            comp_ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            comp_ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            comp_ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            comp_ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            gp.fragment_shader = g_ssao_composite_ps;
            gp.target_info.color_target_descriptions = &comp_ct;
            g_ssao_composite_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &gp);

            SDL_GPUColorTargetDescription main_comp_ct = comp_ct;
            main_comp_ct.format = g_hdr_format;
            gp.target_info.color_target_descriptions = &main_comp_ct;
            g_main_ssao_composite_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &gp);
        }

        // SSGI ray-march & additive bilateral-composite pipelines
        SDL_GPUShaderCreateInfo gi_info{};
        gi_info.code = kSsgiPsDxil;
        gi_info.code_size = kSsgiPsDxilSize;
        gi_info.entrypoint = "main";
        gi_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        gi_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        gi_info.num_samplers = 3;
        gi_info.num_uniform_buffers = 1;
        g_ssgi_ps = SDL_CreateGPUShader(g_device, &gi_info);

        SDL_GPUShaderCreateInfo gic_info{};
        gic_info.code = kSsgiCompositePsDxil;
        gic_info.code_size = kSsgiCompositePsDxilSize;
        gic_info.entrypoint = "main";
        gic_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        gic_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        gic_info.num_samplers = 2;
        gic_info.num_uniform_buffers = 1;
        g_ssgi_composite_ps = SDL_CreateGPUShader(g_device, &gic_info);

        if (g_fullscreen_vs && g_ssgi_ps && g_ssgi_composite_ps) {
            SDL_GPUColorTargetDescription gi_ct{};
            gi_ct.format = g_hdr_format;
            SDL_GPUGraphicsPipelineCreateInfo gp{};
            gp.vertex_shader = g_fullscreen_vs;
            gp.fragment_shader = g_ssgi_ps;
            gp.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            gp.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            gp.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            gp.target_info.num_color_targets = 1;
            gp.target_info.color_target_descriptions = &gi_ct;
            g_ssgi_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &gp);

            SDL_GPUColorTargetDescription gic_ct = gi_ct;
            gic_ct.blend_state.enable_blend = true;
            gic_ct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            gic_ct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            gic_ct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            gic_ct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            gic_ct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            gic_ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            gp.fragment_shader = g_ssgi_composite_ps;
            gp.target_info.color_target_descriptions = &gic_ct;
            g_ssgi_composite_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &gp);
        }

        // Screen-space deferred light quads pipeline + dynamic VB / static IB
        SDL_GPUShaderCreateInfo lvs_info{};
        lvs_info.code = kLightVsDxil;
        lvs_info.code_size = kLightVsDxilSize;
        lvs_info.entrypoint = "main";
        lvs_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        lvs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
        g_light_vs = SDL_CreateGPUShader(g_device, &lvs_info);

        SDL_GPUShaderCreateInfo lps_info{};
        lps_info.code = kLightPsDxil;
        lps_info.code_size = kLightPsDxilSize;
        lps_info.entrypoint = "main";
        lps_info.format = SDL_GPU_SHADERFORMAT_DXIL;
        lps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        lps_info.num_samplers = 2;
        lps_info.num_uniform_buffers = 1;
        g_light_ps = SDL_CreateGPUShader(g_device, &lps_info);

        if (g_light_vs && g_light_ps) {
            SDL_GPUVertexBufferDescription lvb_desc{};
            lvb_desc.slot = 0;
            lvb_desc.pitch = sizeof(LightQuadVertex);
            lvb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

            SDL_GPUVertexAttribute lattrs[4]{};
            lattrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0};
            lattrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, sizeof(float) * 2};
            lattrs[2] = {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, sizeof(float) * 6};
            lattrs[3] = {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, sizeof(float) * 10};

            SDL_GPUColorTargetDescription lct{};
            lct.format = g_hdr_format;
            lct.blend_state.enable_blend = true;
            lct.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            lct.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            lct.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
            lct.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
            lct.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
            lct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

            SDL_GPUGraphicsPipelineCreateInfo lp{};
            lp.vertex_shader = g_light_vs;
            lp.fragment_shader = g_light_ps;
            lp.vertex_input_state.vertex_buffer_descriptions = &lvb_desc;
            lp.vertex_input_state.num_vertex_buffers = 1;
            lp.vertex_input_state.vertex_attributes = lattrs;
            lp.vertex_input_state.num_vertex_attributes = 4;
            lp.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            lp.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            lp.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
            lp.target_info.num_color_targets = 1;
            lp.target_info.color_target_descriptions = &lct;
            g_deferred_light_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &lp);

            SDL_GPUBufferCreateInfo vbi{};
            vbi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
            vbi.size = static_cast<Uint32>(kMaxDeferredLights * 4 * sizeof(LightQuadVertex));
            g_light_vb = SDL_CreateGPUBuffer(g_device, &vbi);

            SDL_GPUBufferCreateInfo ibi{};
            ibi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
            ibi.size = static_cast<Uint32>(kMaxDeferredLights * 6 * sizeof(uint16_t));
            g_light_ib = SDL_CreateGPUBuffer(g_device, &ibi);

            if (g_ssgi_composite_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssgi_composite_pipeline);
            g_ssgi_composite_pipeline = nullptr;
        }
        if (g_ssgi_pipeline) {
            SDL_ReleaseGPUGraphicsPipeline(g_device, g_ssgi_pipeline);
            g_ssgi_pipeline = nullptr;
        }
        if (g_ssgi_composite_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssgi_composite_ps);
            g_ssgi_composite_ps = nullptr;
        }
        if (g_ssgi_ps) {
            SDL_ReleaseGPUShader(g_device, g_ssgi_ps);
            g_ssgi_ps = nullptr;
        }
        if (g_light_ib) {
                std::vector<uint16_t> idx(static_cast<size_t>(kMaxDeferredLights) * 6u);
                for (int32_t i = 0; i < kMaxDeferredLights; ++i) {
                    const uint16_t base = static_cast<uint16_t>(i * 4);
                    idx[i * 6 + 0] = base + 0;
                    idx[i * 6 + 1] = base + 1;
                    idx[i * 6 + 2] = base + 2;
                    idx[i * 6 + 3] = base + 0;
                    idx[i * 6 + 4] = base + 2;
                    idx[i * 6 + 5] = base + 3;
                }
                SDL_GPUTransferBufferCreateInfo tbi{};
                tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                tbi.size = ibi.size;
                if (SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi)) {
                    if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                        std::memcpy(mapped, idx.data(), ibi.size);
                        SDL_UnmapGPUTransferBuffer(g_device, tb);
                    }
                    if (SDL_GPUCommandBuffer* ucmd = SDL_AcquireGPUCommandBuffer(g_device)) {
                        if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(ucmd)) {
                            SDL_GPUTransferBufferLocation src{tb, 0};
                            SDL_GPUBufferRegion dst{g_light_ib, 0, ibi.size};
                            SDL_UploadToGPUBuffer(cp, &src, &dst, false);
                            SDL_EndGPUCopyPass(cp);
                        }
                        SDL_SubmitGPUCommandBuffer(ucmd);
                    }
                    SDL_ReleaseGPUTransferBuffer(g_device, tb);
                }
            }
        }
    }

    // Shadow map texture, sampler, and depth-only pipeline
    {
        SDL_GPUTextureCreateInfo st_info{};
        st_info.type = SDL_GPU_TEXTURETYPE_2D;
        st_info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        st_info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        st_info.width = kShadowMapSize;
        st_info.height = kShadowMapSize;
        st_info.layer_count_or_depth = 1;
        st_info.num_levels = 1;
        st_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        g_shadow_tex = SDL_CreateGPUTexture(g_device, &st_info);

        SDL_GPUSamplerCreateInfo ss_info{};
        ss_info.min_filter = SDL_GPU_FILTER_NEAREST;
        ss_info.mag_filter = SDL_GPU_FILTER_NEAREST;
        ss_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        ss_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        ss_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        ss_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        g_shadow_sampler = SDL_CreateGPUSampler(g_device, &ss_info);

        SDL_GPUVertexBufferDescription vb_desc{};
        vb_desc.slot = 0;
        vb_desc.pitch = sizeof(ModelVertex);
        vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

        SDL_GPUVertexAttribute attrs[4]{};
        attrs[0].location = 0;
        attrs[0].buffer_slot = 0;
        attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[0].offset = 0;
        attrs[1].location = 1;
        attrs[1].buffer_slot = 0;
        attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[1].offset = sizeof(float) * 3;
        attrs[2].location = 2;
        attrs[2].buffer_slot = 0;
        attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        attrs[2].offset = sizeof(float) * 6;
        attrs[3].location = 3;
        attrs[3].buffer_slot = 0;
        attrs[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
        attrs[3].offset = sizeof(float) * 8;

        SDL_GPUGraphicsPipelineCreateInfo sp_info{};
        sp_info.vertex_shader = g_shadow_vs;
        sp_info.fragment_shader = g_shadow_ps;
        sp_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        sp_info.vertex_input_state.num_vertex_buffers = 1;
        sp_info.vertex_input_state.vertex_attributes = attrs;
        sp_info.vertex_input_state.num_vertex_attributes = 4;
        sp_info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        sp_info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        sp_info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        sp_info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        sp_info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        sp_info.depth_stencil_state.enable_depth_test = true;
        sp_info.depth_stencil_state.enable_depth_write = true;
        sp_info.target_info.num_color_targets = 0;
        sp_info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        sp_info.target_info.has_depth_stencil_target = true;

        g_shadow_pipeline = SDL_CreateGPUGraphicsPipeline(g_device, &sp_info);
    }

    if (!g_terrain_pipeline || !g_model_pipeline || !g_model_blend_pipeline || !g_shadow_pipeline || !g_shadow_tex ||
        !g_shadow_sampler) {
        g_last_error = std::string("SDL_CreateGPUGraphicsPipeline: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyPipelineResources();
        return false;
    }

    return true;
}

void EnsureModelsLoaded() {
    if (!g_device) {
        return;
    }

    auto create_1x1_tex = [&](const uint8_t rgba[4]) -> SDL_GPUTexture* {
        SDL_GPUTextureCreateInfo tex_info{};
        tex_info.type = SDL_GPU_TEXTURETYPE_2D;
        tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tex_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tex_info.width = 1;
        tex_info.height = 1;
        tex_info.layer_count_or_depth = 1;
        tex_info.num_levels = 1;
        tex_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUTexture* tex = SDL_CreateGPUTexture(g_device, &tex_info);
        if (tex) {
            SDL_GPUTransferBufferCreateInfo tb_info{};
            tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
            tb_info.size = 4;
            if (SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tb_info)) {
                if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                    std::memcpy(mapped, rgba, 4);
                    SDL_UnmapGPUTransferBuffer(g_device, tb);
                }
                if (SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g_device)) {
                    if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd)) {
                        SDL_GPUTextureTransferInfo tti{tb, 0, 0, 0};
                        SDL_GPUTextureRegion reg{};
                        reg.texture = tex;
                        reg.w = 1;
                        reg.h = 1;
                        reg.d = 1;
                        SDL_UploadToGPUTexture(cp, &tti, &reg, false);
                        SDL_EndGPUCopyPass(cp);
                    }
                    SDL_SubmitGPUCommandBuffer(cmd);
                }
                SDL_ReleaseGPUTransferBuffer(g_device, tb);
            }
        }
        return tex;
    };

    if (!g_white_tex) {
        const uint8_t white[4] = {255, 255, 255, 255};
        g_white_tex = create_1x1_tex(white);
    }
    if (!g_flat_normal_tex) {
        const uint8_t flat_n[4] = {128, 128, 255, 255};
        g_flat_normal_tex = create_1x1_tex(flat_n);
    }

    if (!g_box_ready) {
        g_box_ready = ModelLoader3D_CreateBox(g_device, g_box_model);
    }

    if (!g_models_loaded) {
        StartAsyncPreload();
        if (!g_preload.done.load()) {
            return;
        }
        if (g_preload.thread.joinable()) {
            g_preload.thread.join();
        }

        std::lock_guard<std::mutex> lock(g_preload.mutex);
        if (!g_preload.shared_uploaded) {
            g_preload.shared_uploaded = true;
            if (g_preload.has_pad_1x1) {
                g_pad_1x1_ready = ModelLoader3D_UploadCpuModel(g_device, g_preload.pad_1x1, g_pad_1x1);
                g_preload.pad_1x1 = {};
            }
            if (g_preload.has_pad_2x2) {
                g_pad_2x2_ready = ModelLoader3D_UploadCpuModel(g_device, g_preload.pad_2x2, g_pad_2x2);
                g_preload.pad_2x2 = {};
            }
            if (g_preload.has_base_block) {
                g_base_block_ready = ModelLoader3D_UploadCpuModel(g_device, g_preload.base_block, g_base_block);
                g_preload.base_block = {};
            }
            if (g_preload.has_connector_arm) {
                g_connector_arm_ready = ModelLoader3D_UploadCpuModel(g_device, g_preload.connector_arm, g_connector_arm);
                g_preload.connector_arm = {};
            }
            if (g_preload.has_preview_platform) {
                g_preview_platform_ready =
                    ModelLoader3D_UploadCpuModel(g_device, g_preload.preview_platform, g_preview_platform);
                g_preload.preview_platform = {};
            }
            if (g_preload.has_preview_bg) {
                g_preview_bg_cpu = std::move(g_preload.preview_bg);
                g_preview_bg_ready = true;
                g_preload.has_preview_bg = false;
            }
        }
        constexpr size_t kMaxUploadsPerFrame = 6;
        size_t uploaded = 0;
        while (!g_preload.units.empty() && uploaded < kMaxUploadsPerFrame) {
            auto& entry = g_preload.units.back();
            LoadedModel model;
            if (ModelLoader3D_UploadCpuModel(g_device, entry.second, model)) {
                g_unit_models.emplace(entry.first, std::move(model));
            }
            g_preload.units.pop_back();
            ++uploaded;
        }
        if (g_preload.units.empty()) {
            g_models_loaded = true;
        }
    }
}

bool EnsureTerrain(const World* world) {
    if (!world || !g_device) {
        return false;
    }
    const Point map_size = world->GetMapSize();
    const uint16_t* tile_ids = world->GetTileIds();
    const uint8_t* tile_buf = world->GetTileBuffer();
    SDL_Palette* pal = Svga_GetPalette();
    if (map_size.x <= 0 || map_size.y <= 0 || !tile_ids || !tile_buf || !pal || !pal->colors) {
        return false;
    }

    uint32_t pal_bright_sum = 0;
    const int32_t ncolors = std::min(pal->ncolors, 256);
    for (int32_t i = 0; i < ncolors; ++i) {
        const SDL_Color& c = pal->colors[i];
        pal_bright_sum += static_cast<uint32_t>(c.r) + c.g + c.b;
    }
    if (pal_bright_sum == 0) {
        return g_terrain_tex && g_terrain_vb && g_terrain_ib;
    }

    if (g_terrain_world == world && g_terrain_map_w == map_size.x && g_terrain_map_h == map_size.y &&
        g_terrain_tex && g_terrain_vb && g_terrain_ib) {
        return true;
    }

    DestroyTerrainResources();

    constexpr int32_t kSample = 32;
    constexpr int32_t kStep = GFX_MAP_TILE_SIZE / kSample;
    const int32_t tex_w = map_size.x * kSample;
    const int32_t tex_h = map_size.y * kSample;
    const size_t tex_bytes = static_cast<size_t>(tex_w) * static_cast<size_t>(tex_h) * 4u;

    std::vector<uint8_t> rgba(tex_bytes);
    for (int32_t ty = 0; ty < map_size.y; ++ty) {
        for (int32_t tx = 0; tx < map_size.x; ++tx) {
            const uint16_t tid = tile_ids[ty * map_size.x + tx];
            const uint8_t* src_tile = &tile_buf[static_cast<size_t>(tid) * GFX_MAP_TILE_SIZE * GFX_MAP_TILE_SIZE];
            for (int32_t py = 0; py < kSample; ++py) {
                const uint8_t* src_row = &src_tile[(py * kStep) * GFX_MAP_TILE_SIZE];
                uint8_t* dst_row = &rgba[(static_cast<size_t>(ty * kSample + py) * tex_w + tx * kSample) * 4u];
                for (int32_t px = 0; px < kSample; ++px) {
                    const uint8_t idx = src_row[px * kStep];
                    const SDL_Color& c = pal->colors[idx];
                    dst_row[px * 4 + 0] = c.r;
                    dst_row[px * 4 + 1] = c.g;
                    dst_row[px * 4 + 2] = c.b;
                    dst_row[px * 4 + 3] = 255;
                }
            }
        }
    }

    SDL_GPUTextureCreateInfo tex_info{};
    tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tex_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tex_info.width = static_cast<Uint32>(tex_w);
    tex_info.height = static_cast<Uint32>(tex_h);
    tex_info.layer_count_or_depth = 1;
    tex_info.num_levels = 1;
    tex_info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    g_terrain_tex = SDL_CreateGPUTexture(g_device, &tex_info);
    if (!g_terrain_tex) {
        g_last_error = std::string("SDL_CreateGPUTexture(terrain): ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        DestroyTerrainResources();
        return false;
    }

    const float mw = static_cast<float>(map_size.x);
    const float mh = static_cast<float>(map_size.y);

    // 1. Compute per-tile surface flags, luminance, and native map water/shore colors
    const int32_t num_tiles = map_size.x * map_size.y;
    std::vector<uint8_t> tile_surf(static_cast<size_t>(num_tiles));
    std::vector<float> tile_lum(static_cast<size_t>(num_tiles));
    double water_r_sum = 0.0, water_g_sum = 0.0, water_b_sum = 0.0;
    uint64_t water_px_count = 0;

    for (int32_t ty = 0; ty < map_size.y; ++ty) {
        for (int32_t tx = 0; tx < map_size.x; ++tx) {
            const int32_t idx = ty * map_size.x + tx;
            const uint8_t s = world->GetSurfaceType(tx, ty);
            tile_surf[idx] = s;
            uint32_t sum_lum = 0;
            for (int32_t py = 0; py < kSample; py += 4) {
                const uint8_t* row = &rgba[(static_cast<size_t>(ty * kSample + py) * tex_w + tx * kSample) * 4u];
                for (int32_t px = 0; px < kSample; px += 4) {
                    const uint8_t r = row[px * 4 + 0];
                    const uint8_t g = row[px * 4 + 1];
                    const uint8_t b = row[px * 4 + 2];
                    sum_lum += static_cast<uint32_t>(r) + g + b;
                    if (s == SURFACE_TYPE_WATER) {
                        water_r_sum += r;
                        water_g_sum += g;
                        water_b_sum += b;
                        ++water_px_count;
                    }
                }
            }
            const float samples = static_cast<float>((kSample / 4) * (kSample / 4) * 3 * 255);
            tile_lum[idx] = static_cast<float>(sum_lum) / samples;
        }
    }

    float water_r = 50.0f, water_g = 90.0f, water_b = 140.0f;
    float water_thresh = 42.0f;
    if (water_px_count > 0) {
        water_r = static_cast<float>(water_r_sum / static_cast<double>(water_px_count));
        water_g = static_cast<float>(water_g_sum / static_cast<double>(water_px_count));
        water_b = static_cast<float>(water_b_sum / static_cast<double>(water_px_count));

        double dist_sum = 0.0, dist_sq_sum = 0.0;
        for (int32_t ty = 0; ty < map_size.y; ++ty) {
            for (int32_t tx = 0; tx < map_size.x; ++tx) {
                if (tile_surf[ty * map_size.x + tx] != SURFACE_TYPE_WATER) {
                    continue;
                }
                for (int32_t py = 0; py < kSample; py += 4) {
                    const uint8_t* row = &rgba[(static_cast<size_t>(ty * kSample + py) * tex_w + tx * kSample) * 4u];
                    for (int32_t px = 0; px < kSample; px += 4) {
                        const float dr = static_cast<float>(row[px * 4 + 0]) - water_r;
                        const float dg = static_cast<float>(row[px * 4 + 1]) - water_g;
                        const float db = static_cast<float>(row[px * 4 + 2]) - water_b;
                        const float d = std::sqrt(dr * dr + dg * dg + db * db);
                        dist_sum += d;
                        dist_sq_sum += static_cast<double>(d) * d;
                    }
                }
            }
        }
        const double mean_d = dist_sum / static_cast<double>(water_px_count);
        const double var_d = std::max(0.0, dist_sq_sum / static_cast<double>(water_px_count) - mean_d * mean_d);
        water_thresh = std::clamp(static_cast<float>(mean_d + 2.5 * std::sqrt(var_d)), 26.0f, 68.0f);
    }
    g_terrain_water_rgb[0] = water_r / 255.0f;
    g_terrain_water_rgb[1] = water_g / 255.0f;
    g_terrain_water_rgb[2] = water_b / 255.0f;

    auto get_surf = [&](int32_t x, int32_t y) -> uint8_t {
        x = std::clamp(x, 0, map_size.x - 1);
        y = std::clamp(y, 0, map_size.y - 1);
        return tile_surf[y * map_size.x + x];
    };

    // 1b. Build high-res organic water mask (half of terrain tex: 16x16 per tile)
    const int32_t mask_w = tex_w / 2;
    const int32_t mask_h = tex_h / 2;
    const size_t mask_count = static_cast<size_t>(mask_w) * static_cast<size_t>(mask_h);
    std::vector<float> raw_mask(mask_count, 0.0f);
    double shore_r_sum = 0.0, shore_g_sum = 0.0, shore_b_sum = 0.0;
    uint64_t shore_px_count = 0;

    for (int32_t my = 0; my < mask_h; ++my) {
        const int32_t ty = my / (kSample / 2);
        const int32_t py = (my % (kSample / 2)) * 2;
        for (int32_t mx = 0; mx < mask_w; ++mx) {
            const int32_t tx = mx / (kSample / 2);
            const int32_t px = (mx % (kSample / 2)) * 2;
            const uint8_t s = tile_surf[ty * map_size.x + tx];
            bool check_shore_px = (s == SURFACE_TYPE_COAST);
            if (!check_shore_px && s == SURFACE_TYPE_LAND) {
                for (int ny = -1; ny <= 1 && !check_shore_px; ++ny) {
                    for (int nx = -1; nx <= 1; ++nx) {
                        const uint8_t ns = get_surf(tx + nx, ty + ny);
                        if (ns == SURFACE_TYPE_COAST || ns == SURFACE_TYPE_WATER) {
                            check_shore_px = true;
                            break;
                        }
                    }
                }
            }
            float mval = 0.0f;
            if (s == SURFACE_TYPE_WATER) {
                mval = 1.0f;
            } else if (check_shore_px && water_px_count > 0) {
                int w_hits = 0;
                for (int dy = 0; dy < 2; ++dy) {
                    const uint8_t* row = &rgba[(static_cast<size_t>(ty * kSample + py + dy) * tex_w + tx * kSample + px) * 4u];
                    for (int dx = 0; dx < 2; ++dx) {
                        const float r = static_cast<float>(row[dx * 4 + 0]);
                        const float g = static_cast<float>(row[dx * 4 + 1]);
                        const float b = static_cast<float>(row[dx * 4 + 2]);
                        const float dr = r - water_r;
                        const float dg = g - water_g;
                        const float db = b - water_b;
                        if (std::sqrt(dr * dr + dg * dg + db * db) < water_thresh) {
                            ++w_hits;
                        } else if (s == SURFACE_TYPE_COAST) {
                            shore_r_sum += r;
                            shore_g_sum += g;
                            shore_b_sum += b;
                            ++shore_px_count;
                        }
                    }
                }
                mval = static_cast<float>(w_hits) * 0.25f;
            }
            raw_mask[static_cast<size_t>(my) * mask_w + mx] = mval;
        }
    }

    if (shore_px_count > 0) {
        g_terrain_shore_rgb[0] = static_cast<float>(shore_r_sum / (static_cast<double>(shore_px_count) * 255.0));
        g_terrain_shore_rgb[1] = static_cast<float>(shore_g_sum / (static_cast<double>(shore_px_count) * 255.0));
        g_terrain_shore_rgb[2] = static_cast<float>(shore_b_sum / (static_cast<double>(shore_px_count) * 255.0));
    } else {
        g_terrain_shore_rgb[0] = 0.42f;
        g_terrain_shore_rgb[1] = 0.34f;
        g_terrain_shore_rgb[2] = 0.24f;
    }

    // Separable box blur (radius = 6 texels -> ~0.375 tile shoreline falloff)
    constexpr int32_t kBlurR = 6;
    std::vector<float> blur_tmp(mask_count, 0.0f);
    std::vector<float> blur_mask(mask_count, 0.0f);
    for (int32_t y = 0; y < mask_h; ++y) {
        const float* src = &raw_mask[static_cast<size_t>(y) * mask_w];
        float* dst = &blur_tmp[static_cast<size_t>(y) * mask_w];
        float acc = src[0] * static_cast<float>(kBlurR + 1);
        for (int32_t i = 1; i <= kBlurR; ++i) {
            acc += src[std::min(mask_w - 1, i)];
        }
        const float inv = 1.0f / static_cast<float>(2 * kBlurR + 1);
        for (int32_t x = 0; x < mask_w; ++x) {
            dst[x] = acc * inv;
            acc += src[std::min(mask_w - 1, x + kBlurR + 1)] - src[std::max(0, x - kBlurR)];
        }
    }
    for (int32_t x = 0; x < mask_w; ++x) {
        float acc = blur_tmp[x] * static_cast<float>(kBlurR + 1);
        for (int32_t i = 1; i <= kBlurR; ++i) {
            acc += blur_tmp[static_cast<size_t>(std::min(mask_h - 1, i)) * mask_w + x];
        }
        const float inv = 1.0f / static_cast<float>(2 * kBlurR + 1);
        for (int32_t y = 0; y < mask_h; ++y) {
            blur_mask[static_cast<size_t>(y) * mask_w + x] = acc * inv;
            acc += blur_tmp[static_cast<size_t>(std::min(mask_h - 1, y + kBlurR + 1)) * mask_w + x] -
                   blur_tmp[static_cast<size_t>(std::max(0, y - kBlurR)) * mask_w + x];
        }
    }

    std::vector<uint8_t> water_depth_bytes(mask_count, 0);
    for (int32_t my = 0; my < mask_h; ++my) {
        const int32_t ty = my / (kSample / 2);
        for (int32_t mx = 0; mx < mask_w; ++mx) {
            const int32_t tx = mx / (kSample / 2);
            const uint8_t s = tile_surf[ty * map_size.x + tx];
            const size_t m_idx = static_cast<size_t>(my) * mask_w + mx;
            float d = 0.0f;
            if (s == SURFACE_TYPE_WATER || s == SURFACE_TYPE_COAST || s == SURFACE_TYPE_LAND) {
                d = std::clamp((blur_mask[m_idx] - 0.34f) / 0.66f, 0.0f, 1.0f);
                if (s == SURFACE_TYPE_WATER) {
                    d = std::max(d, 0.28f);
                } else if (s == SURFACE_TYPE_LAND && raw_mask[m_idx] < 0.05f && blur_mask[m_idx] < 0.40f) {
                    d = 0.0f;
                }
            }
            // Add deterministic seeded seabed shoal/trench variation offshore
            if (d > 0.15f) {
                const float wx = static_cast<float>(mx) * 0.0625f;
                const float wz = static_cast<float>(my) * 0.0625f;
                const float shoal = std::sin(wx * 0.45f + 1.3f) * std::cos(wz * 0.42f - 0.7f) * 0.18f +
                                    std::sin((wx + wz) * 0.95f) * 0.09f;
                d = std::clamp(d + shoal * std::min(1.0f, (d - 0.15f) * 2.5f), 0.15f, 1.0f);
            }
            water_depth_bytes[m_idx] = static_cast<uint8_t>(d * 255.0f + 0.5f);
        }
    }

    std::vector<float> tile_h(static_cast<size_t>(num_tiles), 0.0f);
    for (int32_t ty = 0; ty < map_size.y; ++ty) {
        for (int32_t tx = 0; tx < map_size.x; ++tx) {
            const int32_t idx = ty * map_size.x + tx;
            const uint8_t s = tile_surf[idx];
            const bool all_same = (get_surf(tx - 1, ty) == s && get_surf(tx + 1, ty) == s &&
                                   get_surf(tx, ty - 1) == s && get_surf(tx, ty + 1) == s);
            if (s == SURFACE_TYPE_NONE) {
                const float lum = tile_lum[idx];
                tile_h[idx] = all_same ? (0.55f + lum * 0.45f) : (0.30f + lum * 0.30f);
            } else {
                tile_h[idx] = 0.0f;
            }
        }
    }

    // 2. Build 2x2 subdivided vertex heightfield (pinning LAND-touching vertices to 0.0f,
    //    and depressing water/coast vertices using the organic water_depth_bytes mask)
    const int32_t grid_w = map_size.x * 2 + 1;
    const int32_t grid_h = map_size.y * 2 + 1;
    const size_t num_verts = static_cast<size_t>(grid_w) * static_cast<size_t>(grid_h);
    std::vector<float> hfield(num_verts, 0.0f);
    std::vector<uint8_t> pinned_land(num_verts, 0);

    for (int32_t vy = 0; vy < grid_h; ++vy) {
        const int32_t my = std::clamp((vy * mask_h) / (grid_h - 1), 0, mask_h - 1);
        for (int32_t vx = 0; vx < grid_w; ++vx) {
            const int32_t mx = std::clamp((vx * mask_w) / (grid_w - 1), 0, mask_w - 1);
            const int32_t tx0 = std::clamp((vx - 1) / 2, 0, map_size.x - 1);
            const int32_t tx1 = std::clamp(vx / 2, 0, map_size.x - 1);
            const int32_t ty0 = std::clamp((vy - 1) / 2, 0, map_size.y - 1);
            const int32_t ty1 = std::clamp(vy / 2, 0, map_size.y - 1);

            const int32_t t_idx[4] = {
                ty0 * map_size.x + tx0,
                ty0 * map_size.x + tx1,
                ty1 * map_size.x + tx0,
                ty1 * map_size.x + tx1,
            };
            bool touches_land = false;
            bool touches_blocked = false;
            float blocked_sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                if (tile_surf[t_idx[k]] == SURFACE_TYPE_LAND) {
                    touches_land = true;
                } else if (tile_surf[t_idx[k]] == SURFACE_TYPE_NONE) {
                    touches_blocked = true;
                }
                blocked_sum += tile_h[t_idx[k]];
            }
            const size_t v_idx = static_cast<size_t>(vy) * static_cast<size_t>(grid_w) + static_cast<size_t>(vx);
            const float w_depth = static_cast<float>(water_depth_bytes[static_cast<size_t>(my) * mask_w + mx]) / 255.0f;
            if (w_depth > 0.02f && !touches_blocked) {
                hfield[v_idx] = -0.48f * w_depth;
            } else if (touches_land) {
                hfield[v_idx] = 0.0f;
                pinned_land[v_idx] = 1;
            } else {
                hfield[v_idx] = blocked_sum * 0.25f;
            }
        }
    }

    // Smooth non-land vertices once for natural slopes
    std::vector<float> h_smooth = hfield;
    for (int32_t vy = 1; vy < grid_h - 1; ++vy) {
        for (int32_t vx = 1; vx < grid_w - 1; ++vx) {
            const size_t v_idx = static_cast<size_t>(vy) * static_cast<size_t>(grid_w) + static_cast<size_t>(vx);
            if (pinned_land[v_idx]) {
                continue;
            }
            h_smooth[v_idx] = (hfield[v_idx] * 4.0f + hfield[v_idx - 1] + hfield[v_idx + 1] +
                               hfield[v_idx - grid_w] + hfield[v_idx + grid_w]) *
                              0.125f;
        }
    }
    hfield.swap(h_smooth);

    // 3. Build TerrainVertex array with central-difference normals
    std::vector<TerrainVertex> verts(num_verts);
    for (int32_t vy = 0; vy < grid_h; ++vy) {
        for (int32_t vx = 0; vx < grid_w; ++vx) {
            const size_t v_idx = static_cast<size_t>(vy) * static_cast<size_t>(grid_w) + static_cast<size_t>(vx);
            const float y = hfield[v_idx];
            const float hl = hfield[static_cast<size_t>(vy) * grid_w + std::max(0, vx - 1)];
            const float hr = hfield[static_cast<size_t>(vy) * grid_w + std::min(grid_w - 1, vx + 1)];
            const float hd = hfield[static_cast<size_t>(std::max(0, vy - 1)) * grid_w + vx];
            const float hu = hfield[static_cast<size_t>(std::min(grid_h - 1, vy + 1)) * grid_w + vx];
            float nx = hl - hr;
            float ny = 1.0f;  // 2 * 0.5 world step
            float nz = hd - hu;
            const float nlen = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nlen > 1e-6f) {
                nx /= nlen;
                ny /= nlen;
                nz /= nlen;
            }
            const float wx = static_cast<float>(vx) * 0.5f;
            const float wz = static_cast<float>(vy) * 0.5f;
            verts[v_idx] = {wx, y, wz, nx, ny, nz, wx / mw, wz / mh};
        }
    }

    const int32_t quad_w = grid_w - 1;
    const int32_t quad_h = grid_h - 1;
    std::vector<uint32_t> indices(static_cast<size_t>(quad_w) * static_cast<size_t>(quad_h) * 6u);
    size_t ii = 0;
    for (int32_t qy = 0; qy < quad_h; ++qy) {
        for (int32_t qx = 0; qx < quad_w; ++qx) {
            const uint32_t i0 = static_cast<uint32_t>(qy * grid_w + qx);
            const uint32_t i1 = i0 + 1;
            const uint32_t i2 = i0 + static_cast<uint32_t>(grid_w) + 1;
            const uint32_t i3 = i0 + static_cast<uint32_t>(grid_w);
            indices[ii++] = i0;
            indices[ii++] = i1;
            indices[ii++] = i2;
            indices[ii++] = i0;
            indices[ii++] = i2;
            indices[ii++] = i3;
        }
    }
    g_terrain_index_count = static_cast<Uint32>(indices.size());

    const TerrainVertex water_verts[4] = {
        {0.0f, -0.02f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f},
        {mw, -0.02f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f},
        {mw, -0.02f, mh, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f},
        {0.0f, -0.02f, mh, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    };
    const uint16_t water_indices[6] = {0, 1, 2, 0, 2, 3};

    SDL_GPUTextureCreateInfo depth_tex_info{};
    depth_tex_info.type = SDL_GPU_TEXTURETYPE_2D;
    depth_tex_info.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    depth_tex_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    depth_tex_info.width = static_cast<Uint32>(mask_w);
    depth_tex_info.height = static_cast<Uint32>(mask_h);
    depth_tex_info.layer_count_or_depth = 1;
    depth_tex_info.num_levels = 1;
    depth_tex_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    g_water_depth_tex = SDL_CreateGPUTexture(g_device, &depth_tex_info);

    const size_t verts_bytes = verts.size() * sizeof(TerrainVertex);
    const size_t indices_bytes = indices.size() * sizeof(uint32_t);

    SDL_GPUBufferCreateInfo vb_info{};
    vb_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    vb_info.size = static_cast<Uint32>(verts_bytes);
    g_terrain_vb = SDL_CreateGPUBuffer(g_device, &vb_info);

    SDL_GPUBufferCreateInfo ib_info{};
    ib_info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    ib_info.size = static_cast<Uint32>(indices_bytes);
    g_terrain_ib = SDL_CreateGPUBuffer(g_device, &ib_info);

    SDL_GPUBufferCreateInfo wvb_info{};
    wvb_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    wvb_info.size = sizeof(water_verts);
    g_water_vb = SDL_CreateGPUBuffer(g_device, &wvb_info);

    SDL_GPUBufferCreateInfo wib_info{};
    wib_info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    wib_info.size = sizeof(water_indices);
    g_water_ib = SDL_CreateGPUBuffer(g_device, &wib_info);

    if (!g_water_depth_tex || !g_terrain_vb || !g_terrain_ib || !g_water_vb || !g_water_ib) {
        DestroyTerrainResources();
        return false;
    }

    const size_t depth_bytes = water_depth_bytes.size();
    const Uint32 total_upload =
        static_cast<Uint32>(tex_bytes + depth_bytes + verts_bytes + indices_bytes + sizeof(water_verts) + sizeof(water_indices));
    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tb_info.size = total_upload;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tb_info);
    if (!tb) {
        DestroyTerrainResources();
        return false;
    }

    uint8_t* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(g_device, tb, false));
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(g_device, tb);
        DestroyTerrainResources();
        return false;
    }

    size_t off = 0;
    const Uint32 off_tex = static_cast<Uint32>(off);
    std::memcpy(mapped + off, rgba.data(), tex_bytes);
    off += tex_bytes;
    const Uint32 off_depth = static_cast<Uint32>(off);
    std::memcpy(mapped + off, water_depth_bytes.data(), depth_bytes);
    off += depth_bytes;
    const Uint32 off_vb = static_cast<Uint32>(off);
    std::memcpy(mapped + off, verts.data(), verts_bytes);
    off += verts_bytes;
    const Uint32 off_ib = static_cast<Uint32>(off);
    std::memcpy(mapped + off, indices.data(), indices_bytes);
    off += indices_bytes;
    const Uint32 off_wvb = static_cast<Uint32>(off);
    std::memcpy(mapped + off, water_verts, sizeof(water_verts));
    off += sizeof(water_verts);
    const Uint32 off_wib = static_cast<Uint32>(off);
    std::memcpy(mapped + off, water_indices, sizeof(water_indices));
    SDL_UnmapGPUTransferBuffer(g_device, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g_device);
    if (!cmd) {
        SDL_ReleaseGPUTransferBuffer(g_device, tb);
        DestroyTerrainResources();
        return false;
    }

    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass) {
        SDL_GPUTextureTransferInfo tti{tb, off_tex, 0, 0};
        SDL_GPUTextureRegion region{};
        region.texture = g_terrain_tex;
        region.w = static_cast<Uint32>(tex_w);
        region.h = static_cast<Uint32>(tex_h);
        region.d = 1;
        SDL_UploadToGPUTexture(copy_pass, &tti, &region, false);

        SDL_GPUTextureTransferInfo dti{tb, off_depth, 0, 0};
        SDL_GPUTextureRegion dreg{};
        dreg.texture = g_water_depth_tex;
        dreg.w = static_cast<Uint32>(mask_w);
        dreg.h = static_cast<Uint32>(mask_h);
        dreg.d = 1;
        SDL_UploadToGPUTexture(copy_pass, &dti, &dreg, false);

        SDL_GPUTransferBufferLocation vb_src{tb, off_vb};
        SDL_GPUBufferRegion vb_dst{g_terrain_vb, 0, static_cast<Uint32>(verts_bytes)};
        SDL_UploadToGPUBuffer(copy_pass, &vb_src, &vb_dst, false);

        SDL_GPUTransferBufferLocation ib_src{tb, off_ib};
        SDL_GPUBufferRegion ib_dst{g_terrain_ib, 0, static_cast<Uint32>(indices_bytes)};
        SDL_UploadToGPUBuffer(copy_pass, &ib_src, &ib_dst, false);

        SDL_GPUTransferBufferLocation wvb_src{tb, off_wvb};
        SDL_GPUBufferRegion wvb_dst{g_water_vb, 0, sizeof(water_verts)};
        SDL_UploadToGPUBuffer(copy_pass, &wvb_src, &wvb_dst, false);

        SDL_GPUTransferBufferLocation wib_src{tb, off_wib};
        SDL_GPUBufferRegion wib_dst{g_water_ib, 0, sizeof(water_indices)};
        SDL_UploadToGPUBuffer(copy_pass, &wib_src, &wib_dst, false);

        SDL_EndGPUCopyPass(copy_pass);
    }

    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(g_device, tb);

    g_terrain_world = world;
    g_terrain_map_w = map_size.x;
    g_terrain_map_h = map_size.y;

    g_terrain_world = world;
    SDL_Log("Renderer3D: uploaded %dx%d terrain texture.", tex_w, tex_h);
    return true;
}

void GetTeamColor(uint16_t team, float out_rgb[3]) {
    switch (team) {
        case PLAYER_TEAM_RED:
            out_rgb[0] = 0.92f;
            out_rgb[1] = 0.30f;
            out_rgb[2] = 0.28f;
            break;
        case PLAYER_TEAM_GREEN:
            out_rgb[0] = 0.30f;
            out_rgb[1] = 0.85f;
            out_rgb[2] = 0.36f;
            break;
        case PLAYER_TEAM_BLUE:
            out_rgb[0] = 0.32f;
            out_rgb[1] = 0.56f;
            out_rgb[2] = 0.95f;
            break;
        default:
            out_rgb[0] = 0.72f;
            out_rgb[1] = 0.74f;
            out_rgb[2] = 0.78f;
            break;
    }
}

bool StartsWithCaseInsensitive(const std::string& s, const char* prefix) {
    const size_t n = std::strlen(prefix);
    if (s.size() < n) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
        const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(prefix[i])));
        if (a != b) {
            return false;
        }
    }
    return true;
}

void DrawSingleModel(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& vp, const Mat4& light_vp,
                     const float cam_pos[3], const LoadedModel& model, float wx, float wy, float wz, float yaw,
                     float sxz, float sy, const float team_rgb[3], float team_tint_strength, bool shadow_only,
                     float time_sec, bool is_active, bool is_turret, float turret_yaw, float emissive_pulse,
                     bool draw_transparent_pass, bool is_radar = false, bool is_awac = false,
                     bool pivot_on_base = false, const float* custom_light_dir = nullptr,
                     bool normal_only = false) {
    const float piv_x = pivot_on_base ? model.base_center_x : model.center_x;
    const float piv_z = pivot_on_base ? model.base_center_z : model.center_z;
    const Mat4 recenter = Mat4Translate(-piv_x, -model.min_y, -piv_z);
    const Mat4 rot = Mat4RotateY(yaw);
    const Mat4 scl = Mat4Scale(sxz, sy, sxz);
    const Mat4 trn = Mat4Translate(wx, wy, wz);
    const Mat4 base_model_mat = Mat4Mul(trn, Mat4Mul(rot, Mat4Mul(scl, recenter)));

    for (const auto& prim : model.primitives) {
        if (!shadow_only && !normal_only && prim.is_transparent != draw_transparent_pass) {
            continue;
        }
        if ((shadow_only || normal_only) && prim.is_transparent) {
            continue;
        }
        Mat4 node_mat;
        std::memcpy(node_mat.m, prim.node_transform, sizeof(node_mat.m));

        Mat4 local_mat = node_mat;
        if (is_active && prim.node_name == "Blade_low") {
            local_mat = Mat4Mul(node_mat, Mat4RotateY(time_sec * 3.5f));
        } else if (is_active && prim.node_name == "Orb_low") {
            local_mat = Mat4Mul(node_mat, Mat4RotateY(-time_sec * 2.2f));
        } else if (is_active && prim.node_name == "Filament_low") {
            local_mat = Mat4Mul(node_mat, Mat4RotateY(time_sec * 2.8f));
        } else if (is_radar && prim.node_name == "Dish_low") {
            local_mat = Mat4Mul(node_mat, Mat4RotateY(-time_sec * 1.4f));
        } else if ((is_awac || is_radar) && prim.node_name == "Radar") {
            const float px = node_mat.m[12];
            const float py = node_mat.m[13];
            const float pz = node_mat.m[14];
            local_mat = Mat4Mul(Mat4Translate(px, py, pz),
                                Mat4Mul(Mat4RotateY(-time_sec * 2.5f),
                                        Mat4Mul(Mat4Translate(-px, -py, -pz), node_mat)));
        } else if (prim.is_turret_part && !is_turret) {
            const float px = prim.turret_pivot[0];
            const float py = prim.turret_pivot[1];
            const float pz = prim.turret_pivot[2];
            local_mat = Mat4Mul(Mat4Translate(px, py, pz),
                                Mat4Mul(Mat4RotateY(turret_yaw),
                                        Mat4Mul(Mat4Translate(-px, -py, -pz), node_mat)));
        } else if (is_turret && !StartsWithCaseInsensitive(prim.node_name, "Base")) {
            local_mat = Mat4Mul(Mat4Translate(piv_x, 0.0f, piv_z),
                                Mat4Mul(Mat4RotateY(turret_yaw),
                                        Mat4Mul(Mat4Translate(-piv_x, 0.0f, -piv_z), node_mat)));
        }

        const Mat4 prim_model_mat = Mat4Mul(base_model_mat, local_mat);

        if (shadow_only) {
            Mat4 light_mvp = Mat4Mul(light_vp, prim_model_mat);
            SDL_PushGPUVertexUniformData(cmd, 0, light_mvp.m, sizeof(light_mvp.m));
            SDL_GPUBufferBinding vb_bind{prim.vb, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);
            SDL_GPUBufferBinding ib_bind{prim.ib, 0};
            SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(pass, prim.index_count, 1, 0, 0, 0);
            continue;
        }

        ModelVsUniforms vs_u;
        vs_u.mvp = Mat4Mul(vp, prim_model_mat);
        vs_u.model = prim_model_mat;
        vs_u.light_mvp = Mat4Mul(light_vp, prim_model_mat);
        SDL_PushGPUVertexUniformData(cmd, 0, &vs_u, sizeof(vs_u));

        if (normal_only) {
            SDL_GPUBufferBinding vb_bind{prim.vb, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);
            SDL_GPUBufferBinding ib_bind{prim.ib, 0};
            SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(pass, prim.index_count, 1, 0, 0, 0);
            continue;
        }

        ModelPsUniforms ps_u{};
        std::memcpy(ps_u.base_color_factor, prim.base_color_factor, sizeof(ps_u.base_color_factor));
        ps_u.light_dir[0] = custom_light_dir ? custom_light_dir[0] : -0.45f;
        ps_u.light_dir[1] = custom_light_dir ? custom_light_dir[1] : 0.82f;
        ps_u.light_dir[2] = custom_light_dir ? custom_light_dir[2] : -0.35f;
        ps_u.light_dir[3] = 0.0f;
        ps_u.team_tint[0] = team_rgb[0];
        ps_u.team_tint[1] = team_rgb[1];
        ps_u.team_tint[2] = team_rgb[2];
        ps_u.team_tint[3] = team_tint_strength;
        ps_u.pbr_factors[0] = prim.metallic_factor;
        ps_u.pbr_factors[1] = prim.roughness_factor;
        ps_u.emissive_factor[0] = prim.emissive_factor[0] * emissive_pulse;
        ps_u.emissive_factor[1] = prim.emissive_factor[1] * emissive_pulse;
        ps_u.emissive_factor[2] = prim.emissive_factor[2] * emissive_pulse;
        ps_u.cam_pos[0] = cam_pos[0];
        ps_u.cam_pos[1] = cam_pos[1];
        ps_u.cam_pos[2] = cam_pos[2];
        ps_u.cam_pos[3] = static_cast<float>(g_debug_mode);
        if (g_frame_point_lights.active && g_frame_point_lights.count > 0) {
            ps_u.point_light_count[0] = static_cast<float>(g_frame_point_lights.count);
            std::memcpy(ps_u.pl_pos_rad, g_frame_point_lights.pos_rad, sizeof(ps_u.pl_pos_rad));
            std::memcpy(ps_u.pl_col_int, g_frame_point_lights.col_int, sizeof(ps_u.pl_col_int));
        }
        SDL_PushGPUFragmentUniformData(cmd, 0, &ps_u, sizeof(ps_u));

        SDL_GPUBufferBinding vb_bind{prim.vb, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);

        SDL_GPUBufferBinding ib_bind{prim.ib, 0};
        SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);

        SDL_GPUTexture* tex = prim.base_color_tex ? prim.base_color_tex : g_white_tex;
        SDL_GPUTexture* ntex = prim.normal_tex ? prim.normal_tex : g_flat_normal_tex;
        SDL_GPUTexture* mrtex = prim.metallic_roughness_tex ? prim.metallic_roughness_tex : g_white_tex;
        SDL_GPUTexture* etex = prim.emissive_tex ? prim.emissive_tex : g_white_tex;
        SDL_GPUTextureSamplerBinding tex_binds[5] = {
            {tex, g_terrain_sampler},
            {g_shadow_tex, g_shadow_sampler},
            {ntex, g_terrain_sampler},
            {mrtex, g_terrain_sampler},
            {etex, g_terrain_sampler},
        };
        SDL_BindGPUFragmentSamplers(pass, 0, tex_binds, 5);

        SDL_DrawGPUIndexedPrimitives(pass, prim.index_count, 1, 0, 0, 0);
    }
}

struct BuildingHeightBox {
    float min_x;
    float max_x;
    float min_z;
    float max_z;
    float top_y;
};

static std::unordered_map<uint32_t, float> g_air_altitude_cache;

void DrawUnitList(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& vp, const Mat4& light_vp,
                  const float cam_pos[3], SmartList<UnitInfo>& list, bool is_air, bool shadow_only,
                  bool draw_transparent_pass, std::vector<BuildingHeightBox>* out_heights = nullptr,
                  const std::vector<BuildingHeightBox>* obstacle_heights = nullptr, bool is_ground_cover = false,
                  bool normal_only = false) {
    const float time_sec = static_cast<float>(SDL_GetTicks()) * 0.001f;
    static float s_last_air_time = 0.0f;
    float air_dt = 0.0f;
    if (is_air && shadow_only && !draw_transparent_pass) {
        air_dt = std::clamp(time_sec - s_last_air_time, 0.0f, 0.1f);
        s_last_air_time = time_sec;
    }

    const int32_t cull_x0 = GameManager_MapView.ulx - 6;
    const int32_t cull_y0 = GameManager_MapView.uly - 6;
    const int32_t cull_x1 = GameManager_MapView.lrx + 6;
    const int32_t cull_y1 = GameManager_MapView.lry + 6;

    for (auto it = list.Begin(), it_end = list.End(); it != it_end; ++it) {
        const UnitInfo& unit = *it;
        if (unit.grid_x < cull_x0 || unit.grid_x > cull_x1 || unit.grid_y < cull_y0 || unit.grid_y > cull_y1) {
            continue;
        }
        if (!GameManager_AllVisible && !unit.IsVisibleToTeam(GameManager_PlayerTeam)) {
            continue;
        }
        const ResourceID unit_type = unit.GetUnitType();
        if ((unit.flags & (EXPLODING | MISSILE_UNIT)) || (unit.GetOrder() == ORDER_EXPLODE && unit.hits == 0)) {
            continue;
        }
        if (is_ground_cover && unit_type != WTRPLTFM && unit_type != BRIDGE && unit_type != ROAD &&
            unit_type != CNCT_4W) {
            continue;
        }
        if (unit_type == LRGTAPE || unit_type == SMLTAPE || unit_type == LRGRUBLE || unit_type == SMLRUBLE) {
            continue;
        }
        if ((unit.flags & STATIONARY) && unit.GetOrder() == ORDER_IDLE &&
            unit.GetOrderState() == ORDER_STATE_BUILDING_READY) {
            continue;
        }
        const bool is_rubble = (unit_type == LRGRUBLE || unit_type == SMLRUBLE);

        const float wx = static_cast<float>(unit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const float wz = static_cast<float>(unit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const bool is_tape = (unit_type == LRGTAPE || unit_type == SMLTAPE);
        const bool is_building = (unit.flags & BUILDING) != 0;
        const bool is_stationary_unit = (unit.flags & STATIONARY) != 0;
        const bool is_turret = (unit_type == GUNTURRT || unit_type == ANTIAIR || unit_type == ARTYTRRT ||
                                unit_type == ANTIMSSL);
        const bool is_complete_model = (unit_type == BRIDGE || unit_type == ROAD ||
                                        unit_type == WTRPLTFM || unit_type == CNCT_4W || is_rubble);
        const float unit_yaw = -static_cast<float>(unit.angle) * (3.14159265f / 4.0f) +
                               ((!is_building && !is_tape && !is_rubble) ? 3.14159265f : 0.0f);
        const int32_t turret_dir = (unit.turret_image_index - unit.turret_image_base) & 0x07;
        const float turret_yaw = -static_cast<float>(turret_dir) * (3.14159265f / 4.0f) + 3.14159265f;
        const UnitOrderType order = unit.GetOrder();
        const bool is_building_constructor = (unit_type == CONSTRCT && order == ORDER_BUILD);
        const bool is_2x2 = (unit_type == LRGTAPE || unit_type == LRGRUBLE || is_building_constructor) ||
                            (is_building && (unit.x - unit.grid_x * GFX_MAP_TILE_SIZE) >= 48);

        const bool is_active = (is_building || is_stationary_unit)
                                   ? unit.IsPowered()
                                   : (order != ORDER_POWER_OFF && order != ORDER_DISABLE && order != ORDER_BUILD);
        const float gen_pulse = is_active ? (1.0f + std::sin(time_sec * 3.0f)) : 0.0f;

        float team_rgb[3];
        GetTeamColor(unit.team, team_rgb);

        float base_y = is_air ? 0.65f : 0.0f;

        const bool needs_pad = (is_tape || is_building || is_turret || is_building_constructor ||
                                (is_stationary_unit && unit_type != LANDMINE && unit_type != SEAMINE)) &&
                               !is_complete_model;
        if (needs_pad) {
            const LoadedModel* pad = nullptr;
            float pad_footprint = is_2x2 ? 1.95f : 0.95f;
            if ((is_turret || unit_type == RADAR) && g_base_block_ready) {
                pad = &g_base_block;
                pad_footprint = 0.92f;
            } else {
                pad = is_2x2 ? (g_pad_2x2_ready ? &g_pad_2x2 : nullptr)
                             : (g_pad_1x1_ready ? &g_pad_1x1 : nullptr);
            }
            if (pad) {
                const float pad_scale = pad_footprint / pad->footprint_size;
                const float pad_h = std::max(pad->max_y - pad->min_y, 0.01f);
                const float pad_sy = pad_scale;
                const float pad_wy = (is_turret || unit_type == RADAR) ? 0.0f : std::min(0.0f, 0.06f - pad_h * pad_sy);
                DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, *pad, wx, pad_wy, wz, 0.0f, pad_scale, pad_sy,
                                team_rgb, 0.08f, shadow_only, time_sec, false, false, 0.0f, 1.0f,
                                draw_transparent_pass, false, false, false, nullptr, normal_only);
                base_y = pad_wy + pad_h * pad_sy;
            }
        }

        if (is_tape) {
            continue;
        }

        float target_footprint =
            (is_2x2 && !is_building_constructor) ? 1.85f : ((is_building || is_stationary_unit) ? 0.85f : 0.75f);
        if (unit_type == WTRPLTFM || unit_type == BRIDGE || unit_type == ROAD) {
            target_footprint = (unit_type == ROAD) ? 1.0f : 0.98f;
        } else if (unit_type == CNCT_4W) {
            target_footprint = 0.24f;
        } else if (unit_type == UNIT_START) {
            target_footprint *= 0.75f;
        }
        auto found = g_unit_models.find(static_cast<int32_t>(unit_type));
        const bool has_custom_model = (found != g_unit_models.end());
        if (!has_custom_model) {
            if (!shadow_only && g_logged_unmapped_types.insert(static_cast<int32_t>(unit_type)).second) {
                SDL_Log("Renderer3D: unmapped unit_type=0x%X (%s, is_2x2=%d) -> using 2D sprite decal",
                        static_cast<unsigned>(unit_type),
                        ResourceManager_GetUnit(unit_type).GetSingularName().data(), is_2x2 ? 1 : 0);
            }
            continue;
        }
        const LoadedModel* model = &found->second;

        const float uniform_scale = target_footprint / model->footprint_size;
        const float sy = has_custom_model ? uniform_scale : (is_building ? 0.60f : 0.35f);
        const float sxz = has_custom_model ? uniform_scale : target_footprint;

        if (unit_type == WTRPLTFM || unit_type == ROAD) {
            base_y = std::min(0.0f, 0.04f - (model->max_y - model->min_y) * sy);
        } else if (unit_type == BRIDGE) {
            base_y = -0.05f;
        }

        if (is_air && obstacle_heights) {
            float target_air_y = 0.65f;
            for (const auto& b : *obstacle_heights) {
                if (wx >= b.min_x && wx <= b.max_x && wz >= b.min_z && wz <= b.max_z) {
                    target_air_y = std::max(target_air_y, b.top_y + 0.35f);
                }
            }
            const uint32_t uid = unit.GetId();
            auto ait = g_air_altitude_cache.find(uid);
            if (ait == g_air_altitude_cache.end()) {
                g_air_altitude_cache[uid] = target_air_y;
                base_y = target_air_y;
            } else {
                if (shadow_only && !draw_transparent_pass && air_dt > 0.0f) {
                    const float alpha = 1.0f - std::exp(-8.0f * air_dt);
                    ait->second += (target_air_y - ait->second) * alpha;
                }
                base_y = ait->second;
            }
        }
        if (out_heights && !is_air && !is_rubble) {
            const float half = (is_2x2 && !is_building_constructor) ? 1.0f : 0.5f;
            const float top_y = base_y + (model->max_y - model->min_y) * sy;
            out_heights->push_back({wx - half, wx + half, wz - half, wz + half, top_y});
        }

        const float effective_turret_yaw = is_turret ? turret_yaw : (turret_yaw - unit_yaw);
        float emissive_scale = 1.0f;
        if (unit_type == POWGEN || unit_type == POWERSTN || unit_type == MININGST) {
            emissive_scale = gen_pulse;
        } else if (unit_type == ENGINEER || unit_type == CONSTRCT) {
            emissive_scale = (order == ORDER_BUILD) ? (1.0f + std::sin(time_sec * 3.0f)) : 1.0f;
        } else if (unit_type == RESEARCH) {
            emissive_scale = is_active ? 1.5f : 0.0f;
        }
        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, *model, wx, base_y, wz,
                        is_turret ? 0.0f : unit_yaw, sxz, sy, team_rgb, has_custom_model ? 0.15f : 0.85f,
                        shadow_only, time_sec, is_active, is_turret, effective_turret_yaw,
                        emissive_scale, draw_transparent_pass,
                        unit_type == RADAR || unit_type == SCANNER, unit_type == AWAC, is_turret, nullptr,
                        normal_only);

        // Connector: repeat Connector_2.glb N, E, S, W toward adjacent buildings/connectors
        if (unit_type == CNCT_4W && g_connector_arm_ready && unit.connectors) {
            const float spire_h = (model->max_y - model->min_y) * sy;
            const float arm_scale = 0.24f / g_connector_arm.footprint_size;
            const float arm_h = (g_connector_arm.max_y - g_connector_arm.min_y) * arm_scale;
            const float arm_y = std::max(0.0f, spire_h * 0.80f - arm_h * 0.5f);
            struct ArmDir {
                uint8_t mask;
                float dx;
                float dz;
                float yaw;
            };
            static constexpr ArmDir kArmDirs[4] = {
                {CONNECTOR_NORTH_LEFT, 0.0f, -1.0f, 1.5707963f},
                {CONNECTOR_EAST_TOP, 1.0f, 0.0f, 0.0f},
                {CONNECTOR_SOUTH_LEFT, 0.0f, 1.0f, -1.5707963f},
                {CONNECTOR_WEST_TOP, -1.0f, 0.0f, 3.14159265f},
            };
            for (const auto& d : kArmDirs) {
                if (unit.connectors & d.mask) {
                    for (int seg = 0; seg < 2; ++seg) {
                        const float dist = 0.16f + static_cast<float>(seg) * 0.22f;
                        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, g_connector_arm, wx + d.dx * dist, arm_y,
                                        wz + d.dz * dist, d.yaw, arm_scale, arm_scale, team_rgb, 0.15f, shadow_only,
                                        time_sec, is_active, false, 0.0f, 1.0f, draw_transparent_pass, false, false,
                                        false, nullptr, normal_only);
                    }
                }
            }
        } else if ((is_building || is_stationary_unit) && unit_type != CNCT_4W && g_connector_arm_ready &&
                   unit.connectors) {
            const float arm_scale = 0.24f / g_connector_arm.footprint_size;
            const float arm_h = (g_connector_arm.max_y - g_connector_arm.min_y) * arm_scale;
            float arm_y = 0.24f;
            auto cnct_it = g_unit_models.find(static_cast<int32_t>(CNCT_4W));
            if (cnct_it != g_unit_models.end()) {
                const LoadedModel& cm = cnct_it->second;
                const float c_sy = 0.24f / cm.footprint_size;
                const float spire_h = (cm.max_y - cm.min_y) * c_sy;
                arm_y = std::max(0.0f, spire_h * 0.80f - arm_h * 0.5f);
            }
            struct BldgArm {
                uint8_t mask;
                float sub_x;
                float sub_z;
                float dx;
                float dz;
                float yaw;
            };
            if (is_2x2) {
                static constexpr BldgArm kBldg2x2Arms[8] = {
                    {CONNECTOR_NORTH_LEFT, -0.5f, -0.5f, 0.0f, -1.0f, 1.5707963f},
                    {CONNECTOR_NORTH_RIGHT, 0.5f, -0.5f, 0.0f, -1.0f, 1.5707963f},
                    {CONNECTOR_SOUTH_LEFT, -0.5f, 0.5f, 0.0f, 1.0f, -1.5707963f},
                    {CONNECTOR_SOUTH_RIGHT, 0.5f, 0.5f, 0.0f, 1.0f, -1.5707963f},
                    {CONNECTOR_EAST_TOP, 0.5f, -0.5f, 1.0f, 0.0f, 0.0f},
                    {CONNECTOR_EAST_BOTTOM, 0.5f, 0.5f, 1.0f, 0.0f, 0.0f},
                    {CONNECTOR_WEST_TOP, -0.5f, -0.5f, -1.0f, 0.0f, 3.14159265f},
                    {CONNECTOR_WEST_BOTTOM, -0.5f, 0.5f, -1.0f, 0.0f, 3.14159265f},
                };
                for (const auto& a : kBldg2x2Arms) {
                    if (unit.connectors & a.mask) {
                        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, g_connector_arm,
                                        wx + a.sub_x + a.dx * 0.42f, arm_y, wz + a.sub_z + a.dz * 0.42f, a.yaw,
                                        arm_scale, arm_scale, team_rgb, 0.15f, shadow_only, time_sec, is_active, false,
                                        0.0f, 1.0f, draw_transparent_pass, false, false, false, nullptr, normal_only);
                    }
                }
            } else {
                static constexpr BldgArm kBldg1x1Arms[4] = {
                    {CONNECTOR_NORTH_LEFT, 0.0f, 0.0f, 0.0f, -1.0f, 1.5707963f},
                    {CONNECTOR_EAST_TOP, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
                    {CONNECTOR_SOUTH_LEFT, 0.0f, 0.0f, 0.0f, 1.0f, -1.5707963f},
                    {CONNECTOR_WEST_TOP, 0.0f, 0.0f, -1.0f, 0.0f, 3.14159265f},
                };
                for (const auto& a : kBldg1x1Arms) {
                    if (unit.connectors & a.mask) {
                        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, g_connector_arm, wx + a.dx * 0.42f, arm_y,
                                        wz + a.dz * 0.42f, a.yaw, arm_scale, arm_scale, team_rgb, 0.15f, shadow_only,
                                        time_sec, is_active, false, 0.0f, 1.0f, draw_transparent_pass, false, false,
                                        false, nullptr, normal_only);
                    }
                }
            }
        }

        // Power Station: place 4 animated Power_Gen.glb units on its 4 corners
        if (unit_type == POWERSTN) {
            auto gen_it = g_unit_models.find(static_cast<int32_t>(POWGEN));
            if (gen_it != g_unit_models.end()) {
                const LoadedModel& gen_model = gen_it->second;
                const float gen_scale = 0.78f / gen_model.footprint_size;
                const float gen_y = base_y + (model->max_y - model->min_y) * uniform_scale * 0.13f;
                const float offset = 0.56f;
                const float corners[4][2] = {
                    {0.0f, -offset},
                    {offset, 0.0f},
                    {0.0f, offset},
                    {-offset, 0.0f},
                };
                int gen_order[4] = {0, 1, 2, 3};
                if (draw_transparent_pass) {
                    float d2[4];
                    for (int c = 0; c < 4; ++c) {
                        const float dx = (wx + corners[c][0]) - cam_pos[0];
                        const float dy = gen_y - cam_pos[1];
                        const float dz = (wz + corners[c][1]) - cam_pos[2];
                        d2[c] = dx * dx + dy * dy + dz * dz;
                    }
                    std::sort(gen_order, gen_order + 4, [&](int a, int b) { return d2[a] > d2[b]; });
                }
                for (int i = 0; i < 4; ++i) {
                    const int c = gen_order[i];
                    DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, gen_model, wx + corners[c][0], gen_y,
                                    wz + corners[c][1], 0.0f, gen_scale, gen_scale, team_rgb, 0.15f, shadow_only,
                                    time_sec, is_active, false, 0.0f, gen_pulse, draw_transparent_pass, false, false,
                                    false, nullptr, normal_only);
                }
            }
        }
    }
}

SDL_GPUTexture* GetOrUploadDecalGpuTex(ResourceID ut, uint16_t img_idx) {
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(ut)) << 16) | img_idx;
    auto it = g_decal_gpu_cache.find(key);
    if (it != g_decal_gpu_cache.end()) {
        return it->second;
    }

    SDL_GPUTexture* out_tex = nullptr;
    uint8_t* sprite_data = ResourceManager_GetUnit(ut).GetSpriteData();
    const SDL_Palette* pal = Svga_GetPalette();
    if (sprite_data && pal && pal->colors && g_device) {
        auto* multi = reinterpret_cast<struct ImageMultiHeader*>(sprite_data);
        if (img_idx < multi->image_count) {
            const int32_t offset =
                reinterpret_cast<const int32_t*>(sprite_data + sizeof(multi->image_count))[img_idx];
            auto* frame = reinterpret_cast<struct ImageMultiFrameHeader*>(sprite_data + offset);
            if (frame && frame->width > 0 && frame->height > 0 && frame->width <= 512 && frame->height <= 512) {
                const size_t tex_bytes = static_cast<size_t>(frame->width) * static_cast<size_t>(frame->height) * 4u;
                std::vector<uint8_t> rgba(tex_bytes, 0u);
                const uint32_t* row_offsets = reinterpret_cast<const uint32_t*>(&frame->rows);
                for (int32_t ry = 0; ry < frame->height; ++ry) {
                    const uint8_t* p = &sprite_data[row_offsets[ry]];
                    int32_t rx = 0;
                    while (*p != 0xFF) {
                        const uint8_t skip = *p++;
                        const uint8_t count = *p++;
                        rx += skip;
                        for (uint8_t k = 0; k < count; ++k) {
                            if (rx < frame->width) {
                                const SDL_Color& c = pal->colors[p[k]];
                                const size_t di = (static_cast<size_t>(ry) * frame->width + rx) * 4u;
                                rgba[di + 0] = c.r;
                                rgba[di + 1] = c.g;
                                rgba[di + 2] = c.b;
                                rgba[di + 3] = 255;
                            }
                            ++rx;
                        }
                        p += count;
                    }
                }

                SDL_GPUTextureCreateInfo ti{};
                ti.type = SDL_GPU_TEXTURETYPE_2D;
                ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
                ti.width = static_cast<Uint32>(frame->width);
                ti.height = static_cast<Uint32>(frame->height);
                ti.layer_count_or_depth = 1;
                ti.num_levels = 1;
                ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
                out_tex = SDL_CreateGPUTexture(g_device, &ti);
                if (out_tex) {
                    SDL_GPUTransferBufferCreateInfo tbi{};
                    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                    tbi.size = static_cast<Uint32>(tex_bytes);
                    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi);
                    if (tb) {
                        if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                            std::memcpy(mapped, rgba.data(), tex_bytes);
                            SDL_UnmapGPUTransferBuffer(g_device, tb);
                        }
                        if (SDL_GPUCommandBuffer* ucmd = SDL_AcquireGPUCommandBuffer(g_device)) {
                            if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(ucmd)) {
                                SDL_GPUTextureTransferInfo tti{};
                                tti.transfer_buffer = tb;
                                tti.offset = 0;
                                tti.pixels_per_row = static_cast<Uint32>(frame->width);
                                tti.rows_per_layer = static_cast<Uint32>(frame->height);
                                SDL_GPUTextureRegion reg{};
                                reg.texture = out_tex;
                                reg.w = static_cast<Uint32>(frame->width);
                                reg.h = static_cast<Uint32>(frame->height);
                                reg.d = 1;
                                SDL_UploadToGPUTexture(cp, &tti, &reg, false);
                                SDL_EndGPUCopyPass(cp);
                            }
                            SDL_SubmitGPUCommandBuffer(ucmd);
                        }
                        SDL_ReleaseGPUTransferBuffer(g_device, tb);
                    }
                }
            }
        }
    }

    g_decal_gpu_cache.emplace(key, out_tex);
    return out_tex;
}

bool EnsureDecalBuffers() {
    if (g_decal_vb && g_decal_ib) {
        return true;
    }
    if (!g_device) {
        return false;
    }
    const ModelVertex verts[4] = {
        {-0.5f, 0.0f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f},
        {0.5f, 0.0f, -0.5f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f},
        {0.5f, 0.0f, 0.5f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
        {-0.5f, 0.0f, 0.5f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    };
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};

    SDL_GPUBufferCreateInfo vbi{};
    vbi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    vbi.size = sizeof(verts);
    g_decal_vb = SDL_CreateGPUBuffer(g_device, &vbi);

    SDL_GPUBufferCreateInfo ibi{};
    ibi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    ibi.size = sizeof(indices);
    g_decal_ib = SDL_CreateGPUBuffer(g_device, &ibi);
    if (!g_decal_vb || !g_decal_ib) {
        return false;
    }

    SDL_GPUTransferBufferCreateInfo tbi{};
    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbi.size = static_cast<Uint32>(sizeof(verts) + sizeof(indices));
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi);
    if (!tb) {
        return false;
    }
    if (uint8_t* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(g_device, tb, false))) {
        std::memcpy(mapped, verts, sizeof(verts));
        std::memcpy(mapped + sizeof(verts), indices, sizeof(indices));
        SDL_UnmapGPUTransferBuffer(g_device, tb);
    }
    if (SDL_GPUCommandBuffer* ucmd = SDL_AcquireGPUCommandBuffer(g_device)) {
        if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(ucmd)) {
            SDL_GPUTransferBufferLocation vs{tb, 0};
            SDL_GPUBufferRegion vd{g_decal_vb, 0, sizeof(verts)};
            SDL_UploadToGPUBuffer(cp, &vs, &vd, false);

            SDL_GPUTransferBufferLocation is{tb, static_cast<Uint32>(sizeof(verts))};
            SDL_GPUBufferRegion id{g_decal_ib, 0, sizeof(indices)};
            SDL_UploadToGPUBuffer(cp, &is, &id, false);
            SDL_EndGPUCopyPass(cp);
        }
        SDL_SubmitGPUCommandBuffer(ucmd);
    }
    SDL_ReleaseGPUTransferBuffer(g_device, tb);
    return true;
}

const DecalGpuEntry* GetOrUploadSpriteDecal(ResourceID ut, uint16_t img_idx, uint16_t team,
                                              const ColorIndex* color_lut, bool is_shadow) {
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(ut)) << 24) |
                         (static_cast<uint64_t>(img_idx) << 8) |
                         (is_shadow ? 0x80u : static_cast<uint64_t>(team & 0x7Fu));
    auto it = g_decal_entry_cache.find(key);
    if (it != g_decal_entry_cache.end()) {
        return it->second.tex ? &it->second : nullptr;
    }

    DecalGpuEntry entry{};
    auto& base_u = ResourceManager_GetUnit(ut);
    uint8_t* sprite_data = is_shadow ? base_u.GetShadowData() : base_u.GetSpriteData();
    const SDL_Palette* pal = Svga_GetPalette();
    if (sprite_data && pal && pal->colors && g_device) {
        auto* multi = reinterpret_cast<struct ImageMultiHeader*>(sprite_data);
        if (img_idx < multi->image_count) {
            const int32_t offset =
                reinterpret_cast<const int32_t*>(sprite_data + sizeof(multi->image_count))[img_idx];
            auto* frame = reinterpret_cast<struct ImageMultiFrameHeader*>(sprite_data + offset);
            if (frame && frame->width > 0 && frame->height > 0 && frame->width <= 512 && frame->height <= 512) {
                const size_t tex_bytes = static_cast<size_t>(frame->width) * static_cast<size_t>(frame->height) * 4u;
                std::vector<uint8_t> rgba(tex_bytes, 0u);
                const uint32_t* row_offsets = reinterpret_cast<const uint32_t*>(&frame->rows);
                for (int32_t ry = 0; ry < frame->height; ++ry) {
                    const uint8_t* p = &sprite_data[row_offsets[ry]];
                    int32_t rx = 0;
                    while (*p != 0xFF) {
                        const uint8_t skip = *p++;
                        const uint8_t count = *p++;
                        rx += skip;
                        for (uint8_t k = 0; k < count; ++k) {
                            if (rx < frame->width) {
                                const size_t di = (static_cast<size_t>(ry) * frame->width + rx) * 4u;
                                if (is_shadow) {
                                    rgba[di + 0] = 0;
                                    rgba[di + 1] = 0;
                                    rgba[di + 2] = 0;
                                    rgba[di + 3] = 115;
                                } else {
                                    const uint8_t pidx = color_lut ? color_lut[p[k]] : p[k];
                                    const SDL_Color& c = pal->colors[pidx];
                                    rgba[di + 0] = c.r;
                                    rgba[di + 1] = c.g;
                                    rgba[di + 2] = c.b;
                                    rgba[di + 3] = 255;
                                }
                            }
                            ++rx;
                        }
                        if (!is_shadow) {
                            p += count;
                        }
                    }
                }

                SDL_GPUTextureCreateInfo ti{};
                ti.type = SDL_GPU_TEXTURETYPE_2D;
                ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
                ti.width = static_cast<Uint32>(frame->width);
                ti.height = static_cast<Uint32>(frame->height);
                ti.layer_count_or_depth = 1;
                ti.num_levels = 1;
                ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
                SDL_GPUTexture* out_tex = SDL_CreateGPUTexture(g_device, &ti);
                if (out_tex) {
                    SDL_GPUTransferBufferCreateInfo tbi{};
                    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                    tbi.size = static_cast<Uint32>(tex_bytes);
                    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi);
                    if (tb) {
                        if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                            std::memcpy(mapped, rgba.data(), tex_bytes);
                            SDL_UnmapGPUTransferBuffer(g_device, tb);
                        }
                        if (SDL_GPUCommandBuffer* ucmd = SDL_AcquireGPUCommandBuffer(g_device)) {
                            if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(ucmd)) {
                                SDL_GPUTextureTransferInfo tti{};
                                tti.transfer_buffer = tb;
                                tti.offset = 0;
                                tti.pixels_per_row = static_cast<Uint32>(frame->width);
                                tti.rows_per_layer = static_cast<Uint32>(frame->height);
                                SDL_GPUTextureRegion reg{};
                                reg.texture = out_tex;
                                reg.w = static_cast<Uint32>(frame->width);
                                reg.h = static_cast<Uint32>(frame->height);
                                reg.d = 1;
                                SDL_UploadToGPUTexture(cp, &tti, &reg, false);
                                SDL_EndGPUCopyPass(cp);
                            }
                            SDL_SubmitGPUCommandBuffer(ucmd);
                        }
                        SDL_ReleaseGPUTransferBuffer(g_device, tb);
                    }
                    entry.tex = out_tex;
                    entry.width = frame->width;
                    entry.height = frame->height;
                    entry.hotx = frame->hotx;
                    entry.hoty = frame->hoty;
                }
            }
        }
    }

    auto [ins, _] = g_decal_entry_cache.emplace(key, entry);
    return ins->second.tex ? &ins->second : nullptr;
}

const DecalGpuEntry* GetOrUploadSimpleDecal(ResourceID id) {
    const uint64_t key = 0x100000000ULL | static_cast<uint64_t>(static_cast<uint32_t>(id));
    auto it = g_decal_entry_cache.find(key);
    if (it != g_decal_entry_cache.end()) {
        return it->second.tex ? &it->second : nullptr;
    }

    DecalGpuEntry entry{};
    uint8_t* raw = ResourceManager_LoadResource(id);
    const SDL_Palette* pal = Svga_GetPalette();
    if (raw && pal && pal->colors && g_device) {
        auto* hdr = reinterpret_cast<struct ImageSimpleHeader*>(raw);
        if (hdr->width > 0 && hdr->height > 0 && hdr->width <= 512 && hdr->height <= 512) {
            const size_t tex_bytes = static_cast<size_t>(hdr->width) * static_cast<size_t>(hdr->height) * 4u;
            std::vector<uint8_t> rgba(tex_bytes, 0u);
            const uint8_t* src = raw + sizeof(struct ImageSimpleHeader);
            for (int32_t ry = 0; ry < hdr->height; ++ry) {
                for (int32_t rx = 0; rx < hdr->width; ++rx) {
                    const uint8_t pidx = src[ry * hdr->width + rx];
                    if (pidx != 0u) {
                        const size_t di = (static_cast<size_t>(ry) * hdr->width + rx) * 4u;
                        const SDL_Color& c = pal->colors[pidx];
                        rgba[di + 0] = c.r;
                        rgba[di + 1] = c.g;
                        rgba[di + 2] = c.b;
                        rgba[di + 3] = 255;
                    }
                }
            }

            SDL_GPUTextureCreateInfo ti{};
            ti.type = SDL_GPU_TEXTURETYPE_2D;
            ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
            ti.width = static_cast<Uint32>(hdr->width);
            ti.height = static_cast<Uint32>(hdr->height);
            ti.layer_count_or_depth = 1;
            ti.num_levels = 1;
            ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
            SDL_GPUTexture* out_tex = SDL_CreateGPUTexture(g_device, &ti);
            if (out_tex) {
                SDL_GPUTransferBufferCreateInfo tbi{};
                tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                tbi.size = static_cast<Uint32>(tex_bytes);
                SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi);
                if (tb) {
                    if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                        std::memcpy(mapped, rgba.data(), tex_bytes);
                        SDL_UnmapGPUTransferBuffer(g_device, tb);
                    }
                    if (SDL_GPUCommandBuffer* ucmd = SDL_AcquireGPUCommandBuffer(g_device)) {
                        if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(ucmd)) {
                            SDL_GPUTextureTransferInfo tti{tb, 0, static_cast<Uint32>(hdr->width),
                                                            static_cast<Uint32>(hdr->height)};
                            SDL_GPUTextureRegion reg{};
                            reg.texture = out_tex;
                            reg.w = static_cast<Uint32>(hdr->width);
                            reg.h = static_cast<Uint32>(hdr->height);
                            reg.d = 1;
                            SDL_UploadToGPUTexture(cp, &tti, &reg, false);
                            SDL_EndGPUCopyPass(cp);
                        }
                        SDL_SubmitGPUCommandBuffer(ucmd);
                    }
                    SDL_ReleaseGPUTransferBuffer(g_device, tb);
                }
                entry.tex = out_tex;
                entry.width = hdr->width;
                entry.height = hdr->height;
                entry.hotx = hdr->width / 2;
                entry.hoty = hdr->height / 2;
            }
        }
    }
    auto [ins2, _2] = g_decal_entry_cache.emplace(key, entry);
    return ins2->second.tex ? &ins2->second : nullptr;
}

void DrawGroundDecals(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& vp, const Mat4& light_vp,
                      const float cam_pos[3]) {
    if (!g_model_blend_pipeline || !g_white_tex || !g_flat_normal_tex || !EnsureDecalBuffers()) {
        return;
    }
    SDL_BindGPUGraphicsPipeline(pass, g_model_blend_pipeline);
    SDL_GPUBufferBinding vb_bind{g_decal_vb, 0};
    SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);
    SDL_GPUBufferBinding ib_bind{g_decal_ib, 0};
    SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);

    const int32_t cull_x0 = GameManager_MapView.ulx - 6;
    const int32_t cull_y0 = GameManager_MapView.uly - 6;
    const int32_t cull_x1 = GameManager_MapView.lrx + 6;
    const int32_t cull_y1 = GameManager_MapView.lry + 6;

    auto draw_entry = [&](const DecalGpuEntry* e, float wx, float wy, float wz, float scale_mul = 1.0f) {
        if (!e || !e->tex) {
            return;
        }
        const float sw = (static_cast<float>(e->width) / static_cast<float>(GFX_MAP_TILE_SIZE)) * scale_mul;
        const float sh = (static_cast<float>(e->height) / static_cast<float>(GFX_MAP_TILE_SIZE)) * scale_mul;
        const float cx = wx + ((0.5f * static_cast<float>(e->width) - static_cast<float>(e->hotx)) /
                               static_cast<float>(GFX_MAP_TILE_SIZE)) *
                                  scale_mul;
        const float cz = wz + ((0.5f * static_cast<float>(e->height) - static_cast<float>(e->hoty)) /
                               static_cast<float>(GFX_MAP_TILE_SIZE)) *
                                  scale_mul;
        const Mat4 m = Mat4Mul(Mat4Translate(cx, wy, cz), Mat4Scale(sw, 1.0f, sh));

        ModelVsUniforms vs_u;
        vs_u.mvp = Mat4Mul(vp, m);
        vs_u.model = m;
        vs_u.light_mvp = Mat4Mul(light_vp, m);
        SDL_PushGPUVertexUniformData(cmd, 0, &vs_u, sizeof(vs_u));

        ModelPsUniforms ps_u{};
        ps_u.base_color_factor[0] = 1.0f;
        ps_u.base_color_factor[1] = 1.0f;
        ps_u.base_color_factor[2] = 1.0f;
        ps_u.base_color_factor[3] = 1.0f;
        ps_u.light_dir[0] = -0.45f;
        ps_u.light_dir[1] = 0.82f;
        ps_u.light_dir[2] = -0.35f;
        ps_u.pbr_factors[0] = 0.0f;
        ps_u.pbr_factors[1] = 0.9f;
        ps_u.cam_pos[0] = cam_pos[0];
        ps_u.cam_pos[1] = cam_pos[1];
        ps_u.cam_pos[2] = cam_pos[2];
        ps_u.cam_pos[3] = static_cast<float>(g_debug_mode);
        if (g_frame_point_lights.active && g_frame_point_lights.count > 0) {
            ps_u.point_light_count[0] = static_cast<float>(g_frame_point_lights.count);
            std::memcpy(ps_u.pl_pos_rad, g_frame_point_lights.pos_rad, sizeof(ps_u.pl_pos_rad));
            std::memcpy(ps_u.pl_col_int, g_frame_point_lights.col_int, sizeof(ps_u.pl_col_int));
        }
        SDL_PushGPUFragmentUniformData(cmd, 0, &ps_u, sizeof(ps_u));

        SDL_GPUTextureSamplerBinding tex_binds[5] = {
            {e->tex, g_terrain_sampler},
            {g_shadow_tex, g_shadow_sampler},
            {g_flat_normal_tex, g_terrain_sampler},
            {g_white_tex, g_terrain_sampler},
            {g_white_tex, g_terrain_sampler},
        };
        SDL_BindGPUFragmentSamplers(pass, 0, tex_binds, 5);
        SDL_DrawGPUIndexedPrimitives(pass, 6, 1, 0, 0, 0);
    };

    auto draw_decal_list = [&](SmartList<UnitInfo>& dlist, bool is_air) {
        for (auto it = dlist.Begin(), it_end = dlist.End(); it != it_end; ++it) {
            const UnitInfo& unit = *it;
            if (unit.grid_x < cull_x0 || unit.grid_x > cull_x1 || unit.grid_y < cull_y0 || unit.grid_y > cull_y1) {
                continue;
            }
            const ResourceID ut = unit.GetUnitType();
            if ((unit.flags & (EXPLODING | MISSILE_UNIT)) || (unit.GetOrder() == ORDER_EXPLODE && unit.hits == 0)) {
                continue;
            }
            if ((unit.flags & STATIONARY) && unit.GetOrder() == ORDER_IDLE &&
                unit.GetOrderState() == ORDER_STATE_BUILDING_READY) {
                continue;
            }
            const bool is_force_decal = (ut == LRGRUBLE || ut == SMLRUBLE || ut == LRGTAPE || ut == SMLTAPE);
            if (!is_force_decal && g_unit_models.find(static_cast<int32_t>(ut)) != g_unit_models.end()) {
                continue;
            }
            if (!GameManager_AllVisible && !unit.IsVisibleToTeam(GameManager_PlayerTeam)) {
                continue;
            }
            const float wx = static_cast<float>(unit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
            const float wz = static_cast<float>(unit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
            if (!is_force_decal) {
                const float sx = wx - static_cast<float>(unit.shadow_offset.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float sz = wz - static_cast<float>(unit.shadow_offset.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                draw_entry(GetOrUploadSpriteDecal(ut, unit.image_index, unit.team, nullptr, true), sx, 0.013f, sz);
            }
            const bool is_tape_u = (ut == LRGTAPE || ut == SMLTAPE);
            const float wy = is_air ? 0.55f : (is_tape_u ? 0.14f : (is_force_decal ? 0.016f : 0.022f));
            draw_entry(GetOrUploadSpriteDecal(ut, unit.image_index, unit.team, unit.color_cycling_lut, false), wx, wy,
                       wz, is_tape_u ? 1.05f : 1.0f);
            if (unit.flags & (TURRET_SPRITE | SPINNING_TURRET)) {
                const float twx =
                    wx + static_cast<float>(unit.turret_offset_x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float twz =
                    wz + static_cast<float>(unit.turret_offset_y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                draw_entry(GetOrUploadSpriteDecal(ut, unit.turret_image_index, unit.team, unit.color_cycling_lut, false),
                           twx, wy + 0.004f, twz);
            }
        }
    };

    draw_decal_list(UnitsManager_GroundCoverUnits, false);
    draw_decal_list(UnitsManager_StationaryUnits, false);
    draw_decal_list(UnitsManager_MobileLandSeaUnits, false);
    draw_decal_list(UnitsManager_MobileAirUnits, true);

    // Animated exit-square markers when a selected builder/unit is ready to exit a pad or factory
    if (GameManager_SelectedUnit != nullptr) {
        UnitInfo* sel = &*GameManager_SelectedUnit;
        if (sel->team == GameManager_PlayerTeam &&
            (sel->GetOrder() == ORDER_IDLE ||
             (sel->GetOrder() == ORDER_BUILD && sel->GetOrderState() == ORDER_STATE_UNIT_READY &&
              !(sel->flags & STATIONARY)))) {
            UnitInfo* parent = sel->GetParent();
            if (parent && parent->GetUnitType() != AIRTRANS) {
                static constexpr ResourceID kBuildMarkIds[5] = {BLDMRK1, BLDMRK2, BLDMRK3, BLDMRK4, BLDMRK5};
                const uint32_t frame_idx = (SDL_GetTicks() / 100u) % 5u;
                if (const DecalGpuEntry* mark = GetOrUploadSimpleDecal(kBuildMarkIds[frame_idx])) {
                    Point point(parent->grid_x - 1, parent->grid_y + 1);
                    int32_t limit = 2;
                    if (parent->flags & BUILDING) {
                        ++point.y;
                        limit = 3;
                    }
                    for (int32_t i = 0; i < 8; i += 2) {
                        for (int32_t j = 0; j < limit; ++j) {
                            point += DIRECTION_OFFSETS[i];
                            if (point.x >= cull_x0 && point.x <= cull_x1 && point.y >= cull_y0 && point.y <= cull_y1 &&
                                Access_IsAccessible(sel->GetUnitType(), GameManager_PlayerTeam, point.x, point.y,
                                                    AccessModifier_SameClassBlocks)) {
                                draw_entry(mark, static_cast<float>(point.x) + 0.5f, 0.026f,
                                           static_cast<float>(point.y) + 0.5f, 1.0f);
                            }
                        }
                    }
                }
            }
        }
    }
}

}  // namespace

void Renderer3D_Init(SDL_GPUDevice* device, SDL_Renderer* renderer) {
    g_device = device;
    g_renderer = renderer;
    g_enabled = false;
    g_last_error.clear();
    if (!g_device) {
        g_last_error = "SDL_GPUDevice is null (fell back to 2D renderer)";
    } else if (!g_renderer) {
        g_last_error = "SDL_Renderer is null";
    } else {
        SDL_Log("Renderer3D: ready (models path: %s).", Renderer3D_GetModelsPath().string().c_str());
        StartAsyncPreload();
    }
}

struct ParticleSpriteEntry {
    SDL_Texture* tex{nullptr};
    int16_t width{0};
    int16_t height{0};
    int16_t hotx{0};
    int16_t hoty{0};
};

static std::unordered_map<int32_t, SDL_Texture*> g_overlay_sprite_cache;
static std::unordered_map<std::string, SDL_Texture*> g_unit_name_cache;
static std::unordered_map<uint64_t, ParticleSpriteEntry> g_particle_sprite_cache;

void Renderer3D_Shutdown() {
    StopAsyncPreload();
    for (auto& kv : g_overlay_sprite_cache) {
        if (kv.second) {
            SDL_DestroyTexture(kv.second);
        }
    }
    g_overlay_sprite_cache.clear();
    for (auto& kv : g_unit_name_cache) {
        if (kv.second) {
            SDL_DestroyTexture(kv.second);
        }
    }
    g_unit_name_cache.clear();
    for (auto& kv : g_particle_sprite_cache) {
        if (kv.second.tex) {
            SDL_DestroyTexture(kv.second.tex);
        }
    }
    g_particle_sprite_cache.clear();
    DestroyModelResources();
    DestroyTerrainResources();
    DestroyPipelineResources();
    DestroyTargets();
    g_enabled = false;
    g_device = nullptr;
    g_renderer = nullptr;
}

void Renderer3D_ResetWorld() {
    if (g_terrain_world || g_terrain_tex) {
        DestroyTerrainResources();
        g_terrain_world = nullptr;
        g_terrain_map_w = 0;
        g_terrain_map_h = 0;
        g_air_altitude_cache.clear();
        g_logged_unmapped_types.clear();
    }
}

bool Renderer3D_IsAvailable() { return g_device != nullptr && g_renderer != nullptr; }

bool Renderer3D_IsEnabled() { return g_enabled && g_device != nullptr && g_renderer != nullptr; }

void Renderer3D_SetEnabled(bool enabled) {
    if (!g_device || !g_renderer) {
        g_enabled = false;
        return;
    }
    if (g_enabled != enabled) {
        g_enabled = enabled;
        SDL_Log("Renderer3D: %s", g_enabled ? "2.5D view enabled" : "classic 2D view enabled");
    }
}

void Renderer3D_Toggle() { Renderer3D_SetEnabled(!g_enabled); }

bool Renderer3D_IsTopDown() { return g_top_down; }

void Renderer3D_SetTopDown(bool top_down) {
    if (g_top_down != top_down) {
        g_top_down = top_down;
        SDL_Log("Renderer3D: camera view -> %s", g_top_down ? "top-down" : "2.5D angled");
    }
}

bool Renderer3D_IsOrtho() { return IsActiveOrtho(); }

void Renderer3D_ToggleOrtho() {
    const bool next = !IsActiveOrtho();
    if (g_top_down) {
        ResourceManager_GetSettings()->SetNumericValue("top_ortho", next ? 1 : 0);
    } else {
        g_angled_ortho = next;
    }
    SDL_Log("Renderer3D: projection -> %s", next ? "orthographic" : "perspective");
}

int32_t Renderer3D_CycleDebugMode() {
    g_debug_mode = (g_debug_mode + 1) % 7;
    SDL_Log("Renderer3D: debug mode -> %s", Renderer3D_GetDebugModeName());
    return g_debug_mode;
}

const char* Renderer3D_GetDebugModeName() {
    static const char* const kNames[] = {
        "Full PBR + Shadows", "Albedo", "World Normals", "Metallic (B)", "Roughness (G)", "Emissive", "Shadow Mask",
    };
    return kNames[g_debug_mode % 7];
}

const char* Renderer3D_GetLastError() { return g_last_error.c_str(); }

std::filesystem::path Renderer3D_GetModelsPath() { return ResourceManager_FilePathGameBase / "models"; }

SDL_Texture* Renderer3D_RenderMainMap(int32_t width, int32_t height) {
    if (!Renderer3D_IsEnabled()) {
        return nullptr;
    }

    if (!EnsureTargets(width, height) || !EnsurePipelines()) {
        return nullptr;
    }

    const World* world = ResourceManager_GetActiveWorld();
    const bool has_terrain = EnsureTerrain(world);
    EnsureModelsLoaded();

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g_device);
    if (!cmd) {
        g_last_error = std::string("SDL_AcquireGPUCommandBuffer: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        return nullptr;
    }

    const Mat4 vp = ComputeCameraVP(width, height);

    const float scale_to_tiles =
        static_cast<float>(Gfx_MapScalingFactor) /
        (static_cast<float>(GFX_MAP_TILE_SIZE) * static_cast<float>(GFX_SCALE_DENOMINATOR));
    const float target_x =
        (static_cast<float>(Gfx_MapWindowUlx) + 0.5f * static_cast<float>(width)) * scale_to_tiles;
    const float target_z =
        (static_cast<float>(Gfx_MapWindowUly) + 0.5f * static_cast<float>(height)) * scale_to_tiles;
    const float visible_h = std::max(2.0f, static_cast<float>(height) * scale_to_tiles);
    constexpr float kFovY = 45.0f * (3.14159265f / 180.0f);
    constexpr float kPitch = 58.0f * (3.14159265f / 180.0f);
    const float cam_dist = (0.5f * visible_h) / std::tan(0.5f * kFovY);
    const float cam_pos[3] = {
        target_x,
        g_top_down ? cam_dist : (cam_dist * std::sin(kPitch)),
        g_top_down ? target_z : (target_z + cam_dist * std::cos(kPitch)),
    };
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float shadow_extent = visible_h * std::max(aspect, 1.0f) * 0.9f;

    const Mat4 light_proj =
        Mat4Ortho(-shadow_extent, shadow_extent, -shadow_extent, shadow_extent, 1.0f, 120.0f);
    const Mat4 light_view = Mat4LookAt(target_x - 0.45f * 45.0f, 0.82f * 45.0f, target_z - 0.35f * 45.0f,
                                       target_x, 0.0f, target_z, 0.0f, 1.0f, 0.0f);
    const Mat4 light_vp = Mat4Mul(light_proj, light_view);

    std::vector<BuildingHeightBox> building_heights;
    building_heights.reserve(128);

    // Gather up to 8 dynamic combat point lights (muzzle flashes, explosions, projectiles)
    g_frame_point_lights.count = 0;
    g_frame_point_lights.active = true;
    auto push_point_light = [&](float lx, float ly, float lz, float rad, float r, float g, float b, float intensity) {
        if (g_frame_point_lights.count >= 8) {
            return;
        }
        const int idx = g_frame_point_lights.count++;
        g_frame_point_lights.pos_rad[idx][0] = lx;
        g_frame_point_lights.pos_rad[idx][1] = ly;
        g_frame_point_lights.pos_rad[idx][2] = lz;
        g_frame_point_lights.pos_rad[idx][3] = rad;
        g_frame_point_lights.col_int[idx][0] = r;
        g_frame_point_lights.col_int[idx][1] = g;
        g_frame_point_lights.col_int[idx][2] = b;
        g_frame_point_lights.col_int[idx][3] = intensity;
    };
    {
        const int32_t cull_x0 = GameManager_MapView.ulx - 4;
        const int32_t cull_y0 = GameManager_MapView.uly - 4;
        const int32_t cull_x1 = GameManager_MapView.lrx + 4;
        const int32_t cull_y1 = GameManager_MapView.lry + 4;
        auto scan_combat_lights = [&](SmartList<UnitInfo>& list, bool is_particle_list) {
            for (auto it = list.Begin(), it_end = list.End(); it != it_end && g_frame_point_lights.count < 8; ++it) {
                const UnitInfo& u = *it;
                if (u.grid_x < cull_x0 || u.grid_x > cull_x1 || u.grid_y < cull_y0 || u.grid_y > cull_y1) {
                    continue;
                }
                if (!GameManager_AllVisible && !u.IsVisibleToTeam(GameManager_PlayerTeam)) {
                    continue;
                }
                const ResourceID ut = u.GetUnitType();
                const float lx = static_cast<float>(u.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float lz = static_cast<float>(u.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                if (is_particle_list) {
                    if (ut == RKTSMOKE) {
                        continue;
                    }
                    if (ut == TORPEDO) {
                        push_point_light(lx, 0.25f, lz, 1.8f, 0.25f, 0.85f, 1.0f, 1.4f);
                    } else if (ut == ROCKET) {
                        push_point_light(lx, 0.65f, lz, 2.2f, 1.0f, 0.65f, 0.25f, 2.0f);
                    } else if (ut == BLDEXPLD || ut == AIREXPLD || ut == LNDEXPLD || ut == SEAEXPLD ||
                               ut == HITEXPLD) {
                        push_point_light(lx, 0.55f, lz, 4.0f, 1.0f, 0.52f, 0.14f, 3.6f);
                    } else {
                        push_point_light(lx, 0.45f, lz, 2.5f, 1.0f, 0.82f, 0.42f, 2.6f);
                    }
                } else {
                    if ((u.flags & EXPLODING) || (u.GetOrder() == ORDER_EXPLODE && u.hits == 0)) {
                        push_point_light(lx, 0.55f, lz, 4.0f, 1.0f, 0.52f, 0.14f, 3.6f);
                    } else if (u.GetOrder() == ORDER_FIRE ||
                               u.GetOrderState() == ORDER_STATE_FIRE_IN_PROGRESS) {
                        push_point_light(lx, 0.50f, lz, 2.6f, 1.0f, 0.85f, 0.45f, 2.8f);
                    }
                }
            }
        };
        scan_combat_lights(UnitsManager_ParticleUnits, true);
        scan_combat_lights(UnitsManager_MobileLandSeaUnits, false);
        scan_combat_lights(UnitsManager_StationaryUnits, false);
        scan_combat_lights(UnitsManager_MobileAirUnits, false);
    }

    // Pass 1: Shadow depth map
    {
        SDL_GPUDepthStencilTargetInfo shadow_target{};
        shadow_target.texture = g_shadow_tex;
        shadow_target.clear_depth = 1.0f;
        shadow_target.load_op = SDL_GPU_LOADOP_CLEAR;
        shadow_target.store_op = SDL_GPU_STOREOP_STORE;
        shadow_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        shadow_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

        if (SDL_GPURenderPass* spass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &shadow_target)) {
            if (g_shadow_pipeline) {
                SDL_BindGPUGraphicsPipeline(spass, g_shadow_pipeline);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_GroundCoverUnits, false, true, false,
                             nullptr, nullptr, true);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, true, false,
                             &building_heights, nullptr);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, true, false);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, true, false, nullptr,
                             &building_heights);
            }
            SDL_EndGPURenderPass(spass);
        }
    }

    // Pass 2: Main HDR color + depth (with MSAA resolve when available)
    SDL_GPUColorTargetInfo color_target{};
    color_target.clear_color = SDL_FColor{0.05f, 0.08f, 0.13f, 1.0f};
    color_target.load_op = SDL_GPU_LOADOP_CLEAR;
    if (g_msaa_color_tex && g_sample_count != SDL_GPU_SAMPLECOUNT_1) {
        color_target.texture = g_msaa_color_tex;
        color_target.resolve_texture = g_hdr_color_tex;
        color_target.store_op = SDL_GPU_STOREOP_RESOLVE;
    } else {
        color_target.texture = g_hdr_color_tex;
        color_target.store_op = SDL_GPU_STOREOP_STORE;
    }

    SDL_GPUDepthStencilTargetInfo depth_target{};
    depth_target.texture = g_depth_gpu_tex;
    depth_target.clear_depth = 1.0f;
    depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
    depth_target.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color_target, 1, &depth_target);
    if (pass) {
        if (has_terrain && g_terrain_pipeline && g_terrain_tex && g_terrain_vb && g_terrain_ib && g_terrain_index_count > 0 &&
            g_water_depth_tex && g_linear_clamp_sampler) {
            SDL_BindGPUGraphicsPipeline(pass, g_terrain_pipeline);
            TerrainVsUniforms tv_u{vp, light_vp};
            SDL_PushGPUVertexUniformData(cmd, 0, &tv_u, sizeof(tv_u));
            struct TerrainPsUniformData {
                float light_dir[4];
                float shore_color[4];
                float point_light_count[4];
                float pl_pos_rad[8][4];
                float pl_col_int[8][4];
            } t_ps_u{};
            t_ps_u.light_dir[0] = -0.45f;
            t_ps_u.light_dir[1] = 0.82f;
            t_ps_u.light_dir[2] = -0.35f;
            t_ps_u.shore_color[0] = g_terrain_shore_rgb[0];
            t_ps_u.shore_color[1] = g_terrain_shore_rgb[1];
            t_ps_u.shore_color[2] = g_terrain_shore_rgb[2];
            t_ps_u.shore_color[3] = GameManager_DisplayButtonGrid ? 1.0f : 0.0f;
            if (g_frame_point_lights.count > 0) {
                t_ps_u.point_light_count[0] = static_cast<float>(g_frame_point_lights.count);
                std::memcpy(t_ps_u.pl_pos_rad, g_frame_point_lights.pos_rad, sizeof(t_ps_u.pl_pos_rad));
                std::memcpy(t_ps_u.pl_col_int, g_frame_point_lights.col_int, sizeof(t_ps_u.pl_col_int));
            }
            SDL_PushGPUFragmentUniformData(cmd, 0, &t_ps_u, sizeof(t_ps_u));

            SDL_GPUBufferBinding vb_bind{g_terrain_vb, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);

            SDL_GPUBufferBinding ib_bind{g_terrain_ib, 0};
            SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);

            SDL_GPUTextureSamplerBinding tex_binds[3] = {
                {g_terrain_tex, g_terrain_sampler},
                {g_shadow_tex, g_shadow_sampler},
                {g_water_depth_tex, g_linear_clamp_sampler},
            };
            SDL_BindGPUFragmentSamplers(pass, 0, tex_binds, 3);

            SDL_DrawGPUIndexedPrimitives(pass, g_terrain_index_count, 1, 0, 0, 0);
        }

        if (g_model_pipeline && g_model_blend_pipeline && g_white_tex) {
            SDL_BindGPUGraphicsPipeline(pass, g_model_pipeline);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_GroundCoverUnits, false, false, false,
                         nullptr, nullptr, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, false, false,
                         building_heights.empty() ? &building_heights : nullptr, nullptr);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, false, false);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, false, false, nullptr,
                         &building_heights);

            if (has_terrain && g_water_pipeline && g_water_vb && g_water_ib && g_water_depth_tex &&
                g_linear_clamp_sampler) {
                SDL_BindGPUGraphicsPipeline(pass, g_water_pipeline);
                TerrainVsUniforms wv_u{vp, light_vp};
                SDL_PushGPUVertexUniformData(cmd, 0, &wv_u, sizeof(wv_u));
                const float time_sec = static_cast<float>(SDL_GetTicks()) * 0.001f;
                float wp_u[12] = {-0.45f, 0.82f, -0.35f, 0.0f, cam_pos[0], cam_pos[1], cam_pos[2], time_sec,
                                  g_terrain_water_rgb[0], g_terrain_water_rgb[1], g_terrain_water_rgb[2],
                                  GameManager_DisplayButtonGrid ? 1.0f : 0.0f};
                SDL_PushGPUFragmentUniformData(cmd, 0, wp_u, sizeof(wp_u));

                SDL_GPUBufferBinding wvb_bind{g_water_vb, 0};
                SDL_BindGPUVertexBuffers(pass, 0, &wvb_bind, 1);

                SDL_GPUBufferBinding wib_bind{g_water_ib, 0};
                SDL_BindGPUIndexBuffer(pass, &wib_bind, SDL_GPU_INDEXELEMENTSIZE_16BIT);

                SDL_GPUTextureSamplerBinding wtex_binds[3] = {
                    {g_terrain_tex, g_terrain_sampler},
                    {g_shadow_tex, g_shadow_sampler},
                    {g_water_depth_tex, g_linear_clamp_sampler},
                };
                SDL_BindGPUFragmentSamplers(pass, 0, wtex_binds, 3);

                SDL_DrawGPUIndexedPrimitives(pass, 6, 1, 0, 0, 0);
            }

            DrawGroundDecals(cmd, pass, vp, light_vp, cam_pos);

            SDL_BindGPUGraphicsPipeline(pass, g_model_blend_pipeline);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_GroundCoverUnits, false, false, true,
                         nullptr, nullptr, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, false, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, false, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, false, true, nullptr,
                         &building_heights);
        }

        SDL_EndGPURenderPass(pass);
    }

    // Pass 2b-2d: Half-res Normal+Depth SSAO composited onto g_hdr_color_tex before Bloom
    {
        Mat4 inv_vp{};
        if (g_terrain_ssao_normal_pipeline && g_ssao_normal_pipeline && g_ssao_pipeline &&
            g_main_ssao_composite_pipeline && g_main_normal_tex && g_main_ssao_depth_tex && g_main_ssao_tex &&
            g_shadow_sampler && g_linear_clamp_sampler && g_bloom_w > 0 && g_bloom_h > 0 && Mat4Invert(vp, inv_vp)) {
            SDL_GPUColorTargetInfo nct{};
            nct.texture = g_main_normal_tex;
            nct.clear_color = SDL_FColor{0.5f, 1.0f, 0.5f, 0.0f};
            nct.load_op = SDL_GPU_LOADOP_CLEAR;
            nct.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPUDepthStencilTargetInfo ndt{};
            ndt.texture = g_main_ssao_depth_tex;
            ndt.clear_depth = 1.0f;
            ndt.load_op = SDL_GPU_LOADOP_CLEAR;
            ndt.store_op = SDL_GPU_STOREOP_STORE;
            ndt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            ndt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            if (SDL_GPURenderPass* npass = SDL_BeginGPURenderPass(cmd, &nct, 1, &ndt)) {
                if (has_terrain && g_terrain_vb && g_terrain_ib && g_terrain_index_count > 0) {
                    SDL_BindGPUGraphicsPipeline(npass, g_terrain_ssao_normal_pipeline);
                    TerrainVsUniforms tv_u{vp, light_vp};
                    SDL_PushGPUVertexUniformData(cmd, 0, &tv_u, sizeof(tv_u));
                    SDL_GPUBufferBinding vb_bind{g_terrain_vb, 0};
                    SDL_BindGPUVertexBuffers(npass, 0, &vb_bind, 1);
                    SDL_GPUBufferBinding ib_bind{g_terrain_ib, 0};
                    SDL_BindGPUIndexBuffer(npass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                    SDL_DrawGPUIndexedPrimitives(npass, g_terrain_index_count, 1, 0, 0, 0);
                }
                if (g_white_tex) {
                    SDL_BindGPUGraphicsPipeline(npass, g_ssao_normal_pipeline);
                    DrawUnitList(cmd, npass, vp, light_vp, cam_pos, UnitsManager_GroundCoverUnits, false, false, false,
                                 nullptr, nullptr, true, true);
                    DrawUnitList(cmd, npass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, false, false,
                                 nullptr, nullptr, false, true);
                    DrawUnitList(cmd, npass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, false, false,
                                 nullptr, nullptr, false, true);
                }
                SDL_EndGPURenderPass(npass);
            }

            SDL_GPUColorTargetInfo sct{};
            sct.texture = g_main_ssao_tex;
            sct.clear_color = SDL_FColor{1.0f, 1.0f, 1.0f, 1.0f};
            sct.load_op = SDL_GPU_LOADOP_CLEAR;
            sct.store_op = SDL_GPU_STOREOP_STORE;
            if (SDL_GPURenderPass* sp = SDL_BeginGPURenderPass(cmd, &sct, 1, nullptr)) {
                SDL_BindGPUGraphicsPipeline(sp, g_ssao_pipeline);
                SDL_GPUTextureSamplerBinding sb[2] = {
                    {g_main_ssao_depth_tex, g_shadow_sampler},
                    {g_main_normal_tex, g_shadow_sampler},
                };
                SDL_BindGPUFragmentSamplers(sp, 0, sb, 2);
                struct {
                    Mat4 inv_vp;
                    Mat4 vp;
                    float params[4];
                } su{inv_vp, vp, {0.45f, 0.0020f, 1.25f, 0.0f}};
                SDL_PushGPUFragmentUniformData(cmd, 0, &su, sizeof(su));
                SDL_DrawGPUPrimitives(sp, 3, 1, 0, 0);
                SDL_EndGPURenderPass(sp);
            }

            SDL_GPUColorTargetInfo cct{};
            cct.texture = g_hdr_color_tex;
            cct.load_op = SDL_GPU_LOADOP_LOAD;
            cct.store_op = SDL_GPU_STOREOP_STORE;
            if (SDL_GPURenderPass* cp = SDL_BeginGPURenderPass(cmd, &cct, 1, nullptr)) {
                SDL_BindGPUGraphicsPipeline(cp, g_main_ssao_composite_pipeline);
                SDL_GPUTextureSamplerBinding cb[2] = {
                    {g_main_ssao_tex, g_linear_clamp_sampler},
                    {g_main_normal_tex, g_shadow_sampler},
                };
                SDL_BindGPUFragmentSamplers(cp, 0, cb, 2);
                const float cu[4] = {1.0f / static_cast<float>(g_bloom_w), 1.0f / static_cast<float>(g_bloom_h),
                                     0.42f, 0.0f};
                SDL_PushGPUFragmentUniformData(cmd, 0, cu, sizeof(cu));
                SDL_DrawGPUPrimitives(cp, 3, 1, 0, 0);
                SDL_EndGPURenderPass(cp);
            }

            // Pass 2e: Screen-space deferred light quads (PowerGen auras, building lights, vehicle headlamps)
            if (g_deferred_light_pipeline && g_light_vb && g_light_ib) {
                static std::vector<LightQuadVertex> light_verts;
                light_verts.clear();
                int32_t light_count = 0;

                auto add_deferred_light = [&](float lx, float ly, float lz, float rad, float r, float g, float b,
                                              float intensity, float sx = 0.0f, float sy = -1.0f, float sz = 0.0f,
                                              float spot_cos = -2.0f) {
                    if (light_count >= kMaxDeferredLights) {
                        return;
                    }
                    float min_nx = 2.0f, min_ny = 2.0f, max_nx = -2.0f, max_ny = -2.0f;
                    bool any_in_front = false;
                    for (int c = 0; c < 8; ++c) {
                        const float cx = lx + ((c & 1) ? rad : -rad);
                        const float cy = ly + ((c & 2) ? rad : -rad);
                        const float cz = lz + ((c & 4) ? rad : -rad);
                        const float vx = vp.m[0] * cx + vp.m[4] * cy + vp.m[8] * cz + vp.m[12];
                        const float vy = vp.m[1] * cx + vp.m[5] * cy + vp.m[9] * cz + vp.m[13];
                        const float vw = vp.m[3] * cx + vp.m[7] * cy + vp.m[11] * cz + vp.m[15];
                        if (vw > 0.05f) {
                            any_in_front = true;
                            const float nx = vx / vw;
                            const float ny = vy / vw;
                            min_nx = std::min(min_nx, nx);
                            min_ny = std::min(min_ny, ny);
                            max_nx = std::max(max_nx, nx);
                            max_ny = std::max(max_ny, ny);
                        }
                    }
                    if (!any_in_front || max_nx < -1.0f || min_nx > 1.0f || max_ny < -1.0f || min_ny > 1.0f) {
                        return;
                    }
                    min_nx = std::clamp(min_nx, -1.0f, 1.0f);
                    min_ny = std::clamp(min_ny, -1.0f, 1.0f);
                    max_nx = std::clamp(max_nx, -1.0f, 1.0f);
                    max_ny = std::clamp(max_ny, -1.0f, 1.0f);

                    light_verts.push_back({min_nx, min_ny, lx, ly, lz, rad, r, g, b, intensity, sx, sy, sz, spot_cos});
                    light_verts.push_back({max_nx, min_ny, lx, ly, lz, rad, r, g, b, intensity, sx, sy, sz, spot_cos});
                    light_verts.push_back({max_nx, max_ny, lx, ly, lz, rad, r, g, b, intensity, sx, sy, sz, spot_cos});
                    light_verts.push_back({min_nx, max_ny, lx, ly, lz, rad, r, g, b, intensity, sx, sy, sz, spot_cos});
                    ++light_count;
                };

                const int32_t cull_x0 = GameManager_MapView.ulx - 4;
                const int32_t cull_y0 = GameManager_MapView.uly - 4;
                const int32_t cull_x1 = GameManager_MapView.lrx + 4;
                const int32_t cull_y1 = GameManager_MapView.lry + 4;
                const float t_sec = static_cast<float>(SDL_GetTicks()) * 0.001f;

                // Stationary buildings: PowerGen cyan auras, PowerStation core+corner auras, active work lights
                for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                     it != it_end && light_count < kMaxDeferredLights; ++it) {
                    const UnitInfo& u = *it;
                    if (u.grid_x < cull_x0 || u.grid_x > cull_x1 || u.grid_y < cull_y0 || u.grid_y > cull_y1 ||
                        u.hits == 0) {
                        continue;
                    }
                    if (!GameManager_AllVisible && !u.IsVisibleToTeam(GameManager_PlayerTeam)) {
                        continue;
                    }
                    const ResourceID ut = u.GetUnitType();
                    const float ux = static_cast<float>(u.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                    const float uz = static_cast<float>(u.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                    const float pulse = 0.72f + 0.28f * std::sin(t_sec * 2.8f + static_cast<float>(u.grid_x + u.grid_y));

                    if (ut == POWGEN && u.IsPowered()) {
                        add_deferred_light(ux, 0.45f, uz, 1.65f, 0.22f, 0.72f, 1.0f, 0.70f * pulse);
                    } else if (ut == POWERSTN && u.IsPowered()) {
                        add_deferred_light(ux, 0.95f, uz, 1.85f, 1.0f, 0.25f, 0.12f, 0.95f * pulse);
                        const float off = 0.56f;
                        const float corners[4][2] = {{0.0f, -off}, {off, 0.0f}, {0.0f, off}, {-off, 0.0f}};
                        for (int c = 0; c < 4; ++c) {
                            add_deferred_light(ux + corners[c][0], 0.62f, uz + corners[c][1], 1.65f, 0.22f, 0.72f,
                                               1.0f, 0.85f * pulse);
                        }
                    } else if ((ut == LIGHTPLT || ut == LANDPLT || ut == AIRPLT) && u.GetOrder() == ORDER_BUILD) {
                        add_deferred_light(ux, 0.45f, uz, 1.60f, 1.0f, 0.78f, 0.42f, 0.42f);
                    } else if (ut == MININGST && u.IsPowered()) {
                        const float ms_pulse = 0.5f * (1.0f + std::sin(t_sec * 3.0f));
                        add_deferred_light(ux + 0.55f, 0.35f, uz - 0.55f, 1.65f, 1.0f, 0.48f, 0.12f,
                                           0.90f * ms_pulse);
                    } else if (ut == RESEARCH && u.IsPowered()) {
                        add_deferred_light(ux, 0.45f, uz, 1.45f, 0.45f, 0.85f, 1.0f, 0.35f);
                    }
                }

                // Mobile ground vehicles: warm directional headlamps
                static constexpr float kDirX[8] = {0.0f, 0.7071f, 1.0f, 0.7071f, 0.0f, -0.7071f, -1.0f, -0.7071f};
                static constexpr float kDirZ[8] = {-1.0f, -0.7071f, 0.0f, 0.7071f, 1.0f, 0.7071f, 0.0f, -0.7071f};
                for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                          it_end = UnitsManager_MobileLandSeaUnits.End();
                     it != it_end && light_count < kMaxDeferredLights; ++it) {
                    const UnitInfo& u = *it;
                    if (u.grid_x < cull_x0 || u.grid_x > cull_x1 || u.grid_y < cull_y0 || u.grid_y > cull_y1 ||
                        u.hits == 0 || ((u.flags & MOBILE_SEA_UNIT) && !(u.flags & MOBILE_LAND_UNIT))) {
                        continue;
                    }
                    if (!GameManager_AllVisible && !u.IsVisibleToTeam(GameManager_PlayerTeam)) {
                        continue;
                    }
                    const int32_t dir = u.angle & 0x07;
                    const float fx = kDirX[dir];
                    const float fz = kDirZ[dir];
                    const float ux = static_cast<float>(u.x) / static_cast<float>(GFX_MAP_TILE_SIZE) + fx * 0.32f;
                    const float uz = static_cast<float>(u.y) / static_cast<float>(GFX_MAP_TILE_SIZE) + fz * 0.32f;
                    add_deferred_light(ux, 0.40f, uz, 2.2f, 1.0f, 0.92f, 0.75f, 1.15f, fx, -0.45f, fz, 0.72f);
                }

                if (light_count > 0) {
                    const Uint32 upload_bytes = static_cast<Uint32>(light_verts.size() * sizeof(LightQuadVertex));
                    SDL_GPUTransferBufferCreateInfo tbi{};
                    tbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                    tbi.size = upload_bytes;
                    if (SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(g_device, &tbi)) {
                        if (void* mapped = SDL_MapGPUTransferBuffer(g_device, tb, false)) {
                            std::memcpy(mapped, light_verts.data(), upload_bytes);
                            SDL_UnmapGPUTransferBuffer(g_device, tb);
                        }
                        if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd)) {
                            SDL_GPUTransferBufferLocation src{tb, 0};
                            SDL_GPUBufferRegion dst{g_light_vb, 0, upload_bytes};
                            SDL_UploadToGPUBuffer(cp, &src, &dst, false);
                            SDL_EndGPUCopyPass(cp);
                        }
                        SDL_ReleaseGPUTransferBuffer(g_device, tb);
                    }

                    SDL_GPUColorTargetInfo lct{};
                    lct.texture = g_hdr_color_tex;
                    lct.load_op = SDL_GPU_LOADOP_LOAD;
                    lct.store_op = SDL_GPU_STOREOP_STORE;
                    if (SDL_GPURenderPass* lpass = SDL_BeginGPURenderPass(cmd, &lct, 1, nullptr)) {
                        SDL_BindGPUGraphicsPipeline(lpass, g_deferred_light_pipeline);
                        SDL_GPUBufferBinding vbb{g_light_vb, 0};
                        SDL_BindGPUVertexBuffers(lpass, 0, &vbb, 1);
                        SDL_GPUBufferBinding ibb{g_light_ib, 0};
                        SDL_BindGPUIndexBuffer(lpass, &ibb, SDL_GPU_INDEXELEMENTSIZE_16BIT);
                        SDL_GPUTextureSamplerBinding lb[2] = {
                            {g_main_ssao_depth_tex, g_shadow_sampler},
                            {g_main_normal_tex, g_shadow_sampler},
                        };
                        SDL_BindGPUFragmentSamplers(lpass, 0, lb, 2);
                        SDL_PushGPUFragmentUniformData(cmd, 0, &inv_vp, sizeof(inv_vp));
                        SDL_DrawGPUIndexedPrimitives(lpass, static_cast<Uint32>(light_count * 6), 1, 0, 0, 0);
                        SDL_EndGPURenderPass(lpass);
                    }
                }
                g_last_deferred_light_count = light_count;
            }

            // Pass 2f-2g: Half-res SSGI ray-march -> bilateral additive composite onto g_hdr_color_tex before Bloom
            if (g_ssgi_pipeline && g_ssgi_composite_pipeline && g_main_ssgi_tex && g_hdr_color_tex &&
                g_main_ssao_depth_tex && g_main_normal_tex && g_linear_clamp_sampler && g_shadow_sampler) {
                SDL_GPUColorTargetInfo gi_sct{};
                gi_sct.texture = g_main_ssgi_tex;
                gi_sct.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
                gi_sct.load_op = SDL_GPU_LOADOP_CLEAR;
                gi_sct.store_op = SDL_GPU_STOREOP_STORE;
                if (SDL_GPURenderPass* sp = SDL_BeginGPURenderPass(cmd, &gi_sct, 1, nullptr)) {
                    SDL_BindGPUGraphicsPipeline(sp, g_ssgi_pipeline);
                    SDL_GPUTextureSamplerBinding sb[3] = {
                        {g_hdr_color_tex, g_linear_clamp_sampler},
                        {g_main_ssao_depth_tex, g_shadow_sampler},
                        {g_main_normal_tex, g_shadow_sampler},
                    };
                    SDL_BindGPUFragmentSamplers(sp, 0, sb, 3);
                    struct {
                        Mat4 inv_vp;
                        Mat4 vp;
                        float params[4];
                    } giu{inv_vp, vp, {1.85f, 1.35f, 0.55f, 0.0f}};
                    SDL_PushGPUFragmentUniformData(cmd, 0, &giu, sizeof(giu));
                    SDL_DrawGPUPrimitives(sp, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(sp);
                }

                SDL_GPUColorTargetInfo gi_cct{};
                gi_cct.texture = g_hdr_color_tex;
                gi_cct.load_op = SDL_GPU_LOADOP_LOAD;
                gi_cct.store_op = SDL_GPU_STOREOP_STORE;
                if (SDL_GPURenderPass* cp = SDL_BeginGPURenderPass(cmd, &gi_cct, 1, nullptr)) {
                    SDL_BindGPUGraphicsPipeline(cp, g_ssgi_composite_pipeline);
                    SDL_GPUTextureSamplerBinding cb[2] = {
                        {g_main_ssgi_tex, g_linear_clamp_sampler},
                        {g_main_normal_tex, g_shadow_sampler},
                    };
                    SDL_BindGPUFragmentSamplers(cp, 0, cb, 2);
                    const float cu[4] = {1.0f / static_cast<float>(g_bloom_w), 1.0f / static_cast<float>(g_bloom_h),
                                         0.85f, 0.0f};
                    SDL_PushGPUFragmentUniformData(cmd, 0, cu, sizeof(cu));
                    SDL_DrawGPUPrimitives(cp, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(cp);
                }
            }
        }
    }

    // Pass 3-6: Bloom Extract -> Horizontal Blur -> Vertical Blur -> Composite to g_color_gpu_tex
    if (g_bloom_extract_pipeline && g_bloom_blur_pipeline && g_bloom_composite_pipeline && g_hdr_color_tex &&
        g_bloom_tex_a && g_bloom_tex_b && g_linear_clamp_sampler && g_bloom_w > 0 && g_bloom_h > 0) {
        // Pass 3: Bright-pass extract (g_hdr_color_tex -> g_bloom_tex_a)
        SDL_GPUColorTargetInfo ct_a{};
        ct_a.texture = g_bloom_tex_a;
        ct_a.load_op = SDL_GPU_LOADOP_DONT_CARE;
        ct_a.store_op = SDL_GPU_STOREOP_STORE;
        if (SDL_GPURenderPass* bpass = SDL_BeginGPURenderPass(cmd, &ct_a, 1, nullptr)) {
            SDL_BindGPUGraphicsPipeline(bpass, g_bloom_extract_pipeline);
            SDL_GPUTextureSamplerBinding bind{g_hdr_color_tex, g_linear_clamp_sampler};
            SDL_BindGPUFragmentSamplers(bpass, 0, &bind, 1);
            SDL_DrawGPUPrimitives(bpass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(bpass);
        }

        // Pass 4: Horizontal blur (g_bloom_tex_a -> g_bloom_tex_b)
        SDL_GPUColorTargetInfo ct_b{};
        ct_b.texture = g_bloom_tex_b;
        ct_b.load_op = SDL_GPU_LOADOP_DONT_CARE;
        ct_b.store_op = SDL_GPU_STOREOP_STORE;
        if (SDL_GPURenderPass* bpass = SDL_BeginGPURenderPass(cmd, &ct_b, 1, nullptr)) {
            SDL_BindGPUGraphicsPipeline(bpass, g_bloom_blur_pipeline);
            float dir[4] = {1.0f / static_cast<float>(g_bloom_w), 0.0f, 0.0f, 0.0f};
            SDL_PushGPUFragmentUniformData(cmd, 0, dir, sizeof(dir));
            SDL_GPUTextureSamplerBinding bind{g_bloom_tex_a, g_linear_clamp_sampler};
            SDL_BindGPUFragmentSamplers(bpass, 0, &bind, 1);
            SDL_DrawGPUPrimitives(bpass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(bpass);
        }

        // Pass 5: Vertical blur (g_bloom_tex_b -> g_bloom_tex_a)
        if (SDL_GPURenderPass* bpass = SDL_BeginGPURenderPass(cmd, &ct_a, 1, nullptr)) {
            SDL_BindGPUGraphicsPipeline(bpass, g_bloom_blur_pipeline);
            float dir[4] = {0.0f, 1.0f / static_cast<float>(g_bloom_h), 0.0f, 0.0f};
            SDL_PushGPUFragmentUniformData(cmd, 0, dir, sizeof(dir));
            SDL_GPUTextureSamplerBinding bind{g_bloom_tex_b, g_linear_clamp_sampler};
            SDL_BindGPUFragmentSamplers(bpass, 0, &bind, 1);
            SDL_DrawGPUPrimitives(bpass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(bpass);
        }

        // Pass 6: Composite + soft highlight roll-off (g_hdr_color_tex + g_bloom_tex_a -> g_color_gpu_tex)
        SDL_GPUColorTargetInfo ct_out{};
        ct_out.texture = g_color_gpu_tex;
        ct_out.load_op = SDL_GPU_LOADOP_DONT_CARE;
        ct_out.store_op = SDL_GPU_STOREOP_STORE;
        if (SDL_GPURenderPass* bpass = SDL_BeginGPURenderPass(cmd, &ct_out, 1, nullptr)) {
            SDL_BindGPUGraphicsPipeline(bpass, g_bloom_composite_pipeline);
            SDL_GPUTextureSamplerBinding binds[2] = {
                {g_hdr_color_tex, g_linear_clamp_sampler},
                {g_bloom_tex_a, g_linear_clamp_sampler},
            };
            SDL_BindGPUFragmentSamplers(bpass, 0, binds, 2);
            SDL_DrawGPUPrimitives(bpass, 3, 1, 0, 0);
            SDL_EndGPURenderPass(bpass);
        }
    }

    if (!SDL_SubmitGPUCommandBuffer(cmd)) {
        g_last_error = std::string("SDL_SubmitGPUCommandBuffer: ") + SDL_GetError();
        SDL_Log("Renderer3D: %s", g_last_error.c_str());
        return nullptr;
    }

    return g_color_sdl_tex;
}

bool Renderer3D_ScreenToMapPixels(int32_t screen_x, int32_t screen_y, int32_t& out_map_px, int32_t& out_map_py) {
    if (!Renderer3D_IsEnabled()) {
        return false;
    }

    WindowInfo* map_win = WindowManager_GetWindow(WINDOW_MAIN_MAP);
    if (!map_win) {
        return false;
    }

    const int32_t win_w = map_win->window.lrx - map_win->window.ulx + 1;
    const int32_t win_h = map_win->window.lry - map_win->window.uly + 1;
    if (win_w <= 0 || win_h <= 0) {
        return false;
    }

    const Mat4 vp = ComputeCameraVP(win_w, win_h);
    Mat4 inv_vp;
    if (!Mat4Invert(vp, inv_vp)) {
        return false;
    }

    const float local_x = static_cast<float>(screen_x - map_win->window.ulx);
    const float local_y = static_cast<float>(screen_y - map_win->window.uly);
    const float ndc_x = 2.0f * ((local_x + 0.5f) / static_cast<float>(win_w)) - 1.0f;
    const float ndc_y = 1.0f - 2.0f * ((local_y + 0.5f) / static_cast<float>(win_h));

    float nx, ny, nz, fx, fy, fz;
    UnprojectPoint(inv_vp, ndc_x, ndc_y, 0.0f, nx, ny, nz);
    UnprojectPoint(inv_vp, ndc_x, ndc_y, 1.0f, fx, fy, fz);

    const float dy = fy - ny;
    if (std::fabs(dy) < 1e-6f) {
        return false;
    }

    const float t = -ny / dy;
    if (t < 0.0f) {
        return false;
    }

    const float hit_x = nx + t * (fx - nx);
    const float hit_z = nz + t * (fz - nz);

    out_map_px = static_cast<int32_t>(std::floor(hit_x * static_cast<float>(GFX_MAP_TILE_SIZE)));
    out_map_py = static_cast<int32_t>(std::floor(hit_z * static_cast<float>(GFX_MAP_TILE_SIZE)));
    return true;
}

void Renderer3D_RenderOverlays2D(SDL_Renderer* renderer) {
    if (!renderer || !Renderer3D_IsEnabled()) {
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

    const Mat4 vp = ComputeCameraVP(win_w, win_h);
    const SDL_Rect clip = {map_win->window.ulx, map_win->window.uly, win_w, win_h};
    SDL_SetRenderClipRect(renderer, &clip);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    auto project = [&](float wx, float wy, float wz, float& sx, float& sy) -> bool {
        const float* m = vp.m;
        const float cx = m[0] * wx + m[4] * wy + m[8] * wz + m[12];
        const float cy = m[1] * wx + m[5] * wy + m[9] * wz + m[13];
        const float cw = m[3] * wx + m[7] * wy + m[11] * wz + m[15];
        if (cw <= 0.01f) {
            return false;
        }
        const float ndc_x = cx / cw;
        const float ndc_y = cy / cw;
        if (ndc_x < -4.0f || ndc_x > 4.0f || ndc_y < -4.0f || ndc_y > 4.0f) {
            return false;
        }
        sx = static_cast<float>(map_win->window.ulx) + (ndc_x * 0.5f + 0.5f) * static_cast<float>(win_w);
        sy = static_cast<float>(map_win->window.uly) + (0.5f - ndc_y * 0.5f) * static_cast<float>(win_h);
        return true;
    };

    auto draw_world_circle = [&](float cx, float cz, float radius_tiles, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
        if (radius_tiles <= 0.0f) {
            return;
        }
        constexpr int kSegments = 72;
        constexpr float kTwoPi = 6.28318530718f;
        SDL_SetRenderDrawColor(renderer, r, g, b, a);
        for (int i = 0; i < kSegments; ++i) {
            const float a0 = (static_cast<float>(i) / kSegments) * kTwoPi;
            const float a1 = (static_cast<float>(i + 1) / kSegments) * kTwoPi;
            float p0x, p0y, p1x, p1y;
            if (project(cx + std::cos(a0) * radius_tiles, 0.03f, cz + std::sin(a0) * radius_tiles, p0x, p0y) &&
                project(cx + std::cos(a1) * radius_tiles, 0.03f, cz + std::sin(a1) * radius_tiles, p1x, p1y)) {
                SDL_RenderLine(renderer, p0x, p0y, p1x, p1y);
            }
        }
    };

    auto draw_unit_rings = [&](UnitInfo* unit) {
        if (!unit || unit->GetOrder() == ORDER_DISABLE) {
            return;
        }
        SmartPointer<UnitValues> unit_values(unit->GetBaseValues());
        if (!unit_values) {
            return;
        }
        const float cx = static_cast<float>(unit->x) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const float cz = static_cast<float>(unit->y) / static_cast<float>(GFX_MAP_TILE_SIZE);
        if (GameManager_DisplayButtonRange) {
            const int32_t range = unit_values->GetAttribute(ATTRIB_RANGE);
            if (range > 0) {
                const bool anti_air = (Access_GetValidAttackTargetTypes(unit->GetUnitType()) & MOBILE_AIR_UNIT) != 0;
                if (anti_air) {
                    draw_world_circle(cx, cz, static_cast<float>(range), 255, 190, 40, 220);
                } else {
                    draw_world_circle(cx, cz, static_cast<float>(range), 240, 60, 60, 220);
                }
            }
        }
        if (GameManager_DisplayButtonScan) {
            const int32_t scan = unit_values->GetAttribute(ATTRIB_SCAN);
            if (scan > 0) {
                draw_world_circle(cx, cz, static_cast<float>(scan) + 0.04f, 250, 235, 65, 210);
            }
        }
    };

    // Draw movement paths and range/scan rings for selected and locked units
    if (GameManager_SelectedUnit != nullptr) {
        UnitInfo* sel = &*GameManager_SelectedUnit;
        const bool active_state = sel->GetOrderState() == ORDER_STATE_EXECUTING_ORDER ||
                                  sel->GetOrderState() == ORDER_STATE_MOVE_GETTING_PATH ||
                                  sel->GetOrderState() == ORDER_STATE_READY_TO_EXECUTE_ORDER ||
                                  sel->GetOrder() == ORDER_BUILD;
        if (active_state && (GameManager_AllVisible || sel->IsVisibleToTeam(GameManager_PlayerTeam))) {
            if (sel->team == GameManager_PlayerTeam && sel->path != nullptr) {
                static constexpr float kMarkerA[8][2] = {{0, -10}, {8, -8}, {10, 0},  {8, 8},
                                                         {0, 10},  {-8, 8}, {-10, 0}, {-8, -8}};
                static constexpr float kMarkerB[8][2] = {{-10, 10}, {-12, 0}, {-10, -10}, {0, -12},
                                                         {10, -10}, {12, 0},  {10, 10},   {0, 12}};
                static constexpr float kMarkerC[8][2] = {{10, 10},   {0, 12},  {-10, 10}, {-12, 0},
                                                         {-10, -10}, {0, -12}, {10, -10}, {12, 0}};
                auto dir_angle = [](int32_t dx, int32_t dy) -> int32_t {
                    if (dx == 0 && dy < 0) return 0;
                    if (dx > 0 && dy < 0) return 1;
                    if (dx > 0 && dy == 0) return 2;
                    if (dx > 0 && dy > 0) return 3;
                    if (dx == 0 && dy > 0) return 4;
                    if (dx < 0 && dy > 0) return 5;
                    if (dx < 0 && dy == 0) return 6;
                    return 7;
                };
                auto draw_marker = [&](float wx, float wz, int32_t angle, Uint8 r, Uint8 g, Uint8 b) {
                    constexpr float kInv64 = 1.0f / 64.0f;
                    float ax, ay, bx, by, cx, cy;
                    if (project(wx + kMarkerA[angle][0] * kInv64, 0.04f, wz + kMarkerA[angle][1] * kInv64, ax, ay) &&
                        project(wx + kMarkerB[angle][0] * kInv64, 0.04f, wz + kMarkerB[angle][1] * kInv64, bx, by) &&
                        project(wx + kMarkerC[angle][0] * kInv64, 0.04f, wz + kMarkerC[angle][1] * kInv64, cx, cy)) {
                        SDL_SetRenderDrawColor(renderer, r, g, b, 240);
                        SDL_RenderLine(renderer, ax, ay, bx, by);
                        SDL_RenderLine(renderer, bx, by, cx, cy);
                        SDL_RenderLine(renderer, cx, cy, ax, ay);
                    }
                };
                if (auto* gp = dynamic_cast<GroundPath*>(sel->path.Get())) {
                    SmartObjectArray<PathStep> steps = gp->GetSteps();
                    const uint32_t steps_count = steps.GetCount();
                    const uint32_t start_idx = gp->GetStepIndex();
                    int32_t limited_speed = (sel->group_speed ? sel->group_speed - 1 : sel->speed) * 4 + sel->move_fraction;
                    const int32_t base_speed = sel->GetBaseValues()->GetAttribute(ATTRIB_SPEED) * 4;
                    int32_t gx = sel->grid_x;
                    int32_t gy = sel->grid_y;
                    for (uint32_t i = start_idx; i < steps_count; ++i) {
                        const int32_t px = steps[i]->x;
                        const int32_t py = steps[i]->y;
                        const int32_t nx = gx + px;
                        const int32_t ny = gy + py;
                        if (limited_speed < 0) {
                            limited_speed += base_speed;
                        }
                        int32_t cost = Access_IsAccessible(sel->GetUnitType(), sel->team, nx, ny, AccessModifier_NoModifiers);
                        if (px && py) {
                            cost = (cost * 3) / 2;
                        }
                        limited_speed -= cost;
                        const bool this_turn = (limited_speed >= 0);
                        const Uint8 r = this_turn ? 75 : 80;
                        const Uint8 g = this_turn ? 165 : 235;
                        const Uint8 b = this_turn ? 255 : 95;
                        if (px || py) {
                            draw_marker(static_cast<float>(gx) + 0.5f, static_cast<float>(gy) + 0.5f, dir_angle(px, py),
                                        r, g, b);
                        }
                        if (i + 1 == steps_count) {
                            draw_marker(static_cast<float>(nx) + 0.5f, static_cast<float>(ny) + 0.5f,
                                        dir_angle(px, py), 80, 235, 95);
                        }
                        gx = nx;
                        gy = ny;
                    }
                } else if (auto* ap = dynamic_cast<AirPath*>(sel->path.Get())) {
                    std::vector<AirPathMarker> markers;
                    ap->GetDrawMarkers(sel, markers);
                    for (const auto& m : markers) {
                        const Uint8 r = m.is_turn_end ? 80 : 75;
                        const Uint8 g = m.is_turn_end ? 235 : 165;
                        const Uint8 b = m.is_turn_end ? 95 : 255;
                        draw_marker(m.world_x, m.world_z, m.angle, r, g, b);
                    }
                } else {
                    std::vector<Point> cells;
                    sel->path->GetCells(sel, cells);
                    if (cells.size() >= 2) {
                        const int32_t cur_speed = sel->group_speed ? sel->group_speed - 1 : sel->speed;
                        for (size_t i = 0; i + 1 < cells.size(); ++i) {
                            const bool this_turn = (static_cast<int32_t>(i) < cur_speed);
                            const Uint8 r = this_turn ? 75 : 80;
                            const Uint8 g = this_turn ? 165 : 235;
                            const Uint8 b = this_turn ? 255 : 95;
                            const int32_t dx = cells[i + 1].x - cells[i].x;
                            const int32_t dy = cells[i + 1].y - cells[i].y;
                            draw_marker(static_cast<float>(cells[i].x) + 0.5f, static_cast<float>(cells[i].y) + 0.5f,
                                        dir_angle(dx, dy), r, g, b);
                            if (i + 2 == cells.size()) {
                                draw_marker(static_cast<float>(cells[i + 1].x) + 0.5f,
                                            static_cast<float>(cells[i + 1].y) + 0.5f, dir_angle(dx, dy), 80, 235, 95);
                            }
                        }
                    }
                }
            }
            draw_unit_rings(sel);
        }
        if (GameManager_DisplayButtonLock && (GameManager_DisplayButtonRange || GameManager_DisplayButtonScan) &&
            GameManager_LockedUnits.GetCount()) {
            for (auto it = GameManager_LockedUnits.Begin(), it_end = GameManager_LockedUnits.End(); it != it_end;
                 ++it) {
                if ((*it).team != GameManager_PlayerTeam &&
                    ((*it).GetOrderState() == ORDER_STATE_EXECUTING_ORDER ||
                     (*it).GetOrderState() == ORDER_STATE_READY_TO_EXECUTE_ORDER) &&
                    (GameManager_AllVisible || (*it).IsVisibleToTeam(GameManager_PlayerTeam))) {
                    draw_unit_rings(it->Get());
                }
            }
        }
    }

    auto get_overlay_sprite = [&](ResourceID id) -> SDL_Texture* {
        const int32_t key = static_cast<int32_t>(id);
        auto it = g_overlay_sprite_cache.find(key);
        if (it != g_overlay_sprite_cache.end()) {
            return it->second;
        }
        const auto* hdr = reinterpret_cast<const ImageSimpleHeader*>(ResourceManager_LoadResource(id));
        const SDL_Palette* pal = Svga_GetPalette();
        if (!hdr || hdr->width <= 0 || hdr->height <= 0 || !pal || !pal->colors) {
            g_overlay_sprite_cache[key] = nullptr;
            return nullptr;
        }
        SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC,
                                             hdr->width, hdr->height);
        if (!tex) {
            g_overlay_sprite_cache[key] = nullptr;
            return nullptr;
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
        std::vector<uint32_t> rgba(static_cast<size_t>(hdr->width) * static_cast<size_t>(hdr->height));
        const uint8_t* src = reinterpret_cast<const uint8_t*>(hdr + 1);
        for (size_t i = 0; i < rgba.size(); ++i) {
            if (src[i] == hdr->transparent_color) {
                rgba[i] = 0u;
            } else {
                const SDL_Color& c = pal->colors[src[i]];
                rgba[i] = (static_cast<uint32_t>(c.r) << 24) | (static_cast<uint32_t>(c.g) << 16) |
                          (static_cast<uint32_t>(c.b) << 8) | 0xFFu;
            }
        }
        SDL_UpdateTexture(tex, nullptr, rgba.data(), hdr->width * static_cast<int32_t>(sizeof(uint32_t)));
        g_overlay_sprite_cache[key] = tex;
        return tex;
    };

    // Survey markers (raw materials, fuel, gold) using original M.A.X. sprites
    const bool show_survey =
        GameManager_DisplayButtonSurvey ||
        (GameManager_SelectedUnit != nullptr && Access_IsSurveyorOverlayActive(&*GameManager_SelectedUnit));
    if (show_survey && ResourceManager_CargoMap) {
        const CTInfo* team_info = &UnitsManager_TeamInfo[GameManager_PlayerTeam];
        const uint16_t mask = (GameManager_MaxSurvey ? 0xFFFFu : 0x0000u) |
                              (team_info && team_info->team_units ? team_info->team_units->hash_team_id : 0u);
        const int32_t x0 = std::max<int32_t>(0, GameManager_MapView.ulx - 2);
        const int32_t y0 = std::max<int32_t>(0, GameManager_MapView.uly - 2);
        const int32_t x1 = std::min<int32_t>(ResourceManager_MapSize.x - 1, GameManager_MapView.lrx + 2);
        const int32_t y1 = std::min<int32_t>(ResourceManager_MapSize.y - 1, GameManager_MapView.lry + 2);
        for (int32_t gy = y0; gy <= y1; ++gy) {
            for (int32_t gx = x0; gx <= x1; ++gx) {
                const uint16_t val = ResourceManager_CargoMap[ResourceManager_MapSize.x * gy + gx];
                if (!(val & mask) || Access_GetModifiedSurfaceType(gx, gy) == SURFACE_TYPE_AIR) {
                    continue;
                }
                const int32_t resource_value = std::min<int32_t>(val & CARGO_MASK, 16);
                ResourceID rid = INVALID_ID;
                if (Gfx_ZoomLevel > 16) {
                    const ResourceID base = (val & CARGO_GOLD) ? GOLDMK0 : ((val & CARGO_FUEL) ? FUELMK0 : RAWMSK0);
                    rid = static_cast<ResourceID>(base + resource_value);
                } else if (resource_value > 0) {
                    const ResourceID base = (val & CARGO_GOLD) ? SMGDMK1 : ((val & CARGO_FUEL) ? SMFLMK1 : SMRWMK1);
                    rid = static_cast<ResourceID>(base + resource_value - 1);
                }
                if (rid == INVALID_ID) {
                    continue;
                }
                if (SDL_Texture* tex = get_overlay_sprite(rid)) {
                    float sx, sy, sx_edge, sy_edge;
                    if (project(static_cast<float>(gx) + 0.5f, 0.02f, static_cast<float>(gy) + 0.5f, sx, sy) &&
                        project(static_cast<float>(gx) + 1.0f, 0.02f, static_cast<float>(gy) + 0.5f, sx_edge,
                                sy_edge)) {
                        float tw = 0.0f, th = 0.0f;
                        SDL_GetTextureSize(tex, &tw, &th);
                        const float tile_px = std::max(8.0f, std::abs(sx_edge - sx) * 2.0f);
                        const float scale = std::min(1.0f, (tile_px * 0.72f) / std::max(1.0f, std::max(tw, th)));
                        const float dw = tw * scale;
                        const float dh = th * scale;
                        const SDL_FRect dst = {sx - dw * 0.5f, sy - dh * 0.5f, dw, dh};
                        SDL_RenderTexture(renderer, tex, nullptr, &dst);
                    }
                }
            }
        }
    }

    auto draw_unit_list_2d = [&](SmartList<UnitInfo>& list, bool is_air) {
        for (auto it = list.Begin(), it_end = list.End(); it != it_end; ++it) {
            const UnitInfo& unit = *it;
            if (!GameManager_AllVisible && !unit.IsVisibleToTeam(GameManager_PlayerTeam)) {
                continue;
            }
            const bool is_selected = (&*GameManager_SelectedUnit == &unit);
            const bool is_unit_ready =
                (unit.team == GameManager_PlayerTeam && unit.GetOrderState() == ORDER_STATE_UNIT_READY &&
                 unit.GetParent() != nullptr);
            const bool want_hits = GameManager_DisplayButtonHits;
            const bool want_ammo = GameManager_DisplayButtonAmmo && unit.team == GameManager_PlayerTeam;
            const bool want_name = (GameManager_DisplayButtonNames && unit.team == GameManager_PlayerTeam &&
                                    (unit.flags & SELECTABLE)) ||
                                   is_unit_ready;
            const bool want_colors = GameManager_DisplayButtonColors && !(unit.flags & STATIONARY) &&
                                     (unit.flags & SELECTABLE);
            const bool want_status = GameManager_DisplayButtonStatus && (unit.flags & SELECTABLE);
            if (!want_hits && !want_ammo && !want_name && !want_colors && !want_status) {
                continue;
            }
            const ResourceID ut = unit.GetUnitType();
            if (ut == LRGTAPE || ut == SMLTAPE || ut == LRGRUBLE || ut == SMLRUBLE) {
                continue;
            }
            UnitValues* base_vals = unit.GetBaseValues();
            if (!base_vals) {
                continue;
            }

            const float wx = static_cast<float>(unit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
            const float wz = static_cast<float>(unit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);

            if (want_colors) {
                float team_rgb[3];
                GetTeamColor(unit.team, team_rgb);
                const Uint8 cr = static_cast<Uint8>(std::clamp(team_rgb[0] * 255.0f, 0.0f, 255.0f));
                const Uint8 cg = static_cast<Uint8>(std::clamp(team_rgb[1] * 255.0f, 0.0f, 255.0f));
                const Uint8 cb = static_cast<Uint8>(std::clamp(team_rgb[2] * 255.0f, 0.0f, 255.0f));
                const float h = 0.45f;
                float c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y;
                if (project(wx - h, 0.025f, wz - h, c0x, c0y) && project(wx + h, 0.025f, wz - h, c1x, c1y) &&
                    project(wx + h, 0.025f, wz + h, c2x, c2y) && project(wx - h, 0.025f, wz + h, c3x, c3y)) {
                    SDL_SetRenderDrawColor(renderer, cr, cg, cb, 235);
                    SDL_RenderLine(renderer, c0x, c0y, c1x, c1y);
                    SDL_RenderLine(renderer, c1x, c1y, c2x, c2y);
                    SDL_RenderLine(renderer, c2x, c2y, c3x, c3y);
                    SDL_RenderLine(renderer, c3x, c3y, c0x, c0y);
                }
            }

            if (want_status) {
                if (unit.GetOrder() == ORDER_DISABLE) {
                    if (SDL_Texture* tex = get_overlay_sprite(IL_DSBLD)) {
                        float dsx, dsy;
                        if (project(wx, 0.25f, wz, dsx, dsy)) {
                            float tw = 0.0f, th = 0.0f;
                            SDL_GetTextureSize(tex, &tw, &th);
                            const SDL_FRect dst = {dsx - tw * 0.5f, dsy - th * 0.5f, tw, th};
                            SDL_RenderTexture(renderer, tex, nullptr, &dst);
                        }
                    }
                } else if (unit.speed > 0 || unit.shots > 0) {
                    SDL_Texture* t_spd = unit.speed > 0 ? get_overlay_sprite(IL_SPEED) : nullptr;
                    SDL_Texture* t_sht = unit.shots > 0 ? get_overlay_sprite(IL_SHOTS) : nullptr;
                    float dsx, dsy;
                    if ((t_spd || t_sht) && project(wx, 0.05f, wz + 0.35f, dsx, dsy)) {
                        float w1 = 0.0f, h1 = 0.0f, w2 = 0.0f, h2 = 0.0f;
                        if (t_spd) SDL_GetTextureSize(t_spd, &w1, &h1);
                        if (t_sht) SDL_GetTextureSize(t_sht, &w2, &h2);
                        const float gap = (t_spd && t_sht) ? 3.0f : 0.0f;
                        const float total_w = w1 + w2 + gap;
                        float cur_x = dsx - total_w * 0.5f;
                        if (t_spd) {
                            const SDL_FRect dst = {cur_x, dsy - h1 * 0.5f, w1, h1};
                            SDL_RenderTexture(renderer, t_spd, nullptr, &dst);
                            cur_x += w1 + gap;
                        }
                        if (t_sht) {
                            const SDL_FRect dst = {cur_x, dsy - h2 * 0.5f, w2, h2};
                            SDL_RenderTexture(renderer, t_sht, nullptr, &dst);
                        }
                    }
                }
            }

            const float top_y = is_air ? 1.25f : 0.95f;
            float sx, sy;
            if (!project(wx, top_y, wz, sx, sy)) {
                continue;
            }

            const float bar_w = is_selected ? 36.0f : 26.0f;
            const float bar_h = 4.0f;
            const float bx = sx - bar_w * 0.5f;
            float cur_by = sy - 6.0f;

            auto draw_bar = [&](int32_t actual, int32_t max_val) {
                if (max_val <= 0) {
                    return false;
                }
                const SDL_FRect bg = {bx - 1.0f, cur_by - 1.0f, bar_w + 2.0f, bar_h + 2.0f};
                SDL_SetRenderDrawColor(renderer, 10, 12, 16, 210);
                SDL_RenderFillRect(renderer, &bg);
                const float ratio = std::clamp(static_cast<float>(actual) / static_cast<float>(max_val), 0.0f, 1.0f);
                const SDL_FRect fg = {bx, cur_by, bar_w * ratio, bar_h};
                if (ratio > 0.5f) {
                    SDL_SetRenderDrawColor(renderer, 60, 220, 90, 240);
                } else if (ratio > 0.25f) {
                    SDL_SetRenderDrawColor(renderer, 235, 195, 50, 240);
                } else {
                    SDL_SetRenderDrawColor(renderer, 235, 65, 65, 240);
                }
                SDL_RenderFillRect(renderer, &fg);
                cur_by += bar_h + 2.0f;
                return true;
            };

            if (want_hits) {
                draw_bar(unit.hits, base_vals->GetAttribute(ATTRIB_HITS));
            }
            if (want_ammo) {
                draw_bar(unit.ammo, base_vals->GetAttribute(ATTRIB_AMMO));
            }
            if (want_name) {
                char text[128];
                const UnitInfo* anchor = &unit;
                uint8_t text_color = COLOR_YELLOW;
                if (is_unit_ready) {
                    const UnitInfo* parent = unit.GetParent();
                    const char* const kCompletionLabels[3] = {_(d7d0), _(2ec0), _(7c23)};
                    const Unit& p_base = ResourceManager_GetUnit(parent->GetUnitType());
                    std::snprintf(text, sizeof(text), kCompletionLabels[p_base.GetGender()],
                                  p_base.GetSingularName().data());
                    if (parent->flags & STATIONARY) {
                        anchor = parent;
                    }
                    text_color = 0x1F;
                } else {
                    const_cast<UnitInfo&>(unit).GetDisplayName(text, sizeof(text));
                }
                if (text[0] != '\0') {
                    const bool is_b = (anchor->flags & BUILDING) != 0;
                    const bool is_st = (anchor->flags & STATIONARY) != 0;
                    const bool is_2x2 = (is_b || is_st) && (anchor->x - anchor->grid_x * GFX_MAP_TILE_SIZE) >= 48;
                    const int32_t zoom_lvl = is_b ? Gfx_ZoomLevel : (Gfx_ZoomLevel / 2);
                    const int32_t font_id =
                        (zoom_lvl >= 42) ? GNW_TEXT_FONT_1 : ((zoom_lvl >= 24) ? GNW_TEXT_FONT_5 : GNW_TEXT_FONT_2);
                    const int32_t box_w = is_2x2 ? 120 : (is_b ? 72 : 64);
                    const int32_t box_h = is_2x2 ? 72 : 44;
                    const std::string key = std::string(text) + "|" + std::to_string(font_id) + "|" +
                                            std::to_string(box_w) + "|" + std::to_string(text_color);
                    SDL_Texture* ntex = nullptr;
                    auto nit = g_unit_name_cache.find(key);
                    if (nit != g_unit_name_cache.end()) {
                        ntex = nit->second;
                    } else {
                        const auto prev_font = Text_GetFont();
                        Text_SetFont(font_id);
                        std::vector<uint8_t> idx_buf(static_cast<size_t>(box_w) * static_cast<size_t>(box_h), 0u);
                        Rect text_area{2, 2, box_w - 3, box_h - 3};
                        Rect draw_area{0, 0, box_w - 1, box_h - 1};
                        Text_AutofitTextBox(idx_buf.data(), static_cast<uint16_t>(box_w), text, &text_area,
                                            &draw_area, GNW_TEXT_OUTLINE | text_color, true);
                        Text_SetFont(prev_font);

                        const SDL_Palette* pal = Svga_GetPalette();
                        if (pal && pal->colors) {
                            ntex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC,
                                                     box_w, box_h);
                            if (ntex) {
                                SDL_SetTextureBlendMode(ntex, SDL_BLENDMODE_BLEND);
                                SDL_SetTextureScaleMode(ntex, SDL_SCALEMODE_LINEAR);
                                std::vector<uint32_t> rgba(idx_buf.size());
                                for (size_t k = 0; k < idx_buf.size(); ++k) {
                                    const uint8_t px = idx_buf[k];
                                    if (px == 0u) {
                                        rgba[k] = 0u;
                                    } else {
                                        const SDL_Color& c = pal->colors[px];
                                        rgba[k] = (static_cast<uint32_t>(c.r) << 24) |
                                                  (static_cast<uint32_t>(c.g) << 16) |
                                                  (static_cast<uint32_t>(c.b) << 8) | 0xFFu;
                                    }
                                }
                                SDL_UpdateTexture(ntex, nullptr, rgba.data(),
                                                  box_w * static_cast<int32_t>(sizeof(uint32_t)));
                            }
                        }
                        g_unit_name_cache[key] = ntex;
                    }
                    if (ntex) {
                        const uint8_t alpha =
                            is_unit_ready ? (((SDL_GetTicks() / 320u) % 2u == 0u) ? 255 : 65) : 255;
                        SDL_SetTextureAlphaMod(ntex, alpha);
                        const float awx = static_cast<float>(anchor->x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                        const float awz = static_cast<float>(anchor->y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                        float nx, ny;
                        if (project(awx, is_b ? 0.30f : 0.20f, awz, nx, ny)) {
                            const SDL_FRect dst = {nx - box_w * 0.5f, ny - box_h * 0.5f,
                                                   static_cast<float>(box_w), static_cast<float>(box_h)};
                            SDL_RenderTexture(renderer, ntex, nullptr, &dst);
                        }
                    }
                }
            }
        }
    };

    draw_unit_list_2d(UnitsManager_StationaryUnits, false);
    draw_unit_list_2d(UnitsManager_MobileLandSeaUnits, false);
    draw_unit_list_2d(UnitsManager_MobileAirUnits, true);

    // Combat FX: projectiles, rockets, torpedoes, smoke trails, and explosions
    {
        auto get_particle_sprite = [&](ResourceID ut, uint16_t img_idx) -> const ParticleSpriteEntry* {
            const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(ut)) << 16) | img_idx;
            auto it = g_particle_sprite_cache.find(key);
            if (it != g_particle_sprite_cache.end()) {
                return it->second.tex ? &it->second : nullptr;
            }
            ParticleSpriteEntry entry{};
            uint8_t* sprite_data = ResourceManager_GetUnit(ut).GetSpriteData();
            const SDL_Palette* pal = Svga_GetPalette();
            if (sprite_data && pal && pal->colors) {
                auto* multi = reinterpret_cast<struct ImageMultiHeader*>(sprite_data);
                if (img_idx < multi->image_count) {
                    const int32_t offset =
                        reinterpret_cast<const int32_t*>(sprite_data + sizeof(multi->image_count))[img_idx];
                    auto* frame = reinterpret_cast<struct ImageMultiFrameHeader*>(sprite_data + offset);
                    if (frame && frame->width > 0 && frame->height > 0 && frame->width <= 512 && frame->height <= 512) {
                        std::vector<uint32_t> rgba(static_cast<size_t>(frame->width) * static_cast<size_t>(frame->height),
                                                   0u);
                        const uint32_t* row_offsets = reinterpret_cast<const uint32_t*>(&frame->rows);
                        for (int32_t ry = 0; ry < frame->height; ++ry) {
                            const uint8_t* p = &sprite_data[row_offsets[ry]];
                            int32_t rx = 0;
                            while (*p != 0xFF) {
                                const uint8_t skip = *p++;
                                const uint8_t count = *p++;
                                rx += skip;
                                for (uint8_t k = 0; k < count; ++k) {
                                    if (rx < frame->width) {
                                        const SDL_Color& c = pal->colors[p[k]];
                                        rgba[static_cast<size_t>(ry) * frame->width + rx] =
                                            (static_cast<uint32_t>(c.r) << 24) | (static_cast<uint32_t>(c.g) << 16) |
                                            (static_cast<uint32_t>(c.b) << 8) | 0xFFu;
                                    }
                                    ++rx;
                                }
                                p += count;
                            }
                        }
                        if (SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888,
                                                                 SDL_TEXTUREACCESS_STATIC, frame->width, frame->height)) {
                            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                            SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                            SDL_UpdateTexture(tex, nullptr, rgba.data(),
                                              frame->width * static_cast<int32_t>(sizeof(uint32_t)));
                            entry.tex = tex;
                            entry.width = frame->width;
                            entry.height = frame->height;
                            entry.hotx = frame->hotx;
                            entry.hoty = frame->hoty;
                        }
                    }
                }
            }
            auto [ins, _] = g_particle_sprite_cache.emplace(key, entry);
            return ins->second.tex ? &ins->second : nullptr;
        };

        auto draw_fx_list = [&](SmartList<UnitInfo>& fx_list, bool only_exploding) {
            for (auto it = fx_list.Begin(), it_end = fx_list.End(); it != it_end; ++it) {
                const UnitInfo& punit = *it;
                if (only_exploding && !(punit.flags & (EXPLODING | MISSILE_UNIT)) &&
                    !(punit.GetOrder() == ORDER_EXPLODE && punit.hits == 0)) {
                    continue;
                }
                if (!GameManager_AllVisible && !punit.IsVisibleToTeam(GameManager_PlayerTeam)) {
                    const auto* hm = UnitsManager_TeamInfo[GameManager_PlayerTeam].heat_map.get();
                    if (!hm || hm->GetComplete(punit.grid_x, punit.grid_y) == 0) {
                        continue;
                    }
                }
                const ResourceID ut = punit.GetUnitType();
                const float wx = static_cast<float>(punit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float wz = static_cast<float>(punit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float wy = (ut == ROCKET || ut == RKTSMOKE || ut == AIREXPLD)
                                     ? 0.55f
                                     : ((ut == TORPEDO) ? 0.05f : 0.25f);

                float sx, sy, sx_edge, sy_edge;
                if (!project(wx, wy, wz, sx, sy) || !project(wx + 1.0f, wy, wz, sx_edge, sy_edge)) {
                    continue;
                }

                if (ut == ROCKET || ut == TORPEDO) {
                    static constexpr float kDirX[8] = {0.0f, 0.707f, 1.0f, 0.707f, 0.0f, -0.707f, -1.0f, -0.707f};
                    static constexpr float kDirZ[8] = {-1.0f, -0.707f, 0.0f, 0.707f, 1.0f, 0.707f, 0.0f, -0.707f};
                    const int32_t dir = punit.angle & 0x07;
                    float tx, ty;
                    if (project(wx - kDirX[dir] * 0.45f, wy, wz - kDirZ[dir] * 0.45f, tx, ty)) {
                        if (ut == ROCKET) {
                            SDL_SetRenderDrawColor(renderer, 255, 165, 50, 215);
                        } else {
                            SDL_SetRenderDrawColor(renderer, 160, 230, 255, 195);
                        }
                        SDL_RenderLine(renderer, sx, sy, tx, ty);
                    }
                }

                if (const ParticleSpriteEntry* pse = get_particle_sprite(ut, punit.image_index)) {
                    const float tile_px = std::max(16.0f, std::abs(sx_edge - sx));
                    const float scale = tile_px / 64.0f;
                    const SDL_FRect dst = {
                        sx - static_cast<float>(pse->hotx) * scale,
                        sy - static_cast<float>(pse->hoty) * scale,
                        static_cast<float>(pse->width) * scale,
                        static_cast<float>(pse->height) * scale,
                    };
                    SDL_RenderTexture(renderer, pse->tex, nullptr, &dst);
                }
            }
        };

        draw_fx_list(UnitsManager_StationaryUnits, true);
        draw_fx_list(UnitsManager_MobileLandSeaUnits, true);
        draw_fx_list(UnitsManager_MobileAirUnits, true);
        draw_fx_list(UnitsManager_ParticleUnits, false);

        // Mining Station steam & Factory smoke stacks (when powered)
        if (!g_steam_sdl_tex) {
            constexpr int32_t kS = 64;
            uint8_t px[kS * kS * 4];
            for (int32_t y = 0; y < kS; ++y) {
                const float dy = (static_cast<float>(y) + 0.5f) / static_cast<float>(kS) * 2.0f - 1.0f;
                for (int32_t x = 0; x < kS; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kS) * 2.0f - 1.0f;
                    const float r = std::sqrt(dx * dx + dy * dy);
                    const float wisp = 0.85f + 0.15f * std::sin(dx * 5.0f + dy * 3.0f) * std::cos(dy * 4.0f);
                    const float a = std::clamp(1.0f - r / wisp, 0.0f, 1.0f);
                    const float soft = a * a * (3.0f - 2.0f * a);
                    const size_t idx = static_cast<size_t>(y * kS + x) * 4u;
                    px[idx + 0] = 235;
                    px[idx + 1] = 240;
                    px[idx + 2] = 245;
                    px[idx + 3] = static_cast<uint8_t>(soft * 255.0f);
                }
            }
            g_steam_sdl_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kS, kS);
            if (g_steam_sdl_tex) {
                SDL_UpdateTexture(g_steam_sdl_tex, nullptr, px, kS * 4);
                SDL_SetTextureBlendMode(g_steam_sdl_tex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(g_steam_sdl_tex, SDL_SCALEMODE_LINEAR);
            }
        }
        const float t_sec = static_cast<float>(SDL_GetTicks()) * 0.001f;
        if (g_steam_sdl_tex) {
            auto emit_plume = [&](float ex, float ey, float ez, float seed, uint8_t cr, uint8_t cg, uint8_t cb,
                                  float base_size, float rise_h, float drift_x, uint8_t max_alpha, int num_puffs = 5) {
                SDL_SetTextureColorMod(g_steam_sdl_tex, cr, cg, cb);
                for (int p = 0; p < num_puffs; ++p) {
                    const float phase =
                        std::fmod(t_sec * 0.45f + seed + static_cast<float>(p) / static_cast<float>(num_puffs), 1.0f);
                    const float px_w = ex + phase * drift_x + std::sin(t_sec * 1.4f + static_cast<float>(p)) * 0.04f;
                    const float py_w = ey + phase * rise_h;
                    const float pz_w = ez - phase * 0.14f;
                    float sx, sy, sx_e, sy_e;
                    if (project(px_w, py_w, pz_w, sx, sy) && project(px_w + 1.0f, py_w, pz_w, sx_e, sy_e)) {
                        const float tile_px = std::max(14.0f, std::abs(sx_e - sx));
                        const float size_px = tile_px * (base_size + phase * 0.48f);
                        const float fade_in = std::clamp(phase / 0.15f, 0.0f, 1.0f);
                        const float fade_out = 1.0f - phase;
                        const uint8_t alpha = static_cast<uint8_t>(
                            std::clamp(fade_in * fade_out * static_cast<float>(max_alpha), 0.0f, 255.0f));
                        SDL_SetTextureAlphaMod(g_steam_sdl_tex, alpha);
                        const SDL_FRect dst = {sx - size_px * 0.5f, sy - size_px * 0.5f, size_px, size_px};
                        SDL_RenderTexture(renderer, g_steam_sdl_tex, nullptr, &dst);
                    }
                }
            };

            auto get_model_top_y = [&](ResourceID ut, float footprint) -> float {
                auto mit = g_unit_models.find(static_cast<int32_t>(ut));
                if (mit == g_unit_models.end()) {
                    return 0.75f;
                }
                const LoadedModel& m = mit->second;
                const float sc = footprint / std::max(0.01f, m.footprint_size);
                return 0.06f + (m.max_y - m.min_y) * sc;
            };

            for (auto it = UnitsManager_StationaryUnits.Begin(); it != UnitsManager_StationaryUnits.End(); ++it) {
                UnitInfo& u = *it;
                const ResourceID ut = u.GetUnitType();
                const bool is_factory = (ut == LIGHTPLT || ut == LANDPLT || ut == AIRPLT);
                const bool is_active_fx = is_factory ? (u.GetOrder() == ORDER_BUILD) : u.IsPowered();
                if (!is_active_fx || u.hits == 0 || !u.IsVisibleToTeam(GameManager_PlayerTeam)) {
                    continue;
                }
                const float ux = static_cast<float>(u.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float uz = static_cast<float>(u.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float seed = static_cast<float>((u.grid_x * 37 + u.grid_y * 17) % 100) * 0.01f;

                if (ut == MININGST) {
                    const float pipe_y = get_model_top_y(MININGST, 1.85f) * 0.78f;
                    emit_plume(ux - 0.52f, pipe_y, uz - 0.52f, seed, 235, 242, 250, 0.18f, 0.85f, 0.26f, 130, 5);
                } else if (ut == LANDPLT) {
                    // Heavy Vehicle Plant: two chimneys on the left-hand side
                    const float top_y = get_model_top_y(LANDPLT, 1.85f) * 0.96f;
                    emit_plume(ux - 0.32f, top_y, uz - 0.52f, seed, 120, 124, 132, 0.28f, 1.15f, 0.32f, 210, 8);
                    emit_plume(ux - 0.32f, top_y, uz + 0.10f, seed + 0.41f, 115, 120, 128, 0.26f, 1.05f, 0.30f, 195,
                               8);
                } else if (ut == LIGHTPLT || ut == AIRPLT) {
                    const float top_y = get_model_top_y(ut, 1.85f);
                    emit_plume(ux - 0.34f, top_y * 0.88f, uz - 0.32f, seed, 120, 124, 132, 0.28f, 1.15f, 0.32f, 210,
                               8);
                    if (ut == LIGHTPLT) {
                        emit_plume(ux + 0.30f, top_y * 0.88f, uz - 0.32f, seed + 0.37f, 115, 120, 128, 0.26f, 1.05f,
                                   0.30f, 195, 8);
                    }
                }
            }
            SDL_SetTextureColorMod(g_steam_sdl_tex, 255, 255, 255);
        }

        // Electric arcs inside powered Power Generator & Power Station domes (zero dynamic lights used)
        {
            const uint32_t tick_step = static_cast<uint32_t>(t_sec * 18.0f);
            auto hash_u32 = [](uint32_t x) -> float {
                x ^= x >> 16;
                x *= 0x7feb352du;
                x ^= x >> 15;
                x *= 0x846ca68bu;
                x ^= x >> 16;
                return static_cast<float>(x & 0xFFFFu) / 65535.0f;
            };
            auto draw_dome_arcs = [&](float cx, float cy, float cz, float dome_r, uint32_t unit_seed) {
                for (int a = 0; a < 2; ++a) {
                    const uint32_t h = unit_seed * 131u + tick_step * 37u + static_cast<uint32_t>(a) * 19u;
                    if (hash_u32(h) < 0.28f) {
                        continue; // intermittent crackle
                    }
                    const float ang0 = hash_u32(h + 1u) * 6.2831853f;
                    const float ang1 = ang0 + (hash_u32(h + 2u) - 0.5f) * 2.4f + 1.8f;
                    const float y0 = cy + (hash_u32(h + 3u) - 0.3f) * dome_r * 0.7f;
                    const float y1 = cy + (hash_u32(h + 4u) - 0.3f) * dome_r * 0.7f;
                    float pts[5][2];
                    bool ok = true;
                    for (int s = 0; s < 5; ++s) {
                        const float f = static_cast<float>(s) / 4.0f;
                        const float ang = ang0 + (ang1 - ang0) * f;
                        const float jit = (s == 0 || s == 4) ? 0.0f : (hash_u32(h + 10u + s) - 0.5f) * dome_r * 0.55f;
                        const float wx_p = cx + std::cos(ang) * dome_r * 0.65f + jit;
                        const float wy_p = y0 + (y1 - y0) * f + jit * 0.5f;
                        const float wz_p = cz + std::sin(ang) * dome_r * 0.65f + jit;
                        if (!project(wx_p, wy_p, wz_p, pts[s][0], pts[s][1])) {
                            ok = false;
                            break;
                        }
                    }
                    if (!ok) {
                        continue;
                    }
                    SDL_SetRenderDrawColor(renderer, 70, 190, 255, 165);
                    for (int s = 0; s < 4; ++s) {
                        SDL_RenderLine(renderer, pts[s][0], pts[s][1], pts[s + 1][0], pts[s + 1][1]);
                    }
                    SDL_SetRenderDrawColor(renderer, 225, 250, 255, 220);
                    for (int s = 0; s < 4; ++s) {
                        SDL_RenderLine(renderer, pts[s][0], pts[s][1] - 0.5f, pts[s + 1][0], pts[s + 1][1] - 0.5f);
                    }
                }
            };

            auto pg_it = g_unit_models.find(static_cast<int32_t>(POWGEN));
            auto ps_it = g_unit_models.find(static_cast<int32_t>(POWERSTN));
            const float pg_h = (pg_it != g_unit_models.end())
                                   ? (pg_it->second.max_y - pg_it->second.min_y) *
                                         (0.85f / std::max(0.01f, pg_it->second.footprint_size))
                                   : 0.65f;
            const float ps_h = (ps_it != g_unit_models.end())
                                   ? (ps_it->second.max_y - ps_it->second.min_y) *
                                         (1.85f / std::max(0.01f, ps_it->second.footprint_size))
                                   : 0.90f;
            const float ps_gen_h = (pg_it != g_unit_models.end())
                                       ? (pg_it->second.max_y - pg_it->second.min_y) *
                                             (0.78f / std::max(0.01f, pg_it->second.footprint_size))
                                       : 0.55f;

            for (auto it = UnitsManager_StationaryUnits.Begin(); it != UnitsManager_StationaryUnits.End(); ++it) {
                UnitInfo& u = *it;
                if (!u.IsPowered() || u.hits == 0 || !u.IsVisibleToTeam(GameManager_PlayerTeam)) {
                    continue;
                }
                const ResourceID ut = u.GetUnitType();
                const float ux = static_cast<float>(u.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const float uz = static_cast<float>(u.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
                const uint32_t useed = static_cast<uint32_t>(u.grid_x * 73 + u.grid_y * 139);
                if (ut == POWGEN) {
                    draw_dome_arcs(ux, 0.06f + pg_h * 0.62f, uz, 0.14f, useed);
                } else if (ut == POWERSTN) {
                    const float gen_y = 0.06f + ps_h * 0.13f + ps_gen_h * 0.62f;
                    const float off = 0.56f;
                    const float corners[4][2] = {{0.0f, -off}, {off, 0.0f}, {0.0f, off}, {-off, 0.0f}};
                    for (int c = 0; c < 4; ++c) {
                        if (c == 0 && !g_top_down) {
                            continue; // north Power-Gen is occluded behind the central spire in 2.5D view
                        }
                        draw_dome_arcs(ux + corners[c][0], gen_y, uz + corners[c][1], 0.11f, useed + c * 41u);
                    }
                }
            }
        }
    }

    // Draw crisp 3D-projected corner selection brackets around GameManager_SelectedUnit
    if (GameManager_SelectedUnit != nullptr) {
        const UnitInfo& sel = *GameManager_SelectedUnit;
        const ResourceID ut = sel.GetUnitType();
        const bool is_b = (sel.flags & BUILDING) != 0;
        const bool is_st = (sel.flags & STATIONARY) != 0;
        const bool is_2x2 = (ut == LRGTAPE) || ((is_b || is_st) && (sel.x - sel.grid_x * GFX_MAP_TILE_SIZE) >= 48);
        const float half = is_2x2 ? 1.0f : 0.5f;
        const float tick = is_2x2 ? 0.35f : 0.22f;
        const float cx = static_cast<float>(sel.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const float cz = static_cast<float>(sel.y) / static_cast<float>(GFX_MAP_TILE_SIZE);

        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        SDL_SetRenderDrawColor(renderer, 60, 235, 95, 240);
        for (int i = 0; i < 4; ++i) {
            const float dx = corners[i][0];
            const float dz = corners[i][1];
            float p0x, p0y, p1x, p1y, p2x, p2y;
            if (project(cx + dx * half, 0.02f, cz + dz * half, p0x, p0y) &&
                project(cx + dx * (half - tick), 0.02f, cz + dz * half, p1x, p1y) &&
                project(cx + dx * half, 0.02f, cz + dz * (half - tick), p2x, p2y)) {
                SDL_RenderLine(renderer, p0x, p0y, p1x, p1y);
                SDL_RenderLine(renderer, p0x, p0y, p2x, p2y);
            }
        }
    }

    // Top-right 3D performance & lighting stats overlay
    {
        static uint64_t s_prev_ticks = 0;
        static float s_fps_smooth = 60.0f;
        const uint64_t now_t = SDL_GetTicks();
        if (s_prev_ticks != 0 && now_t > s_prev_ticks) {
            const float inst_fps = 1000.0f / static_cast<float>(now_t - s_prev_ticks);
            s_fps_smooth = s_fps_smooth * 0.90f + std::clamp(inst_fps, 1.0f, 999.0f) * 0.10f;
        }
        s_prev_ticks = now_t;

        char stats_buf[64];
        std::snprintf(stats_buf, sizeof(stats_buf), "FPS:%3d | Lights:%2d | SSAO+SSGI",
                      static_cast<int>(s_fps_smooth + 0.5f), g_last_deferred_light_count);
        const float box_w = static_cast<float>(std::strlen(stats_buf)) * 8.0f + 14.0f;
        const float box_h = 20.0f;
        const float bx = static_cast<float>(map_win->window.lrx) - box_w - 8.0f;
        const float by = static_cast<float>(map_win->window.uly) + 8.0f;
        const SDL_FRect pill = {bx, by, box_w, box_h};
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 12, 16, 22, 175);
        SDL_RenderFillRect(renderer, &pill);
        SDL_SetRenderDrawColor(renderer, 90, 110, 135, 200);
        SDL_RenderRect(renderer, &pill);
        SDL_SetRenderDrawColor(renderer, 185, 230, 195, 255);
        SDL_RenderDebugText(renderer, bx + 7.0f, by + 6.0f, stats_buf);
    }

    SDL_SetRenderClipRect(renderer, nullptr);
}

struct PreviewLayoutConfig {
    float bg_scale = 1.00f;
    float bg_pan_x = 0.50f;
    float bg_pan_y = 0.18f;
    float plat_x = 0.00f;
    float plat_y = -0.189873f;
    float plat_z = 0.00f;
    float plat_scale = 1.61582f;
    float plat_tilt = 3.03798f;
};

namespace {
PreviewLayoutConfig g_preview_layout;
bool g_preview_layout_loaded = false;
bool g_preview_tuner_open = false;
int g_tuner_drag_row = -1;
std::string g_tuner_status;

std::filesystem::path GetPreviewLayoutPath() {
    return Renderer3D_GetModelsPath() / "platform" / "preview_layout.cfg";
}

void LoadPreviewLayout() {
    if (g_preview_layout_loaded) {
        return;
    }
    g_preview_layout_loaded = true;
    std::ifstream in(GetPreviewLayoutPath());
    if (!in.is_open()) {
        return;
    }
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, eq);
        const float val = std::strtof(line.substr(eq + 1).c_str(), nullptr);
        if (key == "bg_scale") g_preview_layout.bg_scale = std::clamp(val, 1.00f, 4.00f);
        else if (key == "bg_pan_x") g_preview_layout.bg_pan_x = std::clamp(val, 0.00f, 1.00f);
        else if (key == "bg_pan_y") g_preview_layout.bg_pan_y = std::clamp(val, 0.00f, 1.00f);
        else if (key == "plat_x") g_preview_layout.plat_x = std::clamp(val, -1.50f, 1.50f);
        else if (key == "plat_y") g_preview_layout.plat_y = std::clamp(val, -1.50f, 1.50f);
        else if (key == "plat_z") g_preview_layout.plat_z = std::clamp(val, -2.00f, 2.00f);
        else if (key == "plat_scale") g_preview_layout.plat_scale = std::clamp(val, 0.30f, 3.00f);
        else if (key == "plat_tilt") g_preview_layout.plat_tilt = std::clamp(val, -15.0f, 45.0f);
    }
}
} // namespace

bool Renderer3D_DrawCornerTurretPreview(SDL_Renderer* renderer, int32_t ulx, int32_t uly, int32_t w, int32_t h) {
    if (!renderer || !Renderer3D_IsAvailable() || !ResourceManager_GetSettings()->GetNumericValue("3d_preview") ||
        w <= 0 || h <= 0 || GameManager_SelectedUnit == nullptr) {
        return false;
    }
    const bool prev_lights_active = g_frame_point_lights.active;
    g_frame_point_lights.active = false;
    struct LightsActiveGuard {
        bool& flag;
        bool prev;
        ~LightsActiveGuard() { flag = prev; }
    } lights_guard{g_frame_point_lights.active, prev_lights_active};
    const UnitInfo& sel = *GameManager_SelectedUnit;
    const ResourceID ut = sel.GetUnitType();
    const bool is_turret = (ut == GUNTURRT || ut == ANTIAIR || ut == ARTYTRRT || ut == ANTIMSSL);
    const bool is_building =
        !is_turret &&
        (((sel.flags & (BUILDING | STATIONARY)) != 0) || ut == CNCT_4W || ut == ROAD || ut == BRIDGE ||
         ut == WTRPLTFM);
    const bool is_vehicle = !is_turret && !is_building && (ut != LRGRUBLE && ut != SMLRUBLE);
    if (!is_turret && !is_building && !is_vehicle) {
        return false;
    }
    if (!EnsurePipelines()) {
        return false;
    }
    EnsureModelsLoaded();
    auto found = g_unit_models.find(static_cast<int32_t>(ut));
    if (found == g_unit_models.end() || !g_model_pipeline || !g_model_blend_pipeline || !g_white_tex) {
        return false;
    }

    const int32_t hdr_h = 0;
    const int32_t view_w = w;
    const int32_t view_h = h;

    if (!g_preview_sdl_tex || g_preview_w != view_w || g_preview_h != view_h) {
        if (g_preview_sdl_tex) {
            SDL_DestroyTexture(g_preview_sdl_tex);
            g_preview_sdl_tex = nullptr;
        }
        if (g_device && g_preview_ssao_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_ssao_tex);
        g_preview_ssao_tex = nullptr;
    }
    if (g_device && g_preview_ssao_depth_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_ssao_depth_tex);
        g_preview_ssao_depth_tex = nullptr;
    }
    if (g_device && g_preview_normal_tex) {
        SDL_ReleaseGPUTexture(g_device, g_preview_normal_tex);
        g_preview_normal_tex = nullptr;
    }
    if (g_device && g_preview_depth_tex) {
            SDL_ReleaseGPUTexture(g_device, g_preview_depth_tex);
            g_preview_depth_tex = nullptr;
        }
        if (g_device && g_preview_msaa_tex) {
            SDL_ReleaseGPUTexture(g_device, g_preview_msaa_tex);
            g_preview_msaa_tex = nullptr;
        }
        if (g_device && g_preview_gpu_tex) {
            SDL_ReleaseGPUTexture(g_device, g_preview_gpu_tex);
            g_preview_gpu_tex = nullptr;
        }
        g_preview_w = 0;
        g_preview_h = 0;

        SDL_GPUTextureCreateInfo ci{};
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = static_cast<Uint32>(view_w);
        ci.height = static_cast<Uint32>(view_h);
        ci.layer_count_or_depth = 1;
        ci.num_levels = 1;
        ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
        g_preview_gpu_tex = SDL_CreateGPUTexture(g_device, &ci);
        if (!g_preview_gpu_tex) {
            return false;
        }
        if (g_sample_count != SDL_GPU_SAMPLECOUNT_1) {
            SDL_GPUTextureCreateInfo mi = ci;
            mi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            mi.sample_count = g_sample_count;
            g_preview_msaa_tex = SDL_CreateGPUTexture(g_device, &mi);
        }
        SDL_GPUTextureCreateInfo di{};
        di.type = SDL_GPU_TEXTURETYPE_2D;
        di.format = g_depth_format;
        di.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        di.width = static_cast<Uint32>(view_w);
        di.height = static_cast<Uint32>(view_h);
        di.layer_count_or_depth = 1;
        di.num_levels = 1;
        di.sample_count = g_preview_msaa_tex ? g_sample_count : SDL_GPU_SAMPLECOUNT_1;
        g_preview_depth_tex = SDL_CreateGPUTexture(g_device, &di);
        if (!g_preview_depth_tex) {
            return false;
        }
        {
            SDL_GPUTextureCreateInfo ni{};
            ni.type = SDL_GPU_TEXTURETYPE_2D;
            ni.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ni.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            ni.width = static_cast<Uint32>(view_w);
            ni.height = static_cast<Uint32>(view_h);
            ni.layer_count_or_depth = 1;
            ni.num_levels = 1;
            ni.sample_count = SDL_GPU_SAMPLECOUNT_1;
            g_preview_normal_tex = SDL_CreateGPUTexture(g_device, &ni);
            g_preview_ssao_tex = SDL_CreateGPUTexture(g_device, &ni);

            SDL_GPUTextureCreateInfo sdi{};
            sdi.type = SDL_GPU_TEXTURETYPE_2D;
            sdi.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
            sdi.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            sdi.width = static_cast<Uint32>(view_w);
            sdi.height = static_cast<Uint32>(view_h);
            sdi.layer_count_or_depth = 1;
            sdi.num_levels = 1;
            sdi.sample_count = SDL_GPU_SAMPLECOUNT_1;
            g_preview_ssao_depth_tex = SDL_CreateGPUTexture(g_device, &sdi);
        }
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, g_preview_gpu_tex);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, view_w);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, view_h);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        g_preview_sdl_tex = SDL_CreateTextureWithProperties(g_renderer, props);
        SDL_DestroyProperties(props);
        if (!g_preview_sdl_tex) {
            return false;
        }
        SDL_SetTextureBlendMode(g_preview_sdl_tex, SDL_BLENDMODE_BLEND);
        g_preview_w = view_w;
        g_preview_h = view_h;
    }

    static float s_preview_yaw = 0.45f;
    static uint64_t s_last_ticks = 0;
    const uint64_t now = SDL_GetTicks();
    const float dt = s_last_ticks ? std::clamp(static_cast<float>(now - s_last_ticks) * 0.001f, 0.0f, 0.1f) : 0.0f;
    s_last_ticks = now;
    if (GameManager_PlayFlic) {
        s_preview_yaw -= dt * 0.85f;
    }

    const LoadedModel& model = found->second;
    LoadPreviewLayout();
    const PreviewLayoutConfig& cfg = g_preview_layout;
    const float plat_scale =
        g_preview_platform_ready ? (cfg.plat_scale / std::max(0.01f, g_preview_platform.footprint_size)) : 1.0f;
    const float plat_h =
        g_preview_platform_ready ? std::max(0.05f, (g_preview_platform.max_y - g_preview_platform.min_y) * plat_scale) : 0.0f;

    float scale = 1.0f;
    float model_h = 0.5f;
    float look_y = 0.35f;
    float cam_dist = 2.05f;
    float cam_y = 1.05f;
    float cam_z = 2.05f;
    if (is_vehicle) {
        // Fixed camera, pedestal, and background across all vehicles
        scale = 1.28f / std::max(0.01f, model.footprint_size);
        model_h = std::max(0.1f, (model.max_y - model.min_y) * scale);
        look_y = 0.45f;
        cam_dist = 2.05f;
        const float tilt_rad = cfg.plat_tilt * (3.14159265f / 180.0f);
        cam_y = look_y + std::sin(tilt_rad) * cam_dist;
        cam_z = std::cos(tilt_rad) * cam_dist;
    } else {
        float building_base = is_turret ? 1.05f : 1.30f;
        if (ut == WTRPLTFM) {
            building_base = 0.85f;
        } else if (ut == CNCT_4W) {
            building_base = 0.65f;
        }
        scale = building_base / std::max(0.01f, model.footprint_size);
        model_h = std::max(0.1f, (model.max_y - model.min_y) * scale);
        look_y = is_turret ? 0.35f : std::clamp(model_h * 0.44f, 0.25f, 0.65f);
        cam_dist = is_turret ? 2.05f : std::max(2.25f, 1.65f + model_h * 0.90f);
        cam_y = is_turret ? 1.05f : (look_y + cam_dist * 0.32f);
        cam_z = cam_dist;
    }

    const float aspect = static_cast<float>(view_w) / static_cast<float>(view_h);
    const Mat4 proj = Mat4Perspective(40.0f * (3.14159265f / 180.0f), aspect, 0.1f, 50.0f);
    const float cam_pos[3] = {0.0f, cam_y, cam_z};
    const Mat4 view = Mat4LookAt(cam_pos[0], cam_pos[1], cam_pos[2], 0.0f, look_y, 0.0f, 0.0f, 1.0f, 0.0f);
    const Mat4 vp = Mat4Mul(proj, view);
    const float preview_light_dir[3] = {0.35f, 0.82f, 0.45f};
    const bool use_preview_shadow = is_vehicle && g_shadow_pipeline && g_shadow_tex;
    const Mat4 light_vp = use_preview_shadow
        ? Mat4Mul(Mat4Ortho(-1.8f, 1.8f, -1.8f, 1.8f, 0.5f, 10.0f),
                  Mat4LookAt(cfg.plat_x + preview_light_dir[0] * 4.0f,
                             cfg.plat_y + preview_light_dir[1] * 4.0f,
                             cfg.plat_z + preview_light_dir[2] * 4.0f,
                             cfg.plat_x, cfg.plat_y + plat_h * 0.5f, cfg.plat_z, 0.0f, 1.0f, 0.0f))
        : Mat4Translate(0.0f, 0.0f, -10.0f); // ndc.z < 0 skips map shadow sampling

    if (SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g_device)) {
        float team_rgb[3];
        GetTeamColor(sel.team, team_rgb);
        const float time_sec = static_cast<float>(now) * 0.001f;
        const bool is_active = is_vehicle ? GameManager_PlayFlic : (sel.IsPowered() || is_turret);
        const float gen_pulse = is_active ? (1.0f + std::sin(time_sec * 2.4f)) : 0.0f;
        float emissive_scale = 1.0f;
        if (ut == POWGEN || ut == POWERSTN || ut == MININGST) {
            emissive_scale = gen_pulse;
        } else if (ut == RESEARCH) {
            emissive_scale = is_active ? 1.5f : 0.0f;
        }

        if (use_preview_shadow) {
            SDL_GPUDepthStencilTargetInfo sdt{};
            sdt.texture = g_shadow_tex;
            sdt.clear_depth = 1.0f;
            sdt.load_op = SDL_GPU_LOADOP_CLEAR;
            sdt.store_op = SDL_GPU_STOREOP_STORE;
            sdt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            sdt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
            if (SDL_GPURenderPass* spass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &sdt)) {
                SDL_BindGPUGraphicsPipeline(spass, g_shadow_pipeline);
                if (g_preview_platform_ready) {
                    const float neutral_rgb[3] = {0.5f, 0.5f, 0.5f};
                    DrawSingleModel(cmd, spass, vp, light_vp, cam_pos, g_preview_platform, cfg.plat_x, cfg.plat_y,
                                    cfg.plat_z, 0.0f, plat_scale, plat_scale, neutral_rgb, 0.0f, true, time_sec,
                                    false, false, 0.0f, 1.0f, false, false, false, false, preview_light_dir);
                }
                DrawSingleModel(cmd, spass, vp, light_vp, cam_pos, model, cfg.plat_x, cfg.plat_y + plat_h * 0.96f,
                                cfg.plat_z, s_preview_yaw, scale, scale, team_rgb, 0.15f, true, time_sec, is_active,
                                false, 0.0f, emissive_scale, false, ut == RADAR, ut == AWAC, false, preview_light_dir);
                SDL_EndGPURenderPass(spass);
            }
        }

        SDL_GPUColorTargetInfo ct{};
        ct.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 0.0f};
        ct.load_op = SDL_GPU_LOADOP_CLEAR;
        if (g_preview_msaa_tex) {
            ct.texture = g_preview_msaa_tex;
            ct.resolve_texture = g_preview_gpu_tex;
            ct.store_op = SDL_GPU_STOREOP_RESOLVE;
        } else {
            ct.texture = g_preview_gpu_tex;
            ct.store_op = SDL_GPU_STOREOP_STORE;
        }
        SDL_GPUDepthStencilTargetInfo dt_info{};
        dt_info.texture = g_preview_depth_tex;
        dt_info.clear_depth = 1.0f;
        dt_info.load_op = SDL_GPU_LOADOP_CLEAR;
        dt_info.store_op = SDL_GPU_STOREOP_DONT_CARE;
        dt_info.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        dt_info.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

        if (SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &ct, 1, &dt_info)) {
            const float* ldir = is_vehicle ? preview_light_dir : nullptr;
            auto draw_preview_pass = [&](bool transparent, bool normal_only = false) {
                if (is_vehicle && g_preview_platform_ready) {
                    const float neutral_rgb[3] = {0.5f, 0.5f, 0.5f};
                    DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, g_preview_platform, cfg.plat_x, cfg.plat_y,
                                    cfg.plat_z, 0.0f, plat_scale, plat_scale, neutral_rgb, 0.0f, false, time_sec,
                                    false, false, 0.0f, 1.0f, transparent, false, false, false, ldir, normal_only);
                }
                const float model_wx = is_vehicle ? cfg.plat_x : 0.0f;
                const float model_wy = is_vehicle ? (cfg.plat_y + plat_h * 0.96f) : 0.0f;
                const float model_wz = is_vehicle ? cfg.plat_z : 0.0f;
                DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, model, model_wx, model_wy, model_wz,
                                s_preview_yaw, scale, scale, team_rgb, 0.15f, false, time_sec, is_active,
                                false, 0.0f, emissive_scale, transparent, ut == RADAR, ut == AWAC, !is_vehicle, ldir,
                                normal_only);
                if (ut == CNCT_4W && g_connector_arm_ready) {
                    const float arm_scale = (0.24f * 0.65f) / std::max(0.01f, g_connector_arm.footprint_size);
                    const float arm_h = (g_connector_arm.max_y - g_connector_arm.min_y) * arm_scale;
                    const float arm_y = std::max(0.0f, model_h * 0.80f - arm_h * 0.5f);
                    const float dist = 0.14f;
                    const float cos_y = std::cos(s_preview_yaw);
                    const float sin_y = std::sin(s_preview_yaw);
                    struct PreviewArmDir {
                        float dx;
                        float dz;
                        float yaw;
                    };
                    static constexpr PreviewArmDir kDirs[4] = {
                        {0.0f, -1.0f, 1.5707963f},
                        {1.0f, 0.0f, 0.0f},
                        {0.0f, 1.0f, -1.5707963f},
                        {-1.0f, 0.0f, 3.14159265f},
                    };
                    for (const auto& d : kDirs) {
                        const float rx = d.dx * cos_y + d.dz * sin_y;
                        const float rz = -d.dx * sin_y + d.dz * cos_y;
                        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, g_connector_arm, rx * dist, arm_y, rz * dist,
                                        d.yaw + s_preview_yaw, arm_scale, arm_scale, team_rgb, 0.15f, false, time_sec,
                                        is_active, false, 0.0f, 1.0f, transparent, false, false, false, nullptr,
                                        normal_only);
                    }
                }
                if (ut == POWERSTN) {
                    auto gen_it = g_unit_models.find(static_cast<int32_t>(POWGEN));
                    if (gen_it != g_unit_models.end()) {
                        const LoadedModel& gm = gen_it->second;
                        const float gs = (0.78f / 1.85f) * (1.30f / std::max(0.01f, gm.footprint_size));
                        const float gy = model_h * 0.13f;
                        const float off = 0.56f * (1.30f / 1.85f);
                        const float cos_y = std::cos(s_preview_yaw);
                        const float sin_y = std::sin(s_preview_yaw);
                        const float pts[4][2] = {{0.0f, -off}, {off, 0.0f}, {0.0f, off}, {-off, 0.0f}};
                        int order[4] = {0, 1, 2, 3};
                        float rx_arr[4], rz_arr[4];
                        for (int c = 0; c < 4; ++c) {
                            rx_arr[c] = pts[c][0] * cos_y + pts[c][1] * sin_y;
                            rz_arr[c] = -pts[c][0] * sin_y + pts[c][1] * cos_y;
                        }
                        if (transparent && !normal_only) {
                            std::sort(order, order + 4, [&](int a, int b) { return rz_arr[a] < rz_arr[b]; });
                        }
                        for (int i = 0; i < 4; ++i) {
                            const int c = order[i];
                            DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, gm, rx_arr[c], gy, rz_arr[c],
                                            s_preview_yaw, gs, gs, team_rgb, 0.15f, false, time_sec, is_active, false,
                                            0.0f, gen_pulse, transparent, false, false, true, nullptr, normal_only);
                        }
                    }
                }
            };

            SDL_BindGPUGraphicsPipeline(pass, g_preview_model_pipeline);
            draw_preview_pass(false, false);
            SDL_BindGPUGraphicsPipeline(pass, g_preview_model_blend_pipeline);
            draw_preview_pass(true, false);
            SDL_EndGPURenderPass(pass);

            // 1x Normal+Depth SSAO passes composited multiplicatively onto g_preview_gpu_tex
            Mat4 inv_vp{};
            if (g_ssao_normal_pipeline && g_ssao_pipeline && g_ssao_composite_pipeline && g_preview_normal_tex &&
                g_preview_ssao_depth_tex && g_preview_ssao_tex && g_shadow_sampler && g_linear_clamp_sampler &&
                Mat4Invert(vp, inv_vp)) {
                SDL_GPUColorTargetInfo nct{};
                nct.texture = g_preview_normal_tex;
                nct.clear_color = SDL_FColor{0.5f, 0.5f, 1.0f, 0.0f};
                nct.load_op = SDL_GPU_LOADOP_CLEAR;
                nct.store_op = SDL_GPU_STOREOP_STORE;
                SDL_GPUDepthStencilTargetInfo ndt{};
                ndt.texture = g_preview_ssao_depth_tex;
                ndt.clear_depth = 1.0f;
                ndt.load_op = SDL_GPU_LOADOP_CLEAR;
                ndt.store_op = SDL_GPU_STOREOP_STORE;
                ndt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
                ndt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
                if (SDL_GPURenderPass* npass = SDL_BeginGPURenderPass(cmd, &nct, 1, &ndt)) {
                    SDL_BindGPUGraphicsPipeline(npass, g_ssao_normal_pipeline);
                    if (is_vehicle && g_preview_platform_ready) {
                        const float neutral_rgb[3] = {0.5f, 0.5f, 0.5f};
                        DrawSingleModel(cmd, npass, vp, light_vp, cam_pos, g_preview_platform, cfg.plat_x, cfg.plat_y,
                                        cfg.plat_z, 0.0f, plat_scale, plat_scale, neutral_rgb, 0.0f, false, time_sec,
                                        false, false, 0.0f, 1.0f, false, false, false, false, ldir, true);
                    }
                    const float model_wx = is_vehicle ? cfg.plat_x : 0.0f;
                    const float model_wy = is_vehicle ? (cfg.plat_y + plat_h * 0.96f) : 0.0f;
                    const float model_wz = is_vehicle ? cfg.plat_z : 0.0f;
                    DrawSingleModel(cmd, npass, vp, light_vp, cam_pos, model, model_wx, model_wy, model_wz,
                                    s_preview_yaw, scale, scale, team_rgb, 0.15f, false, time_sec, is_active,
                                    false, 0.0f, emissive_scale, false, ut == RADAR, ut == AWAC, !is_vehicle, ldir,
                                    true);
                    if (ut == CNCT_4W && g_connector_arm_ready) {
                        const float arm_scale = (0.24f * 0.65f) / std::max(0.01f, g_connector_arm.footprint_size);
                        const float arm_h = (g_connector_arm.max_y - g_connector_arm.min_y) * arm_scale;
                        const float arm_y = std::max(0.0f, model_h * 0.80f - arm_h * 0.5f);
                        const float dist = 0.14f;
                        const float cos_y = std::cos(s_preview_yaw);
                        const float sin_y = std::sin(s_preview_yaw);
                        const float dirs[4][3] = {{0.0f, -1.0f, 1.5707963f}, {1.0f, 0.0f, 0.0f},
                                                  {0.0f, 1.0f, -1.5707963f}, {-1.0f, 0.0f, 3.14159265f}};
                        for (int k = 0; k < 4; ++k) {
                            const float rx = dirs[k][0] * cos_y + dirs[k][1] * sin_y;
                            const float rz = -dirs[k][0] * sin_y + dirs[k][1] * cos_y;
                            DrawSingleModel(cmd, npass, vp, light_vp, cam_pos, g_connector_arm, rx * dist, arm_y,
                                            rz * dist, dirs[k][2] + s_preview_yaw, arm_scale, arm_scale, team_rgb,
                                            0.15f, false, time_sec, is_active, false, 0.0f, 1.0f, false, false, false,
                                            false, nullptr, true);
                        }
                    }
                    if (ut == POWERSTN) {
                        auto gen_it = g_unit_models.find(static_cast<int32_t>(POWGEN));
                        if (gen_it != g_unit_models.end()) {
                            const LoadedModel& gm = gen_it->second;
                            const float gs = (0.78f / 1.85f) * (1.30f / std::max(0.01f, gm.footprint_size));
                            const float gy = model_h * 0.13f;
                            const float off = 0.56f * (1.30f / 1.85f);
                            const float cos_y = std::cos(s_preview_yaw);
                            const float sin_y = std::sin(s_preview_yaw);
                            const float pts[4][2] = {{0.0f, -off}, {off, 0.0f}, {0.0f, off}, {-off, 0.0f}};
                            for (int c = 0; c < 4; ++c) {
                                const float rx = pts[c][0] * cos_y + pts[c][1] * sin_y;
                                const float rz = -pts[c][0] * sin_y + pts[c][1] * cos_y;
                                DrawSingleModel(cmd, npass, vp, light_vp, cam_pos, gm, rx, gy, rz, s_preview_yaw, gs,
                                                gs, team_rgb, 0.15f, false, time_sec, is_active, false, 0.0f,
                                                gen_pulse, false, false, false, true, nullptr, true);
                            }
                        }
                    }
                    SDL_EndGPURenderPass(npass);
                }

                SDL_GPUColorTargetInfo sct{};
                sct.texture = g_preview_ssao_tex;
                sct.clear_color = SDL_FColor{1.0f, 1.0f, 1.0f, 1.0f};
                sct.load_op = SDL_GPU_LOADOP_CLEAR;
                sct.store_op = SDL_GPU_STOREOP_STORE;
                if (SDL_GPURenderPass* sp = SDL_BeginGPURenderPass(cmd, &sct, 1, nullptr)) {
                    SDL_BindGPUGraphicsPipeline(sp, g_ssao_pipeline);
                    SDL_GPUTextureSamplerBinding sb[2] = {
                        {g_preview_ssao_depth_tex, g_shadow_sampler},
                        {g_preview_normal_tex, g_shadow_sampler},
                    };
                    SDL_BindGPUFragmentSamplers(sp, 0, sb, 2);
                    struct {
                        Mat4 inv_vp;
                        Mat4 vp;
                        float params[4];
                    } su{inv_vp, vp, {0.28f, 0.0025f, 1.45f, 0.0f}};
                    SDL_PushGPUFragmentUniformData(cmd, 0, &su, sizeof(su));
                    SDL_DrawGPUPrimitives(sp, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(sp);
                }

                SDL_GPUColorTargetInfo cct{};
                cct.texture = g_preview_gpu_tex;
                cct.load_op = SDL_GPU_LOADOP_LOAD;
                cct.store_op = SDL_GPU_STOREOP_STORE;
                if (SDL_GPURenderPass* cp = SDL_BeginGPURenderPass(cmd, &cct, 1, nullptr)) {
                    SDL_BindGPUGraphicsPipeline(cp, g_ssao_composite_pipeline);
                    SDL_GPUTextureSamplerBinding cb[2] = {
                        {g_preview_ssao_tex, g_linear_clamp_sampler},
                        {g_preview_normal_tex, g_shadow_sampler},
                    };
                    SDL_BindGPUFragmentSamplers(cp, 0, cb, 2);
                    const float cu[4] = {1.0f / static_cast<float>(view_w), 1.0f / static_cast<float>(view_h),
                                         0.32f, 0.0f};
                    SDL_PushGPUFragmentUniformData(cmd, 0, cu, sizeof(cu));
                    SDL_DrawGPUPrimitives(cp, 3, 1, 0, 0);
                    SDL_EndGPURenderPass(cp);
                }
            }
        }
        SDL_SubmitGPUCommandBuffer(cmd);
    }

    const SDL_Rect clip = {ulx, uly, w, h};
    const SDL_FRect dst = {static_cast<float>(ulx), static_cast<float>(uly), static_cast<float>(w),
                           static_cast<float>(h)};
    const SDL_FRect view_dst = {static_cast<float>(ulx), static_cast<float>(uly + hdr_h), static_cast<float>(view_w),
                                static_cast<float>(view_h)};
    SDL_SetRenderClipRect(renderer, &clip);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderFillRect(renderer, &dst);

    if (is_vehicle) {
        if (!g_preview_bg_tex && g_preview_bg_ready && g_preview_bg_cpu.w > 0 && g_preview_bg_cpu.h > 0) {
            g_preview_bg_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                                 g_preview_bg_cpu.w, g_preview_bg_cpu.h);
            if (g_preview_bg_tex) {
                SDL_UpdateTexture(g_preview_bg_tex, nullptr, g_preview_bg_cpu.rgba.data(), g_preview_bg_cpu.w * 4);
                SDL_SetTextureScaleMode(g_preview_bg_tex, SDL_SCALEMODE_LINEAR);
            }
        }
        if (g_preview_bg_tex) {
            const float bg_w = static_cast<float>(g_preview_bg_cpu.w);
            const float bg_h = static_cast<float>(g_preview_bg_cpu.h);
            const float view_aspect = static_cast<float>(view_w) / static_cast<float>(view_h);
            float base_w = bg_w;
            float base_h = bg_w / view_aspect;
            if (base_h > bg_h) {
                base_h = bg_h;
                base_w = bg_h * view_aspect;
            }
            const float bg_scale = std::clamp(cfg.bg_scale, 1.0f, 4.0f);
            const float src_w = base_w / bg_scale;
            const float src_h = base_h / bg_scale;
            const float max_x = std::max(0.0f, bg_w - src_w);
            const float max_y = std::max(0.0f, bg_h - src_h);
            const float src_x = std::clamp(cfg.bg_pan_x, 0.0f, 1.0f) * max_x;
            const float src_y = std::clamp(cfg.bg_pan_y, 0.0f, 1.0f) * max_y;
            const SDL_FRect bg_src = {src_x, src_y, src_w, src_h};
            SDL_RenderTexture(renderer, g_preview_bg_tex, &bg_src, &view_dst);
        }
    } else {
        auto project_prev = [&](float wx, float wy, float wz, float& sx, float& sy) -> bool {
            const float* m = vp.m;
            const float cx = m[0] * wx + m[4] * wy + m[8] * wz + m[12];
            const float cy = m[1] * wx + m[5] * wy + m[9] * wz + m[13];
            const float cw = m[3] * wx + m[7] * wy + m[11] * wz + m[15];
            if (cw <= 0.05f) {
                return false;
            }
            sx = static_cast<float>(ulx) + ((cx / cw) * 0.5f + 0.5f) * static_cast<float>(w);
            sy = static_cast<float>(uly) + (0.5f - (cy / cw) * 0.5f) * static_cast<float>(h);
            return true;
        };

        SDL_SetRenderDrawColor(renderer, 46, 76, 175, 225);
        constexpr float kCos45 = 0.70710678f;
        const float grid_half = is_turret ? 2.4f : 3.2f;
        const int grid_steps = is_turret ? 10 : 22;
        for (int i = -grid_steps; i <= grid_steps; ++i) {
            const float u = static_cast<float>(i) * (grid_half / static_cast<float>(grid_steps));
            // Line along +v and line along +u, rotated 45 deg into a diamond grid
            auto draw_diag = [&](float u0, float v0, float u1, float v1) {
                const float x0 = (u0 - v0) * kCos45;
                const float z0 = (u0 + v0) * kCos45 - 0.35f;
                const float x1 = (u1 - v1) * kCos45;
                const float z1 = (u1 + v1) * kCos45 - 0.35f;
                float sx0, sy0, sx1, sy1;
                if (project_prev(x0, 0.0f, z0, sx0, sy0) && project_prev(x1, 0.0f, z1, sx1, sy1)) {
                    SDL_RenderLine(renderer, sx0, sy0, sx1, sy1);
                }
            };
            draw_diag(u, -grid_half, u, 1.8f);
            draw_diag(-grid_half, u, 1.8f, u);
        }
    }

    SDL_RenderTexture(renderer, g_preview_sdl_tex, nullptr, &view_dst);
    if (is_vehicle) {
        const SDL_FRect hdr_bar = {static_cast<float>(ulx), static_cast<float>(uly),
                                   static_cast<float>(w), static_cast<float>(h) * 0.22f};
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 135);
        SDL_RenderFillRect(renderer, &hdr_bar);
    }

    SDL_SetRenderClipRect(renderer, nullptr);
    return true;
}

namespace {
struct TunerParamDesc {
    const char* label;
    float PreviewLayoutConfig::* member;
    float min_v;
    float max_v;
    float step;
    const char* fmt;
};

constexpr TunerParamDesc kTunerParams[] = {
    {"BG Scale",   &PreviewLayoutConfig::bg_scale,   1.00f, 4.00f, 0.02f, "%.2f"},
    {"BG Pan X",   &PreviewLayoutConfig::bg_pan_x,   0.00f, 1.00f, 0.01f, "%.2f"},
    {"BG Pan Y",   &PreviewLayoutConfig::bg_pan_y,   0.00f, 1.00f, 0.01f, "%.2f"},
    {"Plat X",     &PreviewLayoutConfig::plat_x,    -1.50f, 1.50f, 0.02f, "%.2f"},
    {"Plat Y",     &PreviewLayoutConfig::plat_y,    -1.50f, 1.50f, 0.02f, "%.2f"},
    {"Plat Z",     &PreviewLayoutConfig::plat_z,    -2.00f, 2.00f, 0.02f, "%.2f"},
    {"Plat Scale", &PreviewLayoutConfig::plat_scale, 0.30f, 3.00f, 0.02f, "%.2f"},
    {"Plat Tilt",  &PreviewLayoutConfig::plat_tilt, -15.0f, 45.0f, 0.50f, "%.1f"},
};
constexpr int kNumTunerParams = static_cast<int>(sizeof(kTunerParams) / sizeof(kTunerParams[0]));

constexpr float kTunerX = 260.0f;
constexpr float kTunerY = 70.0f;
constexpr float kTunerW = 400.0f;
constexpr float kTunerHdrH = 28.0f;
constexpr float kTunerRowH = 38.0f;
constexpr float kTunerPad = 12.0f;
constexpr float kTunerBtnH = 26.0f;
constexpr float kTunerH = kTunerHdrH + 8.0f + kNumTunerParams * kTunerRowH + 54.0f;

bool SavePreviewLayout() {
    const std::filesystem::path p = GetPreviewLayoutPath();
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::trunc);
    if (!out.is_open()) {
        g_tuner_status = "Failed to save!";
        return false;
    }
    out << "bg_scale=" << g_preview_layout.bg_scale << "\n"
        << "bg_pan_x=" << g_preview_layout.bg_pan_x << "\n"
        << "bg_pan_y=" << g_preview_layout.bg_pan_y << "\n"
        << "plat_x=" << g_preview_layout.plat_x << "\n"
        << "plat_y=" << g_preview_layout.plat_y << "\n"
        << "plat_z=" << g_preview_layout.plat_z << "\n"
        << "plat_scale=" << g_preview_layout.plat_scale << "\n"
        << "plat_tilt=" << g_preview_layout.plat_tilt << "\n";
    SDL_Log("PreviewLayout saved: bg_scale=%.2f bg_pan_x=%.2f bg_pan_y=%.2f plat_x=%.2f plat_y=%.2f plat_z=%.2f plat_scale=%.2f plat_tilt=%.1f",
            g_preview_layout.bg_scale, g_preview_layout.bg_pan_x, g_preview_layout.bg_pan_y,
            g_preview_layout.plat_x, g_preview_layout.plat_y, g_preview_layout.plat_z,
            g_preview_layout.plat_scale, g_preview_layout.plat_tilt);
    g_tuner_status = "Saved to preview_layout.cfg";
    return true;
}

void GetRowGeometry(int row, SDL_FRect& minus_r, SDL_FRect& track_r, SDL_FRect& plus_r) {
    const float ry = kTunerY + kTunerHdrH + 8.0f + row * kTunerRowH + 16.0f;
    const float btn_w = 22.0f;
    const float btn_h = 16.0f;
    minus_r = {kTunerX + kTunerPad, ry, btn_w, btn_h};
    plus_r = {kTunerX + kTunerW - kTunerPad - btn_w, ry, btn_w, btn_h};
    const float tx = minus_r.x + btn_w + 8.0f;
    const float tw = plus_r.x - 8.0f - tx;
    track_r = {tx, ry + 4.0f, tw, 8.0f};
}

bool PointInRect(float x, float y, const SDL_FRect& r) {
    return x >= r.x && x <= (r.x + r.w) && y >= r.y && y <= (r.y + r.h);
}
} // namespace

void Renderer3D_TogglePreviewTuner() {
    LoadPreviewLayout();
    g_preview_tuner_open = !g_preview_tuner_open;
    g_tuner_drag_row = -1;
    g_tuner_status.clear();
}

void Renderer3D_SetPreviewTunerOpen(bool open) {
    if (open) {
        LoadPreviewLayout();
    }
    g_preview_tuner_open = open;
    g_tuner_drag_row = -1;
}

bool Renderer3D_IsPreviewTunerOpen() {
    return g_preview_tuner_open;
}

bool Renderer3D_HandlePreviewTunerMouse(uint32_t sdl_event_type, float win_x, float win_y, uint8_t button) {
    if (!g_preview_tuner_open) {
        return false;
    }
    float lx = win_x;
    float ly = win_y;
    if (g_renderer) {
        SDL_RenderCoordinatesFromWindow(g_renderer, win_x, win_y, &lx, &ly);
    }

    const SDL_FRect panel = {kTunerX, kTunerY, kTunerW, kTunerH};

    if (sdl_event_type == SDL_EVENT_MOUSE_BUTTON_UP && button == SDL_BUTTON_LEFT) {
        const bool was_dragging = (g_tuner_drag_row >= 0);
        g_tuner_drag_row = -1;
        return was_dragging || PointInRect(lx, ly, panel);
    }

    if (sdl_event_type == SDL_EVENT_MOUSE_MOTION) {
        if (g_tuner_drag_row >= 0 && g_tuner_drag_row < kNumTunerParams) {
            SDL_FRect minus_r, track_r, plus_r;
            GetRowGeometry(g_tuner_drag_row, minus_r, track_r, plus_r);
            const auto& p = kTunerParams[g_tuner_drag_row];
            const float t = std::clamp((lx - track_r.x) / std::max(1.0f, track_r.w), 0.0f, 1.0f);
            g_preview_layout.*(p.member) = p.min_v + t * (p.max_v - p.min_v);
            return true;
        }
        return false;
    }

    if (sdl_event_type == SDL_EVENT_MOUSE_BUTTON_DOWN && button == SDL_BUTTON_LEFT) {
        if (!PointInRect(lx, ly, panel)) {
            return false;
        }
        g_tuner_status.clear();
        for (int i = 0; i < kNumTunerParams; ++i) {
            SDL_FRect minus_r, track_r, plus_r;
            GetRowGeometry(i, minus_r, track_r, plus_r);
            const auto& p = kTunerParams[i];
            if (PointInRect(lx, ly, minus_r)) {
                g_preview_layout.*(p.member) = std::clamp(g_preview_layout.*(p.member) - p.step, p.min_v, p.max_v);
                return true;
            }
            if (PointInRect(lx, ly, plus_r)) {
                g_preview_layout.*(p.member) = std::clamp(g_preview_layout.*(p.member) + p.step, p.min_v, p.max_v);
                return true;
            }
            SDL_FRect hit_track = {track_r.x - 4.0f, track_r.y - 6.0f, track_r.w + 8.0f, track_r.h + 12.0f};
            if (PointInRect(lx, ly, hit_track)) {
                g_tuner_drag_row = i;
                const float t = std::clamp((lx - track_r.x) / std::max(1.0f, track_r.w), 0.0f, 1.0f);
                g_preview_layout.*(p.member) = p.min_v + t * (p.max_v - p.min_v);
                return true;
            }
        }
        const float by = kTunerY + kTunerH - kTunerBtnH - 22.0f;
        const float bw = (kTunerW - kTunerPad * 4.0f) / 3.0f;
        const SDL_FRect save_r = {kTunerX + kTunerPad, by, bw, kTunerBtnH};
        const SDL_FRect reset_r = {kTunerX + kTunerPad * 2.0f + bw, by, bw, kTunerBtnH};
        const SDL_FRect close_r = {kTunerX + kTunerPad * 3.0f + bw * 2.0f, by, bw, kTunerBtnH};
        if (PointInRect(lx, ly, save_r)) {
            SavePreviewLayout();
            return true;
        }
        if (PointInRect(lx, ly, reset_r)) {
            g_preview_layout = PreviewLayoutConfig{};
            g_tuner_status = "Reset to defaults";
            return true;
        }
        if (PointInRect(lx, ly, close_r)) {
            g_preview_tuner_open = false;
            return true;
        }
        return true;
    }

    return false;
}

void Renderer3D_DrawPreviewTuner(SDL_Renderer* renderer) {
    if (!g_preview_tuner_open || !renderer) {
        return;
    }
    LoadPreviewLayout();
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    const SDL_FRect panel = {kTunerX, kTunerY, kTunerW, kTunerH};
    SDL_SetRenderDrawColor(renderer, 18, 22, 28, 235);
    SDL_RenderFillRect(renderer, &panel);
    SDL_SetRenderDrawColor(renderer, 110, 130, 155, 255);
    SDL_RenderRect(renderer, &panel);

    const SDL_FRect hdr = {kTunerX, kTunerY, kTunerW, kTunerHdrH};
    SDL_SetRenderDrawColor(renderer, 34, 42, 54, 255);
    SDL_RenderFillRect(renderer, &hdr);
    SDL_SetRenderDrawColor(renderer, 220, 235, 255, 255);
    SDL_RenderDebugText(renderer, kTunerX + kTunerPad, kTunerY + 10.0f, "3D Vehicle Preview Layout Tuner (F11)");

    char val_buf[32];
    for (int i = 0; i < kNumTunerParams; ++i) {
        const auto& p = kTunerParams[i];
        const float val = g_preview_layout.*(p.member);
        const float label_y = kTunerY + kTunerHdrH + 8.0f + i * kTunerRowH + 2.0f;
        SDL_SetRenderDrawColor(renderer, 200, 210, 225, 255);
        SDL_RenderDebugText(renderer, kTunerX + kTunerPad, label_y, p.label);

        std::snprintf(val_buf, sizeof(val_buf), p.fmt, val);
        SDL_SetRenderDrawColor(renderer, 120, 230, 150, 255);
        SDL_RenderDebugText(renderer, kTunerX + kTunerW - kTunerPad - 56.0f, label_y, val_buf);

        SDL_FRect minus_r, track_r, plus_r;
        GetRowGeometry(i, minus_r, track_r, plus_r);

        SDL_SetRenderDrawColor(renderer, 50, 58, 70, 255);
        SDL_RenderFillRect(renderer, &minus_r);
        SDL_RenderFillRect(renderer, &plus_r);
        SDL_SetRenderDrawColor(renderer, 130, 145, 165, 255);
        SDL_RenderRect(renderer, &minus_r);
        SDL_RenderRect(renderer, &plus_r);
        SDL_SetRenderDrawColor(renderer, 240, 240, 240, 255);
        SDL_RenderDebugText(renderer, minus_r.x + 7.0f, minus_r.y + 4.0f, "-");
        SDL_RenderDebugText(renderer, plus_r.x + 7.0f, plus_r.y + 4.0f, "+");

        SDL_SetRenderDrawColor(renderer, 40, 46, 56, 255);
        SDL_RenderFillRect(renderer, &track_r);
        SDL_SetRenderDrawColor(renderer, 90, 105, 125, 255);
        SDL_RenderRect(renderer, &track_r);

        const float t = std::clamp((val - p.min_v) / std::max(1e-4f, p.max_v - p.min_v), 0.0f, 1.0f);
        const SDL_FRect fill_r = {track_r.x, track_r.y, track_r.w * t, track_r.h};
        SDL_SetRenderDrawColor(renderer, 65, 145, 220, 255);
        SDL_RenderFillRect(renderer, &fill_r);

        const SDL_FRect thumb_r = {track_r.x + track_r.w * t - 4.0f, track_r.y - 3.0f, 8.0f, track_r.h + 6.0f};
        SDL_SetRenderDrawColor(renderer, 225, 235, 245, 255);
        SDL_RenderFillRect(renderer, &thumb_r);
    }

    const float by = kTunerY + kTunerH - kTunerBtnH - 22.0f;
    const float bw = (kTunerW - kTunerPad * 4.0f) / 3.0f;
    const SDL_FRect btns[3] = {
        {kTunerX + kTunerPad, by, bw, kTunerBtnH},
        {kTunerX + kTunerPad * 2.0f + bw, by, bw, kTunerBtnH},
        {kTunerX + kTunerPad * 3.0f + bw * 2.0f, by, bw, kTunerBtnH},
    };
    const char* btn_labels[3] = {"Save", "Reset", "Close"};
    for (int b = 0; b < 3; ++b) {
        SDL_SetRenderDrawColor(renderer, b == 0 ? 40 : 52, b == 0 ? 95 : 60, b == 0 ? 60 : 74, 255);
        SDL_RenderFillRect(renderer, &btns[b]);
        SDL_SetRenderDrawColor(renderer, 140, 160, 185, 255);
        SDL_RenderRect(renderer, &btns[b]);
        SDL_SetRenderDrawColor(renderer, 240, 245, 255, 255);
        SDL_RenderDebugText(renderer, btns[b].x + 28.0f, btns[b].y + 9.0f, btn_labels[b]);
    }

    if (!g_tuner_status.empty()) {
        SDL_SetRenderDrawColor(renderer, 130, 235, 160, 255);
        SDL_RenderDebugText(renderer, kTunerX + kTunerPad, kTunerY + kTunerH - 16.0f, g_tuner_status.c_str());
    }
}
