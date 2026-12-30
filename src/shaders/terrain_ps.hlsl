Texture2D terrainTex : register(t0, space2);
SamplerState terrainSamp : register(s0, space2);
Texture2D<float> shadowTex : register(t1, space2);
SamplerState shadowSamp : register(s1, space2);
Texture2D<float> waterDepthTex : register(t2, space2);
SamplerState depthSamp : register(s2, space2);

cbuffer TerrainPsUniforms : register(b0, space3) {
    float4 light_dir;
    float4 shore_color; // rgb = derived coast seabed tint
    float4 point_light_count;
    float4 pl_pos_rad[8];
    float4 pl_col_int[8];
};

struct PSInput {
    float4 pos       : SV_Position;
    float2 uv        : TEXCOORD0;
    float4 light_pos : TEXCOORD1;
    float3 world_pos : TEXCOORD2;
    float3 world_n   : TEXCOORD3;
};

float SampleShadow(float4 light_pos) {
    float3 ndc = light_pos.xyz / light_pos.w;
    float2 suv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || ndc.z < 0.0f || ndc.z > 1.0f) {
        return 1.0f;
    }
    float bias = 0.0018f;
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
    float4 base = terrainTex.Sample(terrainSamp, input.uv);
    float shadow = SampleShadow(input.light_pos);
    float depth = waterDepthTex.Sample(depthSamp, input.uv);

    float3 n = normalize(input.world_n);
    float3 l = normalize(light_dir.xyz);
    // Keep flat ground (n.y == 1) at 1.0 brightness so 2D palette stays faithful;
    // sloped mountains get directional relief shading.
    float flat_ndotl = max(l.y, 0.001f);
    float slope_ndotl = saturate(dot(n, l));
    float slope_factor = saturate((slope_ndotl / flat_ndotl) * 0.75f + 0.25f);
    float relief = lerp(1.0f, slope_factor, saturate(1.0f - n.y) * 1.8f);

    float3 lit_col = float3(relief, relief, relief);
    float3 shade_col = float3(0.42f, 0.45f, 0.54f) * lerp(1.0f, 0.85f, saturate(1.0f - n.y));
    float3 shade = lerp(shade_col, lit_col, shadow);

    // Replace original static water texture with a sandy/rocky seabed underwater
    float grain = 0.92f + 0.08f * sin(input.world_pos.x * 19.0f) * cos(input.world_pos.z * 17.0f);
    float3 seabed = shore_color.rgb * grain;
    float seabed_blend = smoothstep(0.02f, 0.22f, depth);
    float3 surface_col = lerp(base.rgb, seabed, seabed_blend);
    float3 rgb = surface_col * shade;

    // Underwater seabed depth darkening/absorption
    if (depth > 0.01f) {
        float3 deep_tint = seabed * float3(0.28f, 0.38f, 0.48f);
        rgb = lerp(rgb, deep_tint, smoothstep(0.05f, 0.95f, depth) * 0.82f);
    }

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
            rgb += surface_col * pl_col_int[li].rgb * (pl_col_int[li].w * atten * ndl);
        }
    }

    // Optional tile grid overlay (shore_color.w > 0.5)
    if (shore_color.w > 0.5f) {
        float2 g = abs(frac(input.world_pos.xz - 0.5f) - 0.5f) / max(fwidth(input.world_pos.xz), 1e-4f);
        float grid_alpha = 1.0f - saturate(min(g.x, g.y) - 0.35f);
        rgb = lerp(rgb, float3(0.08f, 0.10f, 0.12f), grid_alpha * 0.55f);
    }

    return float4(rgb, base.a);
}
