Texture2D srcTex : register(t0, space2);
SamplerState linearSamp : register(s0, space2);

cbuffer BlurUniforms : register(b0, space3) {
    float4 texel_dir; // xy = step in UV space
};

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target {
    static const float weights[5] = { 0.227027f, 0.1945946f, 0.1216216f, 0.054054f, 0.016216f };
    float3 sum = srcTex.Sample(linearSamp, input.uv).rgb * weights[0];
    [unroll]
    for (int i = 1; i < 5; ++i) {
        float2 off = texel_dir.xy * (float(i) * 1.5f);
        sum += srcTex.Sample(linearSamp, input.uv + off).rgb * weights[i];
        sum += srcTex.Sample(linearSamp, input.uv - off).rgb * weights[i];
    }
    return float4(sum, 1.0f);
}
