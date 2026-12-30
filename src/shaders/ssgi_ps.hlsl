Texture2D hdrTex : register(t0, space2);
SamplerState hdrSamp : register(s0, space2);
Texture2D<float> depthTex : register(t1, space2);
SamplerState depthSamp : register(s1, space2);
Texture2D normalTex : register(t2, space2);
SamplerState normalSamp : register(s2, space2);

cbuffer SsgiUniforms : register(b0, space3) {
    float4x4 inv_vp;
    float4x4 vp;
    float4 params; // x = max_dist, y = intensity, z = luma_thresh, w = unused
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
    float4 nc = normalTex.SampleLevel(normalSamp, input.uv, 0);
    if (nc.a < 0.5f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    float depth = depthTex.SampleLevel(depthSamp, input.uv, 0);
    if (depth >= 0.9999f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    float3 wp = ReconstructWorldPos(input.uv, depth);
    float3 n = normalize(nc.xyz * 2.0f - 1.0f);

    float3 up = (abs(n.y) < 0.99f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 t = normalize(cross(up, n));
    float3 b = cross(n, t);

    float ign = frac(52.9829189f * frac(dot(input.pos.xy, float2(0.06711056f, 0.00583715f))));
    float base_angle = ign * 6.2831853f;

    float max_dist = params.x;
    float intensity = params.y;
    float luma_thresh = params.z;

    float3 accum = float3(0.0f, 0.0f, 0.0f);
    static const int kRays = 6;
    static const int kSteps = 4;

    [unroll]
    for (int r = 0; r < kRays; ++r) {
        float angle = base_angle + float(r) * 1.0471975f; // 60 deg apart + IGN jitter
        float z_h = 0.25f + 0.55f * frac(ign + float(r) * 0.381966f);
        float r_xy = sqrt(max(0.0f, 1.0f - z_h * z_h));
        float3 ray_dir = normalize(t * (cos(angle) * r_xy) + b * (sin(angle) * r_xy) + n * z_h);

        [unroll]
        for (int s = 1; s <= kSteps; ++s) {
            float frac_s = (float(s) - 0.3f + 0.3f * ign) / float(kSteps);
            float step_d = frac_s * max_dist;
            float3 sample_wp = wp + ray_dir * step_d;

            float4 s_clip = mul(vp, float4(sample_wp, 1.0f));
            float3 s_ndc = s_clip.xyz / s_clip.w;
            float2 s_uv = float2(s_ndc.x * 0.5f + 0.5f, 0.5f - s_ndc.y * 0.5f);
            if (s_uv.x < 0.0f || s_uv.x > 1.0f || s_uv.y < 0.0f || s_uv.y > 1.0f) {
                break;
            }
            float s_depth = depthTex.SampleLevel(depthSamp, s_uv, 0);
            if (s_depth < s_ndc.z && (s_ndc.z - s_depth) < 0.025f) {
                float3 s_hdr = hdrTex.SampleLevel(hdrSamp, s_uv, 0).rgb;
                float luma = dot(s_hdr, float3(0.2126f, 0.7152f, 0.0722f));
                float boost = smoothstep(luma_thresh, luma_thresh + 0.85f, luma);
                float falloff = 1.0f - frac_s;
                accum += s_hdr * (boost * falloff * falloff);
                break;
            }
        }
    }

    float3 gi = (accum / float(kRays)) * intensity;
    return float4(min(gi, float3(2.5f, 2.5f, 2.5f)), 1.0f);
}
