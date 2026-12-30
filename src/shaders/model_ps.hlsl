Texture2D baseColorTex : register(t0, space2);
SamplerState baseColorSamp : register(s0, space2);
Texture2D<float> shadowTex : register(t1, space2);
SamplerState shadowSamp : register(s1, space2);
Texture2D normalTex : register(t2, space2);
SamplerState normalSamp : register(s2, space2);
Texture2D metallicRoughnessTex : register(t3, space2);
SamplerState metallicRoughnessSamp : register(s3, space2);
Texture2D emissiveTex : register(t4, space2);
SamplerState emissiveSamp : register(s4, space2);

cbuffer MaterialUniforms : register(b0, space3) {
    float4 base_color_factor;
    float4 light_dir;
    float4 team_tint;
    float4 pbr_factors;      // x = metallicFactor, y = roughnessFactor
    float4 emissive_factor;  // xyz = emissiveFactor
    float4 cam_pos;          // xyz = world camera position, w = debug mode
    float4 point_light_count;
    float4 pl_pos_rad[8];
    float4 pl_col_int[8];
};

struct PSInput {
    float4 pos       : SV_Position;
    float3 world_n   : TEXCOORD0;
    float2 uv        : TEXCOORD1;
    float4 light_pos : TEXCOORD2;
    float3 world_pos : TEXCOORD3;
    float4 world_t   : TEXCOORD4;
};

float3 PerturbNormal(float3 n, float4 t4, float2 uv, out float out_normal_len) {
    float3 map_n = normalTex.Sample(normalSamp, uv).xyz * 2.0f - 1.0f;
    out_normal_len = length(map_n);
    map_n.xy *= 0.65f;
    map_n.z = max(map_n.z, 0.35f);
    map_n = normalize(map_n);

    float3 t = t4.xyz - n * dot(n, t4.xyz);
    float tlen = length(t);
    if (tlen < 1e-6f) {
        return n;
    }
    t /= tlen;
    float3 b = cross(n, t) * t4.w;
    return normalize(t * map_n.x + b * map_n.y + n * map_n.z);
}

float SampleShadow(float4 light_pos, float ndotl) {
    float3 ndc = light_pos.xyz / light_pos.w;
    float2 suv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || ndc.z < 0.0f || ndc.z > 1.0f) {
        return 1.0f;
    }
    float bias = max(0.0025f, 0.006f * (1.0f - ndotl));
    float texel = 1.0f / 2048.0f;
    float sum = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            float d = shadowTex.SampleLevel(shadowSamp, suv + float2(x, y) * texel, 0);
            sum += (ndc.z - bias <= d) ? 1.0f : 0.0f;
        }
    }
    return sum / 9.0f;
}

float4 main(PSInput input) : SV_Target {
    float4 texel = baseColorTex.Sample(baseColorSamp, input.uv) * base_color_factor;
    float3 albedo = lerp(texel.rgb, texel.rgb * team_tint.rgb, team_tint.a);

    float3 geom_n = normalize(input.world_n);
    float normal_len = 1.0f;
    float3 n = PerturbNormal(geom_n, input.world_t, input.uv, normal_len);

    float4 mr = metallicRoughnessTex.Sample(metallicRoughnessSamp, input.uv);
    float toksvig_roughness = (1.0f - saturate(normal_len)) * 0.65f;
    float roughness = clamp(mr.g * pbr_factors.y + toksvig_roughness, 0.25f, 1.0f);
    float metallic = saturate(mr.b * pbr_factors.x);
    float3 l = normalize(light_dir.xyz);
    float3 v = normalize(cam_pos.xyz - input.world_pos);
    float3 h = normalize(l + v);

    float ndotl = saturate(dot(n, l));
    float ndotv = max(dot(n, v), 1e-4f);
    float ndoth = saturate(dot(n, h));
    float vdoth = saturate(dot(v, h));

    float shadow = SampleShadow(input.light_pos, ndotl);

    // Cook-Torrance GGX
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0f) + 1.0f;
    float D = a2 / (3.14159265f * denom * denom + 1e-6f);

    float k = (roughness + 1.0f);
    k = (k * k) / 8.0f;
    float Gv = ndotv / (ndotv * (1.0f - k) + k);
    float Gl = ndotl / (ndotl * (1.0f - k) + k);
    float G = Gv * Gl;

    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 F = F0 + (1.0f - F0) * pow(max(1.0f - vdoth, 1e-4f), 5.0f);

    float3 spec = min((D * G * F) / (4.0f * ndotv * ndotl + 1e-4f), float3(1.5f, 1.5f, 1.5f));
    float3 kD = (1.0f - F) * (1.0f - metallic);

    float3 sun_radiance = float3(2.1f, 2.04f, 1.90f) * ndotl * shadow;
    float3 direct = (kD * albedo / 3.14159265f + spec) * sun_radiance;

    // Soft opposite fill light so shadowed metallic faces stay readable
    float3 fill_dir = normalize(float3(0.55f, 0.45f, 0.50f));
    float fill_ndotl = saturate(dot(n, fill_dir));
    float3 fill = kD * albedo * (fill_ndotl * 0.35f);

    // Hemisphere ambient + 3-band Sky / Horizon / Ground IBL reflection
    float3 r = reflect(-v, n);
    float horizon_sharpness = lerp(6.0f, 1.4f, roughness);
    float up_factor = saturate(r.y * horizon_sharpness);
    float down_factor = saturate(-r.y * horizon_sharpness);
    float3 sky_zenith = float3(0.36f, 0.54f, 0.80f);
    float3 sky_horizon = float3(0.76f, 0.81f, 0.88f);
    float3 ground_col = float3(0.20f, 0.21f, 0.24f);
    float3 env_color = sky_horizon;
    env_color = lerp(env_color, sky_zenith, up_factor);
    env_color = lerp(env_color, ground_col, down_factor);

    // Subtle sun glint lobe in reflection direction for metallic surfaces
    float sun_lobe = pow(max(dot(r, l), 1e-4f), lerp(48.0f, 6.0f, roughness));
    env_color += float3(1.15f, 1.10f, 0.98f) * sun_lobe * (1.0f - roughness) * (0.25f + 0.75f * shadow);

    float3 F_env = F0 + (max(1.0f - roughness, F0) - F0) * pow(max(1.0f - ndotv, 1e-4f), 5.0f);
    float hemi = 0.5f + 0.5f * n.y;
    float3 ambient_diff = lerp(float3(0.30f, 0.32f, 0.38f), float3(0.62f, 0.67f, 0.76f), hemi) * albedo * (1.0f - metallic * 0.65f);
    float3 ambient_spec = env_color * F_env * lerp(1.05f, 0.40f, roughness);

    float3 emissive = emissiveTex.Sample(emissiveSamp, input.uv).rgb * emissive_factor.rgb;

    int debug_mode = int(cam_pos.w + 0.5f);
    if (debug_mode == 1) return float4(albedo, texel.a);
    if (debug_mode == 2) return float4(n * 0.5f + 0.5f, texel.a);
    if (debug_mode == 3) return float4(metallic.xxx, texel.a);
    if (debug_mode == 4) return float4(roughness.xxx, texel.a);
    if (debug_mode == 5) return float4(emissive, texel.a);
    if (debug_mode == 6) return float4(shadow.xxx, texel.a);

    float3 rgb = direct + fill + ambient_diff + ambient_spec + emissive;

    // Dynamic combat point lights (muzzle flashes, explosions, projectiles)
    int pl_count = min(int(point_light_count.x + 0.5f), 8);
    for (int li = 0; li < pl_count; ++li) {
        float3 to_l = pl_pos_rad[li].xyz - input.world_pos;
        float dist = length(to_l);
        float rad = max(pl_pos_rad[li].w, 0.01f);
        if (dist < rad) {
            float3 ldir = to_l / max(dist, 1e-4f);
            float atten = 1.0f - saturate(dist / rad);
            atten = atten * atten;
            float ndl = saturate(dot(n, ldir));
            rgb += (kD * albedo / 3.14159265f + float3(0.08f, 0.08f, 0.08f)) *
                   pl_col_int[li].rgb * (pl_col_int[li].w * atten * ndl);
        }
    }

    return float4(rgb, texel.a);
}
