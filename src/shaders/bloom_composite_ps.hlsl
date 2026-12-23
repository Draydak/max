Texture2D hdrTex : register(t0, space2);
SamplerState hdrSamp : register(s0, space2);
Texture2D bloomTex : register(t1, space2);
SamplerState bloomSamp : register(s1, space2);

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float3 CompressHighlights(float3 c) {
    // Keep values <= 0.90 untouched so 2D terrain palette stays faithful,
    // and smoothly roll off HDR highlights > 0.90 toward 1.0.
    float3 base = min(c, 0.90f);
    float3 over = max(c - 0.90f, 0.0f);
    return base + over / (1.0f + over * 10.0f) * 0.10f * 10.0f;
}

float4 main(PSInput input) : SV_Target {
    float4 hdr = hdrTex.Sample(hdrSamp, input.uv);
    float3 bloom = bloomTex.Sample(bloomSamp, input.uv).rgb;
    if (!(all(hdr.rgb >= 0.0f) && all(hdr.rgb <= 64.0f))) {
        hdr.rgb = float3(0.0f, 0.0f, 0.0f);
    }
    if (!(all(bloom >= 0.0f) && all(bloom <= 64.0f))) {
        bloom = float3(0.0f, 0.0f, 0.0f);
    }
    float3 combined = hdr.rgb + bloom * 0.45f;
    // Smooth highlight roll-off above 0.90:
    // base in [0, 0.90] is linear; excess above 0.90 asymptotes to 1.0.
    float3 over = max(combined - 0.90f, 0.0f);
    float3 mapped = min(combined, 0.90f) + 0.10f * (over / (over + 0.10f));
    return float4(saturate(mapped), hdr.a);
}
