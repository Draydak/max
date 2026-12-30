Texture2D ssgiTex : register(t0, space2);
SamplerState ssgiSamp : register(s0, space2);
Texture2D normalTex : register(t1, space2);
SamplerState normalSamp : register(s1, space2);

cbuffer SsgiBlurUniforms : register(b0, space3) {
    float4 texel_size; // x = 1/w, y = 1/h, z = strength, w = unused
};

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target {
    float4 nc = normalTex.SampleLevel(normalSamp, input.uv, 0);
    if (nc.a < 0.5f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float3 n_center = normalize(nc.xyz * 2.0f - 1.0f);

    float3 sum = float3(0.0f, 0.0f, 0.0f);
    float wsum = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            float2 uv = input.uv + float2(float(x), float(y)) * texel_size.xy;
            float4 ns = normalTex.SampleLevel(normalSamp, uv, 0);
            if (ns.a < 0.5f) {
                continue;
            }
            float3 n_s = normalize(ns.xyz * 2.0f - 1.0f);
            float w = pow(max(0.0f, dot(n_center, n_s)), 2.0f);
            sum += ssgiTex.SampleLevel(ssgiSamp, uv, 0).rgb * w;
            wsum += w;
        }
    }
    float3 gi = (wsum > 1e-4f) ? (sum / wsum) : float3(0.0f, 0.0f, 0.0f);
    return float4(gi * texel_size.z, 0.0f);
}
