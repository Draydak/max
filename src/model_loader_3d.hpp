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

#ifndef MODEL_LOADER_3D_HPP
#define MODEL_LOADER_3D_HPP

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ModelVertex {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    float tx, ty, tz, tw;
};

struct CpuTexture {
    std::vector<uint8_t> rgba;
    int w = 0;
    int h = 0;
};

struct CpuModelPrimitive {
    std::vector<ModelVertex> verts;
    std::vector<uint32_t> indices;
    int32_t base_color_tex_idx = -1;
    int32_t normal_tex_idx = -1;
    int32_t mr_tex_idx = -1;
    int32_t emissive_tex_idx = -1;
    float base_color_factor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallic_factor = 1.0f;
    float roughness_factor = 1.0f;
    float emissive_factor[3] = {0.0f, 0.0f, 0.0f};
    bool is_transparent = false;
    bool is_turret_part = false;
    float turret_pivot[3] = {0.0f, 0.0f, 0.0f};
    std::string node_name;
    float node_transform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct CpuLoadedModel {
    std::vector<CpuTexture> textures;
    std::vector<CpuModelPrimitive> primitives;
    float center_x = 0.0f;
    float min_y = 0.0f;
    float max_y = 1.0f;
    float center_z = 0.0f;
    float base_center_x = 0.0f;
    float base_center_z = 0.0f;
    float footprint_size = 1.0f;
};

struct ModelPrimitive {
    SDL_GPUBuffer* vb = nullptr;
    SDL_GPUBuffer* ib = nullptr;
    uint32_t index_count = 0;
    SDL_GPUTexture* base_color_tex = nullptr;
    SDL_GPUTexture* normal_tex = nullptr;
    SDL_GPUTexture* metallic_roughness_tex = nullptr;
    SDL_GPUTexture* emissive_tex = nullptr;
    float base_color_factor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallic_factor = 1.0f;
    float roughness_factor = 1.0f;
    float emissive_factor[3] = {0.0f, 0.0f, 0.0f};
    bool is_transparent = false;
    bool is_turret_part = false;
    float turret_pivot[3] = {0.0f, 0.0f, 0.0f};
    std::string node_name;
    float node_transform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct LoadedModel {
    std::vector<SDL_GPUTexture*> owned_textures;
    std::vector<ModelPrimitive> primitives;
    float center_x = 0.0f;
    float min_y = 0.0f;
    float max_y = 1.0f;
    float center_z = 0.0f;
    float base_center_x = 0.0f;
    float base_center_z = 0.0f;
    float footprint_size = 1.0f;
};

bool ModelLoader3D_DecodeGlb(const std::filesystem::path& path, CpuLoadedModel& out_cpu);
bool ModelLoader3D_DecodeImage(const std::filesystem::path& path, CpuTexture& out_tex, int max_dim = 512);
bool ModelLoader3D_UploadCpuModel(SDL_GPUDevice* device, const CpuLoadedModel& cpu, LoadedModel& out_model);
bool ModelLoader3D_LoadGlb(SDL_GPUDevice* device, const std::filesystem::path& path, LoadedModel& out_model);
bool ModelLoader3D_CreateBox(SDL_GPUDevice* device, LoadedModel& out_model);
void ModelLoader3D_Destroy(SDL_GPUDevice* device, LoadedModel& model);

#endif /* MODEL_LOADER_3D_HPP */
