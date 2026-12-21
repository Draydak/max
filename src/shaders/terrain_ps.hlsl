Texture2D terrainTex : register(t0, space2);
SamplerState terrainSamp : register(s0, space2);
Texture2D<float> shadowTex : register(t1, space2);
SamplerState shadowSamp : register(s1, space2);

struct PSInput {
    float4 pos       : SV_Position;
    float2 uv        : TEXCOORD0;
    float4 light_pos : TEXCOORD1;
};

float SampleShadow(float4 light_pos) {
    float3 ndc = light_pos.xyz / light_pos.w;
    float2 suv = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || ndc.z < 0.0f || ndc.z > 1.0f) {
        return 1.0f;
    }
    float bias = 0.0015f;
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
    float3 shade = lerp(float3(0.42f, 0.45f, 0.54f), float3(1.0f, 1.0f, 1.0f), shadow);
    return float4(base.rgb * shade, base.a);
}
