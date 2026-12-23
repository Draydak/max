Texture2D terrainTex : register(t0, space2);
SamplerState terrainSamp : register(s0, space2);
Texture2D<float> shadowTex : register(t1, space2);
SamplerState shadowSamp : register(s1, space2);
Texture2D<float> waterDepthTex : register(t2, space2);
SamplerState depthSamp : register(s2, space2);

cbuffer WaterPsUniforms : register(b0, space3) {
    float4 light_dir;
    float4 cam_pos_time; // xyz = cam_pos, w = time_sec
    float4 water_color;  // rgb = native map water tint
};

struct PSInput {
    float4 pos       : SV_Position;
    float2 uv        : TEXCOORD0;
    float4 light_pos : TEXCOORD1;
    float3 world_pos : TEXCOORD2;
};

float Hash21(float2 p) {
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1.0f, 0.0f));
    float c = Hash21(i + float2(0.0f, 1.0f));
    float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float Fbm(float2 p) {
    float v = 0.0f;
    float a = 0.5f;
    [unroll]
    for (int i = 0; i < 3; ++i) {
        v += a * ValueNoise(p);
        p = float2(p.x * 1.6f - p.y * 1.2f, p.x * 1.2f + p.y * 1.6f);
        a *= 0.5f;
    }
    return v;
}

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
    float depth = waterDepthTex.Sample(depthSamp, input.uv);
    if (depth <= 0.012f) {
        discard;
    }

    float shadow = SampleShadow(input.light_pos);

    float t = cam_pos_time.w;
    float2 p = input.world_pos.xz;

    // Multi-scale non-repeating water surface normal (no diagonal striping)
    float n1 = Fbm(p * 3.8f + float2(t * 0.35f, -t * 0.28f));
    float n2 = Fbm(p * 8.5f + float2(-t * 0.48f, t * 0.41f));
    float eps = 0.06f;
    float n1x = Fbm((p + float2(eps, 0.0f)) * 3.8f + float2(t * 0.35f, -t * 0.28f));
    float n1z = Fbm((p + float2(0.0f, eps)) * 3.8f + float2(t * 0.35f, -t * 0.28f));
    float n2x = Fbm((p + float2(eps, 0.0f)) * 8.5f + float2(-t * 0.48f, t * 0.41f));
    float n2z = Fbm((p + float2(0.0f, eps)) * 8.5f + float2(-t * 0.48f, t * 0.41f));
    float2 grad = float2((n1x - n1) * 0.9f + (n2x - n2) * 0.5f,
                         (n1z - n1) * 0.9f + (n2z - n2) * 0.5f) / eps;
    float3 n = normalize(float3(grad.x * 0.10f, 1.0f, grad.y * 0.10f));

    float3 v = normalize(cam_pos_time.xyz - input.world_pos);
    float3 l = normalize(light_dir.xyz);
    float3 h = normalize(l + v);
    float ndotv = max(dot(n, v), 0.02f);

    // Fresnel sky reflection
    float fresnel = 0.04f + 0.96f * pow(max(1.0f - ndotv, 1e-4f), 4.0f);
    float3 r = reflect(-v, n);
    float3 sky_col = lerp(float3(0.58f, 0.70f, 0.84f), float3(0.32f, 0.50f, 0.78f), saturate(r.y * 2.5f));

    // Crisp sun specular glints on ripples
    float spec = pow(max(dot(n, h), 1e-4f), 180.0f) * shadow * 0.55f;

    // Depth-varied water tint (lighter shallow coastal water -> richer deep water)
    float3 shallow_col = lerp(water_color.rgb, float3(0.75f, 0.85f, 0.88f), 0.22f);
    float3 deep_col = water_color.rgb * 0.72f;
    float3 base_tint = lerp(shallow_col, deep_col, smoothstep(0.05f, 0.85f, depth));
    float3 water_base = base_tint * lerp(float3(0.52f, 0.56f, 0.64f), float3(1.0f, 1.0f, 1.0f), shadow);
    float3 col = lerp(water_base, sky_col, fresnel * 0.40f) + float3(1.0f, 0.96f, 0.88f) * spec;

    // Breaking shoreline surf/foam broken up by noise
    float shore_noise = Fbm(p * 11.0f + float2(t * 0.18f, t * 0.12f));
    float foam_detail = Fbm(p * 24.0f - float2(t * 0.35f, -t * 0.25f));
    float warped_depth = depth + (shore_noise - 0.5f) * 0.10f;
    float wave_pulse = 0.5f + 0.5f * sin(warped_depth * 32.0f - t * 2.4f);
    float foam_mask = smoothstep(0.24f, 0.02f, warped_depth) * smoothstep(0.012f, 0.045f, depth);
    float breaking_foam = saturate(foam_mask * (0.45f + 0.85f * wave_pulse) * smoothstep(0.32f, 0.72f, foam_detail));
    col = lerp(col, float3(0.92f, 0.95f, 0.98f), breaking_foam * 0.78f);

    // Shallow water is more transparent so the varied seabed shows through
    float alpha = saturate(lerp(0.20f, 0.86f, smoothstep(0.02f, 0.78f, depth)) + breaking_foam * 0.55f);

    // Optional tile grid overlay (water_color.w > 0.5)
    if (water_color.w > 0.5f) {
        float2 g = abs(frac(input.world_pos.xz - 0.5f) - 0.5f) / max(fwidth(input.world_pos.xz), 1e-4f);
        float grid_alpha = 1.0f - saturate(min(g.x, g.y) - 0.35f);
        col = lerp(col, float3(0.10f, 0.14f, 0.22f), grid_alpha * 0.55f);
        alpha = max(alpha, grid_alpha * 0.55f);
    }

    return float4(col, alpha);
}
