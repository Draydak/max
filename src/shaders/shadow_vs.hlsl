cbuffer ShadowUniforms : register(b0, space1) {
    float4x4 light_mvp;
};

struct VSInput {
    float3 pos     : TEXCOORD0;
    float3 normal  : TEXCOORD1;
    float2 uv      : TEXCOORD2;
    float4 tangent : TEXCOORD3;
};

struct VSOutput {
    float4 pos : SV_Position;
};

VSOutput main(VSInput input) {
    VSOutput output;
    output.pos = mul(light_mvp, float4(input.pos, 1.0f));
    return output;
}
