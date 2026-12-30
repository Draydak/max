Texture2D ssaoTex : register(t0, space2);
SamplerState ssaoSamp : register(s0, space2);
Texture2D normalTex : register(t1, space2);
SamplerState normalSamp : register(s1, space2);

cbuffer SsaoBlurUniforms : register(b0, space3) {
    float4 texel_size; // x = 1/w, y = 1/h, z = min_ao, w = unused
};

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target {
    float4 nc = normalTex.SampleLevel(normalSamp, input.uv, 0);
    if (nc.a < 0.5f) {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }
    float3 n_center = normalize(nc.xyz * 2.0f - 1.0f);

    float sum = 0.0f;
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
            float w = pow(max(0.0f, dot(n_center, n_s)), 4.0f);
            sum += ssaoTex.SampleLevel(ssaoSamp, uv, 0).r * w;
            wsum += w;
        }
    }
    float ao = (wsum > 1e-4f) ? (sum / wsum) : 1.0f;
    ao = max(texel_size.z, ao);
    return float4(ao, ao, ao, 1.0f);
}
