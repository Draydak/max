Texture2D<float> depthTex : register(t0, space2);
SamplerState depthSamp : register(s0, space2);
Texture2D normalTex : register(t1, space2);
SamplerState normalSamp : register(s1, space2);

cbuffer SsaoUniforms : register(b0, space3) {
    float4x4 inv_vp;
    float4x4 vp;
    float4 params; // x = radius, y = bias, z = intensity, w = unused
};

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float3 ReconstructWorldPos(float2 uv, float depth) {
    float4 clip = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, depth, 1.0f);
    float4 wp = mul(inv_vp, clip);
    return wp.xyz / wp.w;
}

float4 main(PSInput input) : SV_Target {
    float4 norm_sample = normalTex.SampleLevel(normalSamp, input.uv, 0);
    if (norm_sample.a < 0.5f) {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }
    float depth = depthTex.SampleLevel(depthSamp, input.uv, 0);
    if (depth >= 0.9999f) {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    float3 wp = ReconstructWorldPos(input.uv, depth);
    float3 n = normalize(norm_sample.xyz * 2.0f - 1.0f);

    float3 up = (abs(n.y) < 0.99f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 t = normalize(cross(up, n));
    float3 b = cross(n, t);

    float ign = frac(52.9829189f * frac(dot(input.pos.xy, float2(0.06711056f, 0.00583715f))));
    float base_angle = ign * 6.2831853f;

    float radius = params.x;
    float bias = params.y;
    float intensity = params.z;

    float occ = 0.0f;
    static const int kSamples = 16;
    [unroll]
    for (int i = 0; i < kSamples; ++i) {
        float fi = (float(i) + 0.5f) / float(kSamples);
        float angle = base_angle + float(i) * 2.3999632f; // golden angle
        float r_xy = sqrt(fi);
        float z_h = 0.12f + 0.88f * (1.0f - fi * fi);
        float scale = lerp(0.15f, 1.0f, fi * fi) * radius;

        float3 dir_local = normalize(float3(cos(angle) * r_xy, sin(angle) * r_xy, z_h));
        float3 sample_wp = wp + (t * dir_local.x + b * dir_local.y + n * dir_local.z) * scale;

        float4 s_clip = mul(vp, float4(sample_wp, 1.0f));
        float3 s_ndc = s_clip.xyz / s_clip.w;
        float2 s_uv = float2(s_ndc.x * 0.5f + 0.5f, 0.5f - s_ndc.y * 0.5f);
        if (s_uv.x < 0.0f || s_uv.x > 1.0f || s_uv.y < 0.0f || s_uv.y > 1.0f) {
            continue;
        }
        float4 s_norm = normalTex.SampleLevel(normalSamp, s_uv, 0);
        if (s_norm.a < 0.5f) {
            continue;
        }
        float s_depth = depthTex.SampleLevel(depthSamp, s_uv, 0);
        float3 occluder_wp = ReconstructWorldPos(s_uv, s_depth);

        float dist = length(occluder_wp - wp);
        float range_check = smoothstep(0.0f, 1.0f, radius / max(dist, 1e-4f));
        // If occluder is closer to camera (smaller NDC depth) than sample point - bias
        if (s_depth + bias < s_ndc.z) {
            occ += range_check;
        }
    }

    float ao = saturate(1.0f - (occ / float(kSamples)) * intensity);
    return float4(ao, ao, ao, 1.0f);
}
