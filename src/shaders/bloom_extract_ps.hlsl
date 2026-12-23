Texture2D hdrTex : register(t0, space2);
SamplerState linearSamp : register(s0, space2);

struct PSInput {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 main(PSInput input) : SV_Target {
    float3 c = hdrTex.Sample(linearSamp, input.uv).rgb;
    if (!(all(c >= 0.0f) && all(c <= 64.0f))) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    float br = max(c.r, max(c.g, c.b));
    float threshold = 1.18f;
    float knee = 0.25f;
    float soft = clamp(br - threshold + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / (4.0f * knee + 1e-5f);
    float contrib = max(soft, br - threshold) / max(br, 1e-5f);
    return float4(c * max(contrib, 0.0f), 1.0f);
}
