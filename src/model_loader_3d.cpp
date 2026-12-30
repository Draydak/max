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

#include "model_loader_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

#define CGLTF_IMPLEMENTATION
#include "third_party/cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"

namespace {

void Mat4Multiply(const float* a, const float* b, float* out) {
    float tmp[16];
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a[k * 4 + row] * b[col * 4 + k];
            }
            tmp[col * 4 + row] = sum;
        }
    }
    std::memcpy(out, tmp, sizeof(tmp));
}

void TransformPoint(const float* m, float x, float y, float z, float& ox, float& oy, float& oz) {
    ox = m[0] * x + m[4] * y + m[8] * z + m[12];
    oy = m[1] * x + m[5] * y + m[9] * z + m[13];
    oz = m[2] * x + m[6] * y + m[10] * z + m[14];
}

void DownscaleHalf(CpuTexture& tex) {
    const int nw = std::max(1, tex.w / 2);
    const int nh = std::max(1, tex.h / 2);
    std::vector<uint8_t> out(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4u);
    for (int y = 0; y < nh; ++y) {
        const int sy0 = std::min(y * 2, tex.h - 1);
        const int sy1 = std::min(y * 2 + 1, tex.h - 1);
        for (int x = 0; x < nw; ++x) {
            const int sx0 = std::min(x * 2, tex.w - 1);
            const int sx1 = std::min(x * 2 + 1, tex.w - 1);
            const size_t i00 = (static_cast<size_t>(sy0) * tex.w + sx0) * 4u;
            const size_t i10 = (static_cast<size_t>(sy0) * tex.w + sx1) * 4u;
            const size_t i01 = (static_cast<size_t>(sy1) * tex.w + sx0) * 4u;
            const size_t i11 = (static_cast<size_t>(sy1) * tex.w + sx1) * 4u;
            const size_t dst = (static_cast<size_t>(y) * nw + x) * 4u;
            for (int c = 0; c < 4; ++c) {
                const uint32_t sum = tex.rgba[i00 + c] + tex.rgba[i10 + c] + tex.rgba[i01 + c] + tex.rgba[i11 + c];
                out[dst + c] = static_cast<uint8_t>((sum + 2u) >> 2);
            }
        }
    }
    tex.rgba = std::move(out);
    tex.w = nw;
    tex.h = nh;
}

int32_t GetOrDecodeTexture(const cgltf_texture_view& tv, std::unordered_map<const cgltf_image*, int32_t>& img_cache,
                             CpuLoadedModel& out_cpu) {
    if (!tv.texture || !tv.texture->image) {
        return -1;
    }
    const cgltf_image* img = tv.texture->image;
    auto it = img_cache.find(img);
    if (it != img_cache.end()) {
        return it->second;
    }

    int32_t idx = -1;
    if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
        const uint8_t* raw =
            static_cast<const uint8_t*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
        const int raw_len = static_cast<int>(img->buffer_view->size);
        int comp = 0;
        CpuTexture tex;
        if (uint8_t* pixels = stbi_load_from_memory(raw, raw_len, &tex.w, &tex.h, &comp, 4)) {
            const size_t bytes = static_cast<size_t>(tex.w) * static_cast<size_t>(tex.h) * 4u;
            tex.rgba.assign(pixels, pixels + bytes);
            stbi_image_free(pixels);

            constexpr int kMaxTextureDim = 512;
            while (tex.w > kMaxTextureDim || tex.h > kMaxTextureDim) {
                DownscaleHalf(tex);
            }

            idx = static_cast<int32_t>(out_cpu.textures.size());
            out_cpu.textures.push_back(std::move(tex));
        }
    }
    img_cache.emplace(img, idx);
    return idx;
}

void ProcessNodeCpu(const cgltf_node* node, const float* parent_mat,
                    std::unordered_map<const cgltf_image*, int32_t>& img_cache, CpuLoadedModel& out_cpu, float& min_x,
                    float& max_x, float& min_y, float& max_y, float& min_z, float& max_z, bool in_turret = false,
                    const float* turret_pivot_in = nullptr) {
    float local_mat[16];
    cgltf_node_transform_local(node, local_mat);
    float world_mat[16];
    Mat4Multiply(parent_mat, local_mat, world_mat);

    bool next_in_turret = in_turret;
    float next_turret_pivot[3] = {0.0f, 0.0f, 0.0f};
    if (turret_pivot_in) {
        std::memcpy(next_turret_pivot, turret_pivot_in, sizeof(next_turret_pivot));
    }
    if (!in_turret && node->name &&
        (SDL_strncasecmp(node->name, "Turret", 6) == 0)) {
        next_in_turret = true;
        next_turret_pivot[0] = world_mat[12];
        next_turret_pivot[1] = world_mat[13];
        next_turret_pivot[2] = world_mat[14];
    }

    if (node->mesh) {
        for (cgltf_size p = 0; p < node->mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node->mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) {
                continue;
            }

            const cgltf_accessor* pos_acc = nullptr;
            const cgltf_accessor* norm_acc = nullptr;
            const cgltf_accessor* uv_acc = nullptr;
            const cgltf_accessor* tan_acc = nullptr;

            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                if (prim.attributes[a].type == cgltf_attribute_type_position) {
                    pos_acc = prim.attributes[a].data;
                } else if (prim.attributes[a].type == cgltf_attribute_type_normal) {
                    norm_acc = prim.attributes[a].data;
                } else if (prim.attributes[a].type == cgltf_attribute_type_texcoord && prim.attributes[a].index == 0) {
                    uv_acc = prim.attributes[a].data;
                } else if (prim.attributes[a].type == cgltf_attribute_type_tangent) {
                    tan_acc = prim.attributes[a].data;
                }
            }

            if (!pos_acc || pos_acc->count == 0) {
                continue;
            }

            CpuModelPrimitive cpu_prim;
            if (node->name) {
                cpu_prim.node_name = node->name;
            }
            cpu_prim.is_turret_part = next_in_turret;
            std::memcpy(cpu_prim.turret_pivot, next_turret_pivot, sizeof(cpu_prim.turret_pivot));
            std::memcpy(cpu_prim.node_transform, world_mat, sizeof(cpu_prim.node_transform));

            cpu_prim.verts.resize(pos_acc->count);
            for (cgltf_size v = 0; v < pos_acc->count; ++v) {
                float p3[3] = {0, 0, 0};
                float n3[3] = {0, 1, 0};
                float t2[2] = {0, 0};
                cgltf_accessor_read_float(pos_acc, v, p3, 3);
                if (norm_acc) {
                    cgltf_accessor_read_float(norm_acc, v, n3, 3);
                }
                if (uv_acc) {
                    cgltf_accessor_read_float(uv_acc, v, t2, 2);
                }

                cpu_prim.verts[v].x = p3[0];
                cpu_prim.verts[v].y = p3[1];
                cpu_prim.verts[v].z = p3[2];
                const float nlen = std::sqrt(n3[0] * n3[0] + n3[1] * n3[1] + n3[2] * n3[2]);
                if (nlen > 1e-6f) {
                    cpu_prim.verts[v].nx = n3[0] / nlen;
                    cpu_prim.verts[v].ny = n3[1] / nlen;
                    cpu_prim.verts[v].nz = n3[2] / nlen;
                } else {
                    cpu_prim.verts[v].nx = 0.0f;
                    cpu_prim.verts[v].ny = 1.0f;
                    cpu_prim.verts[v].nz = 0.0f;
                }
                cpu_prim.verts[v].u = t2[0];
                cpu_prim.verts[v].v = t2[1];

                if (tan_acc) {
                    float t4[4] = {1, 0, 0, 1};
                    cgltf_accessor_read_float(tan_acc, v, t4, 4);
                    cpu_prim.verts[v].tx = t4[0];
                    cpu_prim.verts[v].ty = t4[1];
                    cpu_prim.verts[v].tz = t4[2];
                    cpu_prim.verts[v].tw = t4[3];
                } else {
                    cpu_prim.verts[v].tx = 0.0f;
                    cpu_prim.verts[v].ty = 0.0f;
                    cpu_prim.verts[v].tz = 0.0f;
                    cpu_prim.verts[v].tw = 1.0f;
                }

                float wx, wy, wz;
                TransformPoint(world_mat, p3[0], p3[1], p3[2], wx, wy, wz);
                min_x = std::min(min_x, wx);
                max_x = std::max(max_x, wx);
                min_y = std::min(min_y, wy);
                max_y = std::max(max_y, wy);
                min_z = std::min(min_z, wz);
                max_z = std::max(max_z, wz);
            }

            if (prim.indices) {
                cpu_prim.indices.resize(prim.indices->count);
                for (cgltf_size i = 0; i < prim.indices->count; ++i) {
                    cpu_prim.indices[i] = static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, i));
                }
            } else {
                cpu_prim.indices.resize(pos_acc->count);
                for (cgltf_size i = 0; i < pos_acc->count; ++i) {
                    cpu_prim.indices[i] = static_cast<uint32_t>(i);
                }
            }

            if (!tan_acc) {
                std::vector<float> tan_accum(pos_acc->count * 3, 0.0f);
                std::vector<float> bitan_accum(pos_acc->count * 3, 0.0f);
                for (size_t i = 0; i + 2 < cpu_prim.indices.size(); i += 3) {
                    const uint32_t i0 = cpu_prim.indices[i];
                    const uint32_t i1 = cpu_prim.indices[i + 1];
                    const uint32_t i2 = cpu_prim.indices[i + 2];
                    if (i0 >= cpu_prim.verts.size() || i1 >= cpu_prim.verts.size() || i2 >= cpu_prim.verts.size()) {
                        continue;
                    }
                    const auto& v0 = cpu_prim.verts[i0];
                    const auto& v1 = cpu_prim.verts[i1];
                    const auto& v2 = cpu_prim.verts[i2];

                    const float x1 = v1.x - v0.x, y1 = v1.y - v0.y, z1 = v1.z - v0.z;
                    const float x2 = v2.x - v0.x, y2 = v2.y - v0.y, z2 = v2.z - v0.z;
                    const float s1 = v1.u - v0.u, t1 = v1.v - v0.v;
                    const float s2 = v2.u - v0.u, t2 = v2.v - v0.v;
                    const float det = s1 * t2 - s2 * t1;
                    if (std::fabs(det) < 1e-10f) {
                        continue;
                    }
                    const float r = 1.0f / det;
                    const float tx = (t2 * x1 - t1 * x2) * r;
                    const float ty = (t2 * y1 - t1 * y2) * r;
                    const float tz = (t2 * z1 - t1 * z2) * r;
                    const float bx = (-s2 * x1 + s1 * x2) * r;
                    const float by = (-s2 * y1 + s1 * y2) * r;
                    const float bz = (-s2 * z1 + s1 * z2) * r;

                    for (uint32_t idx : {i0, i1, i2}) {
                        tan_accum[idx * 3 + 0] += tx;
                        tan_accum[idx * 3 + 1] += ty;
                        tan_accum[idx * 3 + 2] += tz;
                        bitan_accum[idx * 3 + 0] += bx;
                        bitan_accum[idx * 3 + 1] += by;
                        bitan_accum[idx * 3 + 2] += bz;
                    }
                }
                for (size_t v = 0; v < cpu_prim.verts.size(); ++v) {
                    auto& vert = cpu_prim.verts[v];
                    float tx = tan_accum[v * 3 + 0];
                    float ty = tan_accum[v * 3 + 1];
                    float tz = tan_accum[v * 3 + 2];
                    const float ndott = vert.nx * tx + vert.ny * ty + vert.nz * tz;
                    tx -= vert.nx * ndott;
                    ty -= vert.ny * ndott;
                    tz -= vert.nz * ndott;
                    const float len = std::sqrt(tx * tx + ty * ty + tz * tz);
                    if (len > 1e-6f) {
                        vert.tx = tx / len;
                        vert.ty = ty / len;
                        vert.tz = tz / len;
                        const float cx = vert.ny * vert.tz - vert.nz * vert.ty;
                        const float cy = vert.nz * vert.tx - vert.nx * vert.tz;
                        const float cz = vert.nx * vert.ty - vert.ny * vert.tx;
                        const float dot_b =
                            cx * bitan_accum[v * 3 + 0] + cy * bitan_accum[v * 3 + 1] + cz * bitan_accum[v * 3 + 2];
                        vert.tw = (dot_b < 0.0f) ? -1.0f : 1.0f;
                    } else {
                        vert.tx = 1.0f;
                        vert.ty = 0.0f;
                        vert.tz = 0.0f;
                        vert.tw = 1.0f;
                    }
                }
            }

            if (prim.material) {
                if (prim.material->has_pbr_metallic_roughness) {
                    const auto& pbr = prim.material->pbr_metallic_roughness;
                    std::memcpy(cpu_prim.base_color_factor, pbr.base_color_factor,
                                sizeof(cpu_prim.base_color_factor));
                    cpu_prim.metallic_factor = pbr.metallic_factor;
                    cpu_prim.roughness_factor = pbr.roughness_factor;
                    cpu_prim.base_color_tex_idx = GetOrDecodeTexture(pbr.base_color_texture, img_cache, out_cpu);
                    cpu_prim.mr_tex_idx = GetOrDecodeTexture(pbr.metallic_roughness_texture, img_cache, out_cpu);
                }
                cpu_prim.normal_tex_idx = GetOrDecodeTexture(prim.material->normal_texture, img_cache, out_cpu);
                std::memcpy(cpu_prim.emissive_factor, prim.material->emissive_factor, sizeof(cpu_prim.emissive_factor));
                cpu_prim.emissive_tex_idx = GetOrDecodeTexture(prim.material->emissive_texture, img_cache, out_cpu);
                if (cpu_prim.emissive_tex_idx >= 0 && cpu_prim.emissive_factor[0] == 0.0f &&
                    cpu_prim.emissive_factor[1] == 0.0f && cpu_prim.emissive_factor[2] == 0.0f) {
                    cpu_prim.emissive_factor[0] = 1.0f;
                    cpu_prim.emissive_factor[1] = 1.0f;
                    cpu_prim.emissive_factor[2] = 1.0f;
                }
                bool is_blend = (prim.material->alpha_mode == cgltf_alpha_mode_blend);
                if (is_blend && prim.material->name && std::strcmp(prim.material->name, "PowerGen") == 0) {
                    is_blend = (cpu_prim.node_name == "Dome");
                }
                cpu_prim.is_transparent = is_blend;
            }

            out_cpu.primitives.push_back(std::move(cpu_prim));
        }
    }

    for (cgltf_size c = 0; c < node->children_count; ++c) {
        ProcessNodeCpu(node->children[c], world_mat, img_cache, out_cpu, min_x, max_x, min_y, max_y, min_z, max_z,
                       next_in_turret, next_turret_pivot);
    }
}

}  // namespace

bool ModelLoader3D_DecodeGlb(const std::filesystem::path& path, CpuLoadedModel& out_cpu) {
    out_cpu = {};
    cgltf_options options{};
    cgltf_data* data = nullptr;
    const std::string path_str = path.string();
    if (cgltf_parse_file(&options, path_str.c_str(), &data) != cgltf_result_success) {
        SDL_Log("ModelLoader3D: failed to parse %s", path_str.c_str());
        return false;
    }

    if (cgltf_load_buffers(&options, data, path_str.c_str()) != cgltf_result_success) {
        SDL_Log("ModelLoader3D: failed to load buffers for %s", path_str.c_str());
        cgltf_free(data);
        return false;
    }

    float min_x = std::numeric_limits<float>::max();
    float max_x = std::numeric_limits<float>::lowest();
    float min_y = std::numeric_limits<float>::max();
    float max_y = std::numeric_limits<float>::lowest();
    float min_z = std::numeric_limits<float>::max();
    float max_z = std::numeric_limits<float>::lowest();

    std::unordered_map<const cgltf_image*, int32_t> img_cache;
    const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const cgltf_scene* scene = data->scene ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
    if (scene) {
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
            ProcessNodeCpu(scene->nodes[i], identity, img_cache, out_cpu, min_x, max_x, min_y, max_y, min_z, max_z);
        }
    }

    cgltf_free(data);

    if (out_cpu.primitives.empty()) {
        SDL_Log("ModelLoader3D: no renderable primitives in %s", path_str.c_str());
        return false;
    }

    out_cpu.center_x = 0.5f * (min_x + max_x);
    out_cpu.min_y = min_y;
    out_cpu.max_y = max_y;
    out_cpu.center_z = 0.5f * (min_z + max_z);
    out_cpu.base_center_x = out_cpu.center_x;
    out_cpu.base_center_z = out_cpu.center_z;
    {
        float bmin_x = std::numeric_limits<float>::max();
        float bmax_x = std::numeric_limits<float>::lowest();
        float bmin_z = std::numeric_limits<float>::max();
        float bmax_z = std::numeric_limits<float>::lowest();
        bool found_base = false;
        for (const auto& cp : out_cpu.primitives) {
            if (SDL_strncasecmp(cp.node_name.c_str(), "Base", 4) == 0 ||
                SDL_strncasecmp(cp.node_name.c_str(), "Chassis", 7) == 0) {
                for (const auto& v : cp.verts) {
                    const float wx = cp.node_transform[0] * v.x + cp.node_transform[4] * v.y +
                                     cp.node_transform[8] * v.z + cp.node_transform[12];
                    const float wz = cp.node_transform[2] * v.x + cp.node_transform[6] * v.y +
                                     cp.node_transform[10] * v.z + cp.node_transform[14];
                    bmin_x = std::min(bmin_x, wx);
                    bmax_x = std::max(bmax_x, wx);
                    bmin_z = std::min(bmin_z, wz);
                    bmax_z = std::max(bmax_z, wz);
                    found_base = true;
                }
            }
        }
        if (found_base) {
            out_cpu.base_center_x = 0.5f * (bmin_x + bmax_x);
            out_cpu.base_center_z = 0.5f * (bmin_z + bmax_z);
        }
    }
    out_cpu.footprint_size = std::max({max_x - min_x, max_z - min_z, 0.001f});

    SDL_Log("ModelLoader3D: decoded %s (%u primitives, %u unique textures, bounds=%.2fx%.2fx%.2f)",
            path_str.c_str(), static_cast<unsigned>(out_cpu.primitives.size()),
            static_cast<unsigned>(out_cpu.textures.size()), max_x - min_x, max_y - min_y, max_z - min_z);
    return true;
}

bool ModelLoader3D_UploadCpuModel(SDL_GPUDevice* device, const CpuLoadedModel& cpu, LoadedModel& out_model) {
    ModelLoader3D_Destroy(device, out_model);
    if (!device || cpu.primitives.empty()) {
        return false;
    }

    Uint32 total_upload_bytes = 0;
    for (const auto& tex : cpu.textures) {
        total_upload_bytes += static_cast<Uint32>(tex.rgba.size());
    }
    for (const auto& p : cpu.primitives) {
        total_upload_bytes += static_cast<Uint32>(p.verts.size() * sizeof(ModelVertex));
        total_upload_bytes += static_cast<Uint32>(p.indices.size() * sizeof(uint32_t));
    }

    if (total_upload_bytes == 0) {
        return false;
    }

    SDL_GPUTransferBufferCreateInfo tb_info{};
    tb_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tb_info.size = total_upload_bytes;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device, &tb_info);
    if (!tb) {
        SDL_Log("ModelLoader3D: SDL_CreateGPUTransferBuffer(%u bytes) failed: %s", total_upload_bytes,
                SDL_GetError());
        return false;
    }

    uint8_t* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device, tb, false));
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(device, tb);
        return false;
    }

    // Create GPU textures (once per unique image) and copy into transfer buffer
    out_model.owned_textures.resize(cpu.textures.size(), nullptr);
    std::vector<Uint32> tex_offsets(cpu.textures.size(), 0);
    Uint32 offset = 0;

    for (size_t i = 0; i < cpu.textures.size(); ++i) {
        const auto& ctex = cpu.textures[i];
        if (!ctex.rgba.empty() && ctex.w > 0 && ctex.h > 0) {
            const int max_dim = std::max(ctex.w, ctex.h);
            const Uint32 mip_levels = static_cast<Uint32>(std::floor(std::log2(static_cast<double>(max_dim)))) + 1u;
            SDL_GPUTextureCreateInfo tex_info{};
            tex_info.type = SDL_GPU_TEXTURETYPE_2D;
            tex_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            tex_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            tex_info.width = static_cast<Uint32>(ctex.w);
            tex_info.height = static_cast<Uint32>(ctex.h);
            tex_info.layer_count_or_depth = 1;
            tex_info.num_levels = mip_levels;
            tex_info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            out_model.owned_textures[i] = SDL_CreateGPUTexture(device, &tex_info);

            tex_offsets[i] = offset;
            std::memcpy(mapped + offset, ctex.rgba.data(), ctex.rgba.size());
            offset += static_cast<Uint32>(ctex.rgba.size());
        }
    }

    // Create vertex/index buffers and copy into transfer buffer
    struct PrimOffsets {
        Uint32 vb_off = 0;
        Uint32 vb_size = 0;
        Uint32 ib_off = 0;
        Uint32 ib_size = 0;
    };
    std::vector<PrimOffsets> prim_offs(cpu.primitives.size());
    out_model.primitives.resize(cpu.primitives.size());

    for (size_t i = 0; i < cpu.primitives.size(); ++i) {
        const auto& cp = cpu.primitives[i];
        auto& op = out_model.primitives[i];
        auto& po = prim_offs[i];

        po.vb_size = static_cast<Uint32>(cp.verts.size() * sizeof(ModelVertex));
        po.ib_size = static_cast<Uint32>(cp.indices.size() * sizeof(uint32_t));
        if (po.vb_size == 0 || po.ib_size == 0) {
            continue;
        }

        SDL_GPUBufferCreateInfo vb_info{};
        vb_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        vb_info.size = po.vb_size;
        op.vb = SDL_CreateGPUBuffer(device, &vb_info);

        SDL_GPUBufferCreateInfo ib_info{};
        ib_info.usage = SDL_GPU_BUFFERUSAGE_INDEX;
        ib_info.size = po.ib_size;
        op.ib = SDL_CreateGPUBuffer(device, &ib_info);

        po.vb_off = offset;
        std::memcpy(mapped + offset, cp.verts.data(), po.vb_size);
        offset += po.vb_size;

        po.ib_off = offset;
        std::memcpy(mapped + offset, cp.indices.data(), po.ib_size);
        offset += po.ib_size;

        op.index_count = static_cast<uint32_t>(cp.indices.size());
        auto lookup_tex = [&](int32_t idx) -> SDL_GPUTexture* {
            return (idx >= 0 && static_cast<size_t>(idx) < out_model.owned_textures.size())
                       ? out_model.owned_textures[idx]
                       : nullptr;
        };
        op.base_color_tex = lookup_tex(cp.base_color_tex_idx);
        op.normal_tex = lookup_tex(cp.normal_tex_idx);
        op.metallic_roughness_tex = lookup_tex(cp.mr_tex_idx);
        op.emissive_tex = lookup_tex(cp.emissive_tex_idx);
        std::memcpy(op.base_color_factor, cp.base_color_factor, sizeof(op.base_color_factor));
        op.metallic_factor = cp.metallic_factor;
        op.roughness_factor = cp.roughness_factor;
        std::memcpy(op.emissive_factor, cp.emissive_factor, sizeof(op.emissive_factor));
        op.is_transparent = cp.is_transparent;
        op.is_turret_part = cp.is_turret_part;
        std::memcpy(op.turret_pivot, cp.turret_pivot, sizeof(op.turret_pivot));
        op.node_name = cp.node_name;
        std::memcpy(op.node_transform, cp.node_transform, sizeof(op.node_transform));
    }

    SDL_UnmapGPUTransferBuffer(device, tb);

    // Upload everything for this model in ONE command buffer
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) {
        SDL_ReleaseGPUTransferBuffer(device, tb);
        ModelLoader3D_Destroy(device, out_model);
        return false;
    }

    if (SDL_GPUCopyPass* copy_pass = SDL_BeginGPUCopyPass(cmd)) {
        for (size_t i = 0; i < cpu.textures.size(); ++i) {
            if (!out_model.owned_textures[i]) continue;
            SDL_GPUTextureTransferInfo tti{};
            tti.transfer_buffer = tb;
            tti.offset = tex_offsets[i];
            SDL_GPUTextureRegion region{};
            region.texture = out_model.owned_textures[i];
            region.w = static_cast<Uint32>(cpu.textures[i].w);
            region.h = static_cast<Uint32>(cpu.textures[i].h);
            region.d = 1;
            SDL_UploadToGPUTexture(copy_pass, &tti, &region, false);
        }

        for (size_t i = 0; i < cpu.primitives.size(); ++i) {
            const auto& op = out_model.primitives[i];
            const auto& po = prim_offs[i];
            if (!op.vb || !op.ib) continue;

            SDL_GPUTransferBufferLocation vb_src{tb, po.vb_off};
            SDL_GPUBufferRegion vb_dst{op.vb, 0, po.vb_size};
            SDL_UploadToGPUBuffer(copy_pass, &vb_src, &vb_dst, false);

            SDL_GPUTransferBufferLocation ib_src{tb, po.ib_off};
            SDL_GPUBufferRegion ib_dst{op.ib, 0, po.ib_size};
            SDL_UploadToGPUBuffer(copy_pass, &ib_src, &ib_dst, false);
        }

        SDL_EndGPUCopyPass(copy_pass);
    }

    for (SDL_GPUTexture* tex : out_model.owned_textures) {
        if (tex) {
            SDL_GenerateMipmapsForGPUTexture(cmd, tex);
        }
    }

    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tb);

    out_model.center_x = cpu.center_x;
    out_model.min_y = cpu.min_y;
    out_model.max_y = cpu.max_y;
    out_model.center_z = cpu.center_z;
    out_model.base_center_x = cpu.base_center_x;
    out_model.base_center_z = cpu.base_center_z;
    out_model.footprint_size = cpu.footprint_size;
    return true;
}

bool ModelLoader3D_DecodeImage(const std::filesystem::path& path, CpuTexture& out_tex, int max_dim) {
    size_t data_size = 0;
    void* data = SDL_LoadFile(path.string().c_str(), &data_size);
    if (!data || data_size == 0) {
        if (data) {
            SDL_free(data);
        }
        return false;
    }
    int comp = 0;
    uint8_t* pixels = stbi_load_from_memory(static_cast<const stbi_uc*>(data), static_cast<int>(data_size),
                                            &out_tex.w, &out_tex.h, &comp, 4);
    SDL_free(data);
    if (!pixels) {
        return false;
    }
    out_tex.rgba.assign(pixels, pixels + static_cast<size_t>(out_tex.w) * static_cast<size_t>(out_tex.h) * 4u);
    stbi_image_free(pixels);
    while (max_dim > 0 && (out_tex.w > max_dim || out_tex.h > max_dim)) {
        DownscaleHalf(out_tex);
    }
    return true;
}

bool ModelLoader3D_LoadGlb(SDL_GPUDevice* device, const std::filesystem::path& path, LoadedModel& out_model) {
    CpuLoadedModel cpu;
    if (!ModelLoader3D_DecodeGlb(path, cpu)) {
        return false;
    }
    return ModelLoader3D_UploadCpuModel(device, cpu, out_model);
}

bool ModelLoader3D_CreateBox(SDL_GPUDevice* device, LoadedModel& out_model) {
    CpuLoadedModel cpu;
    CpuModelPrimitive prim;
    prim.metallic_factor = 0.1f;
    prim.roughness_factor = 0.7f;
    prim.verts = {
        {-0.5f, 1.0f, -0.5f, 0, 1, 0, 0, 0, 1, 0, 0, 1}, {0.5f, 1.0f, -0.5f, 0, 1, 0, 1, 0, 1, 0, 0, 1},
        {0.5f, 1.0f, 0.5f, 0, 1, 0, 1, 1, 1, 0, 0, 1},  {-0.5f, 1.0f, 0.5f, 0, 1, 0, 0, 1, 1, 0, 0, 1},
        {-0.5f, 0.0f, 0.5f, 0, 0, 1, 0, 1, 1, 0, 0, 1}, {0.5f, 0.0f, 0.5f, 0, 0, 1, 1, 1, 1, 0, 0, 1},
        {0.5f, 1.0f, 0.5f, 0, 0, 1, 1, 0, 1, 0, 0, 1},  {-0.5f, 1.0f, 0.5f, 0, 0, 1, 0, 0, 1, 0, 0, 1},
        {0.5f, 0.0f, -0.5f, 0, 0, -1, 0, 1, -1, 0, 0, 1}, {-0.5f, 0.0f, -0.5f, 0, 0, -1, 1, 1, -1, 0, 0, 1},
        {-0.5f, 1.0f, -0.5f, 0, 0, -1, 1, 0, -1, 0, 0, 1}, {0.5f, 1.0f, -0.5f, 0, 0, -1, 0, 0, -1, 0, 0, 1},
        {0.5f, 0.0f, 0.5f, 1, 0, 0, 0, 1, 0, 0, -1, 1},  {0.5f, 0.0f, -0.5f, 1, 0, 0, 1, 1, 0, 0, -1, 1},
        {0.5f, 1.0f, -0.5f, 1, 0, 0, 1, 0, 0, 0, -1, 1}, {0.5f, 1.0f, 0.5f, 1, 0, 0, 0, 0, 0, 0, -1, 1},
        {-0.5f, 0.0f, -0.5f, -1, 0, 0, 0, 1, 0, 0, 1, 1}, {-0.5f, 0.0f, 0.5f, -1, 0, 0, 1, 1, 0, 0, 1, 1},
        {-0.5f, 1.0f, 0.5f, -1, 0, 0, 1, 0, 0, 0, 1, 1}, {-0.5f, 1.0f, -0.5f, -1, 0, 0, 0, 0, 0, 0, 1, 1},
    };
    prim.indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11, 12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19};
    cpu.primitives.push_back(std::move(prim));
    return ModelLoader3D_UploadCpuModel(device, cpu, out_model);
}

void ModelLoader3D_Destroy(SDL_GPUDevice* device, LoadedModel& model) {
    if (device) {
        for (auto& prim : model.primitives) {
            if (prim.vb) SDL_ReleaseGPUBuffer(device, prim.vb);
            if (prim.ib) SDL_ReleaseGPUBuffer(device, prim.ib);
        }
        for (SDL_GPUTexture* tex : model.owned_textures) {
            if (tex) SDL_ReleaseGPUTexture(device, tex);
        }
    }
    model.primitives.clear();
    model.owned_textures.clear();
}
