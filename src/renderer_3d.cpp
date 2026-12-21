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
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "access.hpp"
#include "airpath.hpp"
#include "game_manager.hpp"
#include "gfx.hpp"
#include "groundpath.hpp"
#include "model_loader_3d.hpp"
#include "model_shaders_dxil.hpp"
#include "resource_manager.hpp"
#include "shadow_shaders_dxil.hpp"
#include "svga.h"
#include "terrain_shaders_dxil.hpp"
#include "unitinfo.hpp"
#include "units_manager.hpp"
#include "unitvalues.hpp"
#include "window_manager.hpp"
#include "world.hpp"

namespace {

struct TerrainVertex {
    float x, y, z;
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
};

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
    const float cam_x = target_x;
    const float cam_y = cam_dist * std::sin(kPitch);
    const float cam_z = target_z + cam_dist * std::cos(kPitch);

    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const Mat4 proj = Mat4Perspective(kFovY, aspect, 0.2f, 200.0f);
    const Mat4 view = Mat4LookAt(cam_x, cam_y, cam_z, target_x, 0.0f, target_z, 0.0f, 1.0f, 0.0f);
    return Mat4Mul(proj, view);
}

SDL_GPUDevice* g_device = nullptr;
SDL_Renderer* g_renderer = nullptr;
bool g_enabled = false;
int32_t g_debug_mode = 0;
std::string g_last_error;

SDL_GPUTexture* g_color_gpu_tex = nullptr;
SDL_GPUTexture* g_msaa_color_tex = nullptr;
SDL_GPUTexture* g_depth_gpu_tex = nullptr;
SDL_GPUTextureFormat g_depth_format = SDL_GPU_TEXTUREFORMAT_D24_UNORM;
SDL_GPUSampleCount g_sample_count = SDL_GPU_SAMPLECOUNT_1;
SDL_Texture* g_color_sdl_tex = nullptr;
int32_t g_tex_width = 0;
int32_t g_tex_height = 0;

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

constexpr Uint32 kShadowMapSize = 2048;
SDL_GPUTexture* g_shadow_tex = nullptr;
SDL_GPUSampler* g_shadow_sampler = nullptr;
SDL_GPUShader* g_shadow_vs = nullptr;
SDL_GPUShader* g_shadow_ps = nullptr;
SDL_GPUGraphicsPipeline* g_shadow_pipeline = nullptr;

const World* g_terrain_world = nullptr;
SDL_GPUTexture* g_terrain_tex = nullptr;
SDL_GPUBuffer* g_terrain_vb = nullptr;
SDL_GPUBuffer* g_terrain_ib = nullptr;

LoadedModel g_box_model;
bool g_box_ready = false;
LoadedModel g_pad_1x1;
bool g_pad_1x1_ready = false;
LoadedModel g_pad_2x2;
bool g_pad_2x2_ready = false;
LoadedModel g_base_block;
bool g_base_block_ready = false;
std::unordered_map<int32_t, LoadedModel> g_unit_models;
std::unordered_set<int32_t> g_logged_unmapped_types;
bool g_models_loaded = false;

struct PreloadState {
    std::thread thread;
    std::mutex mutex;
    bool started = false;
    bool done = false;
    bool has_pad_1x1 = false;
    CpuLoadedModel pad_1x1;
    bool has_pad_2x2 = false;
    CpuLoadedModel pad_2x2;
    bool has_base_block = false;
    CpuLoadedModel base_block;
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

        CpuLoadedModel p1, p2, bb;
        const bool ok1 = try_decode("buildings/pad_1x1.glb", p1);
        const bool ok2 = try_decode("buildings/pad_2x2.glb", p2);
        const bool okb = try_decode("buildings/BaseBlock.glb", bb);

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
            {SCOUT, "units/scout.glb"},
            {TANK, "units/Tank.glb"},
            {MISSLLCH, "units/MissileCrawler.glb"},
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
        g_preload.units = std::move(decoded_units);
        g_preload.done = true;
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
    g_preload.units.clear();
    g_preload.started = false;
    g_preload.done = false;
    g_preload.has_pad_1x1 = false;
    g_preload.has_pad_2x2 = false;
    g_preload.has_base_block = false;
}

void DestroyModelResources() {
    for (auto& [id, model] : g_unit_models) {
        ModelLoader3D_Destroy(g_device, model);
    }
    g_unit_models.clear();
    g_models_loaded = false;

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
    if (g_device && g_depth_gpu_tex) {
        SDL_ReleaseGPUTexture(g_device, g_depth_gpu_tex);
        g_depth_gpu_tex = nullptr;
    }
    if (g_device && g_msaa_color_tex) {
        SDL_ReleaseGPUTexture(g_device, g_msaa_color_tex);
        g_msaa_color_tex = nullptr;
    }
    if (g_device && g_color_gpu_tex) {
        SDL_ReleaseGPUTexture(g_device, g_color_gpu_tex);
        g_color_gpu_tex = nullptr;
    }
    g_tex_width = 0;
    g_tex_height = 0;
}

bool EnsureTargets(int32_t width, int32_t height) {
    if (!g_device || !g_renderer || width <= 0 || height <= 0) {
        return false;
    }
    if (g_color_sdl_tex && g_tex_width == width && g_tex_height == height) {
        return true;
    }

    DestroyTargets();

    if (SDL_GPUTextureSupportsSampleCount(g_device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_SAMPLECOUNT_4)) {
        g_sample_count = SDL_GPU_SAMPLECOUNT_4;
    } else if (SDL_GPUTextureSupportsSampleCount(g_device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                                 SDL_GPU_SAMPLECOUNT_2)) {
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

    if (g_sample_count != SDL_GPU_SAMPLECOUNT_1) {
        SDL_GPUTextureCreateInfo msaa_info = color_info;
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
    if (g_terrain_pipeline && g_model_pipeline && g_model_blend_pipeline && g_shadow_pipeline && g_terrain_sampler &&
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
    ps_info.num_samplers = 2;
    g_terrain_ps = SDL_CreateGPUShader(g_device, &ps_info);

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

    if (!g_terrain_vs || !g_terrain_ps || !g_model_vs || !g_model_ps || !g_shadow_vs || !g_shadow_ps) {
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
    color_desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    // Terrain pipeline
    {
        SDL_GPUVertexBufferDescription vb_desc{};
        vb_desc.slot = 0;
        vb_desc.pitch = sizeof(TerrainVertex);
        vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

        SDL_GPUVertexAttribute attrs[2]{};
        attrs[0].location = 0;
        attrs[0].buffer_slot = 0;
        attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
        attrs[0].offset = 0;

        attrs[1].location = 1;
        attrs[1].buffer_slot = 0;
        attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
        attrs[1].offset = sizeof(float) * 3;

        SDL_GPUGraphicsPipelineCreateInfo pipe_info{};
        pipe_info.vertex_shader = g_terrain_vs;
        pipe_info.fragment_shader = g_terrain_ps;
        pipe_info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        pipe_info.vertex_input_state.num_vertex_buffers = 1;
        pipe_info.vertex_input_state.vertex_attributes = attrs;
        pipe_info.vertex_input_state.num_vertex_attributes = 2;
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
        g_models_loaded = true;
        StartAsyncPreload();
        if (g_preload.thread.joinable()) {
            g_preload.thread.join();
        }

        std::lock_guard<std::mutex> lock(g_preload.mutex);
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
        for (auto& [unit_id, cpu] : g_preload.units) {
            LoadedModel model;
            if (ModelLoader3D_UploadCpuModel(g_device, cpu, model)) {
                g_unit_models.emplace(unit_id, std::move(model));
            }
        }
        g_preload.units.clear();
    }
}

bool EnsureTerrain(const World* world) {
    if (!world || !g_device) {
        return false;
    }
    if (g_terrain_world == world && g_terrain_tex && g_terrain_vb && g_terrain_ib) {
        return true;
    }

    DestroyTerrainResources();

    const Point map_size = world->GetMapSize();
    const uint16_t* tile_ids = world->GetTileIds();
    const uint8_t* tile_buf = world->GetTileBuffer();
    SDL_Palette* pal = Svga_GetPalette();
    if (map_size.x <= 0 || map_size.y <= 0 || !tile_ids || !tile_buf || !pal || !pal->colors) {
        return false;
    }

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
    const TerrainVertex verts[4] = {
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {mw, 0.0f, 0.0f, 1.0f, 0.0f},
        {mw, 0.0f, mh, 1.0f, 1.0f},
        {0.0f, 0.0f, mh, 0.0f, 1.0f},
    };
    const uint16_t indices[6] = {0, 1, 2, 0, 2, 3};

    SDL_GPUBufferCreateInfo vb_info{};
    vb_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    vb_info.size = sizeof(verts);
    g_terrain_vb = SDL_CreateGPUBuffer(g_device, &vb_info);

    SDL_GPUBufferCreateInfo ib_info{};
    ib_info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
    ib_info.size = sizeof(indices);
    g_terrain_ib = SDL_CreateGPUBuffer(g_device, &ib_info);

    if (!g_terrain_vb || !g_terrain_ib) {
        DestroyTerrainResources();
        return false;
    }

    const Uint32 total_upload = static_cast<Uint32>(tex_bytes + sizeof(verts) + sizeof(indices));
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

    std::memcpy(mapped, rgba.data(), tex_bytes);
    std::memcpy(mapped + tex_bytes, verts, sizeof(verts));
    std::memcpy(mapped + tex_bytes + sizeof(verts), indices, sizeof(indices));
    SDL_UnmapGPUTransferBuffer(g_device, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(g_device);
    if (!cmd) {
        SDL_ReleaseGPUTransferBuffer(g_device, tb);
        DestroyTerrainResources();
        return false;
    }

    SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd);
    if (copy_pass) {
        SDL_GPUTextureTransferInfo tti{tb, 0, 0, 0};
        SDL_GPUTextureRegion region{};
        region.texture = g_terrain_tex;
        region.w = static_cast<Uint32>(tex_w);
        region.h = static_cast<Uint32>(tex_h);
        region.d = 1;
        SDL_UploadToGPUTexture(copy_pass, &tti, &region, false);

        SDL_GPUTransferBufferLocation vb_src{tb, static_cast<Uint32>(tex_bytes)};
        SDL_GPUBufferRegion vb_dst{g_terrain_vb, 0, sizeof(verts)};
        SDL_UploadToGPUBuffer(copy_pass, &vb_src, &vb_dst, false);

        SDL_GPUTransferBufferLocation ib_src{tb, static_cast<Uint32>(tex_bytes + sizeof(verts))};
        SDL_GPUBufferRegion ib_dst{g_terrain_ib, 0, sizeof(indices)};
        SDL_UploadToGPUBuffer(copy_pass, &ib_src, &ib_dst, false);

        SDL_EndGPUCopyPass(copy_pass);
    }

    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(g_device, tb);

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
                     bool draw_transparent_pass, bool is_radar = false, bool is_awac = false) {
    const Mat4 recenter = Mat4Translate(-model.center_x, -model.min_y, -model.center_z);
    const Mat4 rot = Mat4RotateY(yaw);
    const Mat4 scl = Mat4Scale(sxz, sy, sxz);
    const Mat4 trn = Mat4Translate(wx, wy, wz);
    const Mat4 base_model_mat = Mat4Mul(trn, Mat4Mul(rot, Mat4Mul(scl, recenter)));

    for (const auto& prim : model.primitives) {
        if (!shadow_only && prim.is_transparent != draw_transparent_pass) {
            continue;
        }
        if (shadow_only && prim.is_transparent) {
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
            local_mat = Mat4Mul(node_mat, Mat4RotateY(time_sec * 1.4f));
        } else if (is_awac && prim.node_name == "Radar") {
            const float px = node_mat.m[12];
            const float py = node_mat.m[13];
            const float pz = node_mat.m[14];
            local_mat = Mat4Mul(Mat4Translate(px, py, pz),
                                Mat4Mul(Mat4RotateY(time_sec * 2.5f),
                                        Mat4Mul(Mat4Translate(-px, -py, -pz), node_mat)));
        } else if (is_turret && !StartsWithCaseInsensitive(prim.node_name, "Base")) {
            local_mat = Mat4Mul(Mat4RotateY(turret_yaw), node_mat);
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

        ModelPsUniforms ps_u{};
        std::memcpy(ps_u.base_color_factor, prim.base_color_factor, sizeof(ps_u.base_color_factor));
        ps_u.light_dir[0] = -0.45f;
        ps_u.light_dir[1] = 0.82f;
        ps_u.light_dir[2] = -0.35f;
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

void DrawUnitList(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* pass, const Mat4& vp, const Mat4& light_vp,
                  const float cam_pos[3], SmartList<UnitInfo>& list, bool is_air, bool shadow_only,
                  bool draw_transparent_pass) {
    const float time_sec = static_cast<float>(SDL_GetTicks()) * 0.001f;

    for (auto it = list.Begin(), it_end = list.End(); it != it_end; ++it) {
        const UnitInfo& unit = *it;
        if (!GameManager_AllVisible && !unit.IsVisibleToTeam(GameManager_PlayerTeam)) {
            continue;
        }
        const ResourceID unit_type = unit.GetUnitType();
        if (unit_type == LRGRUBLE || unit_type == SMLRUBLE) {
            continue;
        }

        const float wx = static_cast<float>(unit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const float wz = static_cast<float>(unit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
        const bool is_tape = (unit_type == LRGTAPE || unit_type == SMLTAPE);
        const bool is_building = (unit.flags & BUILDING) != 0;
        const bool is_stationary_unit = (unit.flags & STATIONARY) != 0;
        const bool is_turret = (unit_type == GUNTURRT || unit_type == ANTIAIR || unit_type == ARTYTRRT ||
                                unit_type == ANTIMSSL);
        const bool is_complete_model = (unit_type == RADAR || unit_type == BRIDGE);
        const float unit_yaw = -static_cast<float>(unit.angle) * (3.14159265f / 4.0f) +
                               ((!is_building && !is_tape) ? 3.14159265f : 0.0f);
        const int32_t turret_dir = (unit.turret_image_index - unit.turret_image_base) & 0x07;
        const float turret_yaw = -static_cast<float>(turret_dir) * (3.14159265f / 4.0f) + 3.14159265f;
        const UnitOrderType order = unit.GetOrder();
        const bool is_building_constructor = (unit_type == CONSTRCT && order == ORDER_BUILD);
        const bool is_2x2 = (unit_type == LRGTAPE || is_building_constructor) ||
                            (is_building && (unit.x - unit.grid_x * GFX_MAP_TILE_SIZE) >= 48);

        const bool is_active = (order != ORDER_POWER_OFF && order != ORDER_DISABLE && order != ORDER_BUILD);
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
            if (is_turret && g_base_block_ready) {
                pad = &g_base_block;
                pad_footprint = 0.92f;
            } else {
                pad = is_2x2 ? (g_pad_2x2_ready ? &g_pad_2x2 : nullptr)
                             : (g_pad_1x1_ready ? &g_pad_1x1 : nullptr);
            }
            if (pad) {
                const float pad_scale = pad_footprint / pad->footprint_size;
                const float pad_h = std::max(pad->max_y - pad->min_y, 0.01f);
                const float pad_sy = is_turret ? pad_scale : std::max(pad_scale, 0.06f / pad_h);
                DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, *pad, wx, 0.0f, wz, 0.0f, pad_scale, pad_sy,
                                team_rgb, 0.08f, shadow_only, time_sec, false, false, 0.0f, 1.0f,
                                draw_transparent_pass);
                base_y = pad_h * pad_sy;
            }
        }

        if (is_tape) {
            continue;
        }

        float target_footprint =
            (is_2x2 && !is_building_constructor) ? 1.85f : ((is_building || is_stationary_unit) ? 0.85f : 0.75f);
        if (unit_type == UNIT_START) {
            target_footprint *= 0.75f;
        }
        auto found = g_unit_models.find(static_cast<int32_t>(unit_type));
        const bool has_custom_model = (found != g_unit_models.end());
        if (!has_custom_model && !shadow_only &&
            g_logged_unmapped_types.insert(static_cast<int32_t>(unit_type)).second) {
            SDL_Log("Renderer3D: unmapped unit_type=0x%X (%s, is_2x2=%d)", static_cast<unsigned>(unit_type),
                    ResourceManager_GetUnit(unit_type).GetSingularName().data(), is_2x2 ? 1 : 0);
        }
        const LoadedModel* model = has_custom_model ? &found->second : (g_box_ready ? &g_box_model : nullptr);
        if (!model) {
            continue;
        }

        const float uniform_scale = target_footprint / model->footprint_size;
        const float sy = has_custom_model ? uniform_scale : (is_building ? 0.60f : 0.35f);
        const float sxz = has_custom_model ? uniform_scale : target_footprint;

        DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, *model, wx, base_y, wz,
                        is_turret ? 0.0f : unit_yaw, sxz, sy, team_rgb, has_custom_model ? 0.15f : 0.85f,
                        shadow_only, time_sec, is_active, is_turret, turret_yaw,
                        (unit_type == POWGEN || unit_type == POWERSTN) ? gen_pulse : 1.0f, draw_transparent_pass,
                        unit_type == RADAR, unit_type == AWAC);

        // Power Station: place 4 animated Power_Gen.glb units on its 4 corners
        if (unit_type == POWERSTN) {
            auto gen_it = g_unit_models.find(static_cast<int32_t>(POWGEN));
            if (gen_it != g_unit_models.end()) {
                const LoadedModel& gen_model = gen_it->second;
                const float gen_scale = 0.62f / gen_model.footprint_size;
                const float gen_y = base_y + (model->max_y - model->min_y) * uniform_scale * 0.25f;
                const float offset = 0.48f;
                const float corners[4][2] = {
                    {-offset, -offset},
                    {offset, -offset},
                    {offset, offset},
                    {-offset, offset},
                };
                for (int c = 0; c < 4; ++c) {
                    DrawSingleModel(cmd, pass, vp, light_vp, cam_pos, gen_model, wx + corners[c][0], gen_y,
                                    wz + corners[c][1], 0.0f, gen_scale, gen_scale, team_rgb, 0.15f, shadow_only,
                                    time_sec, is_active, false, 0.0f, gen_pulse, draw_transparent_pass);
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

void Renderer3D_Shutdown() {
    StopAsyncPreload();
    DestroyModelResources();
    DestroyTerrainResources();
    DestroyPipelineResources();
    DestroyTargets();
    g_enabled = false;
    g_device = nullptr;
    g_renderer = nullptr;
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
        cam_dist * std::sin(kPitch),
        target_z + cam_dist * std::cos(kPitch),
    };
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float shadow_extent = visible_h * std::max(aspect, 1.0f) * 0.9f;

    const Mat4 light_proj =
        Mat4Ortho(-shadow_extent, shadow_extent, -shadow_extent, shadow_extent, 1.0f, 120.0f);
    const Mat4 light_view = Mat4LookAt(target_x - 0.45f * 45.0f, 0.82f * 45.0f, target_z - 0.35f * 45.0f,
                                       target_x, 0.0f, target_z, 0.0f, 1.0f, 0.0f);
    const Mat4 light_vp = Mat4Mul(light_proj, light_view);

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
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, true, false);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, true, false);
                DrawUnitList(cmd, spass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, true, false);
            }
            SDL_EndGPURenderPass(spass);
        }
    }

    // Pass 2: Main color + depth (with MSAA resolve when available)
    SDL_GPUColorTargetInfo color_target{};
    color_target.clear_color = SDL_FColor{0.05f, 0.08f, 0.13f, 1.0f};
    color_target.load_op = SDL_GPU_LOADOP_CLEAR;
    if (g_msaa_color_tex && g_sample_count != SDL_GPU_SAMPLECOUNT_1) {
        color_target.texture = g_msaa_color_tex;
        color_target.resolve_texture = g_color_gpu_tex;
        color_target.store_op = SDL_GPU_STOREOP_RESOLVE;
    } else {
        color_target.texture = g_color_gpu_tex;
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
        if (has_terrain && g_terrain_pipeline && g_terrain_tex && g_terrain_vb && g_terrain_ib) {
            SDL_BindGPUGraphicsPipeline(pass, g_terrain_pipeline);
            TerrainVsUniforms tv_u{vp, light_vp};
            SDL_PushGPUVertexUniformData(cmd, 0, &tv_u, sizeof(tv_u));

            SDL_GPUBufferBinding vb_bind{g_terrain_vb, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vb_bind, 1);

            SDL_GPUBufferBinding ib_bind{g_terrain_ib, 0};
            SDL_BindGPUIndexBuffer(pass, &ib_bind, SDL_GPU_INDEXELEMENTSIZE_16BIT);

            SDL_GPUTextureSamplerBinding tex_binds[2] = {
                {g_terrain_tex, g_terrain_sampler},
                {g_shadow_tex, g_shadow_sampler},
            };
            SDL_BindGPUFragmentSamplers(pass, 0, tex_binds, 2);

            SDL_DrawGPUIndexedPrimitives(pass, 6, 1, 0, 0, 0);
        }

        if (g_model_pipeline && g_model_blend_pipeline && g_white_tex) {
            SDL_BindGPUGraphicsPipeline(pass, g_model_pipeline);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, false, false);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, false, false);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, false, false);

            SDL_BindGPUGraphicsPipeline(pass, g_model_blend_pipeline);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_StationaryUnits, false, false, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileLandSeaUnits, false, false, true);
            DrawUnitList(cmd, pass, vp, light_vp, cam_pos, UnitsManager_MobileAirUnits, true, false, true);
        }

        SDL_EndGPURenderPass(pass);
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

    auto draw_unit_list_2d = [&](SmartList<UnitInfo>& list, bool is_air) {
        for (auto it = list.Begin(), it_end = list.End(); it != it_end; ++it) {
            const UnitInfo& unit = *it;
            if (!GameManager_AllVisible && !unit.IsVisibleToTeam(GameManager_PlayerTeam)) {
                continue;
            }
            const bool is_selected = (&*GameManager_SelectedUnit == &unit);
            if (!GameManager_DisplayButtonHits && !is_selected) {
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
            const int32_t max_hits = base_vals->GetAttribute(ATTRIB_HITS);
            if (max_hits <= 0) {
                continue;
            }

            const float wx = static_cast<float>(unit.x) / static_cast<float>(GFX_MAP_TILE_SIZE);
            const float wz = static_cast<float>(unit.y) / static_cast<float>(GFX_MAP_TILE_SIZE);
            const float top_y = is_air ? 1.25f : 0.95f;
            float sx, sy;
            if (!project(wx, top_y, wz, sx, sy)) {
                continue;
            }

            const float bar_w = is_selected ? 36.0f : 26.0f;
            const float bar_h = 4.0f;
            const float bx = sx - bar_w * 0.5f;
            const float by = sy - 6.0f;

            const SDL_FRect bg = {bx - 1.0f, by - 1.0f, bar_w + 2.0f, bar_h + 2.0f};
            SDL_SetRenderDrawColor(renderer, 10, 12, 16, 210);
            SDL_RenderFillRect(renderer, &bg);

            const float ratio = std::clamp(static_cast<float>(unit.hits) / static_cast<float>(max_hits), 0.0f, 1.0f);
            const SDL_FRect fg = {bx, by, bar_w * ratio, bar_h};
            if (ratio > 0.5f) {
                SDL_SetRenderDrawColor(renderer, 60, 220, 90, 240);
            } else if (ratio > 0.25f) {
                SDL_SetRenderDrawColor(renderer, 235, 195, 50, 240);
            } else {
                SDL_SetRenderDrawColor(renderer, 235, 65, 65, 240);
            }
            SDL_RenderFillRect(renderer, &fg);
        }
    };

    draw_unit_list_2d(UnitsManager_StationaryUnits, false);
    draw_unit_list_2d(UnitsManager_MobileLandSeaUnits, false);
    draw_unit_list_2d(UnitsManager_MobileAirUnits, true);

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

    SDL_SetRenderClipRect(renderer, nullptr);
}
