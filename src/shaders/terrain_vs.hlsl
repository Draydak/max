cbuffer Uniforms : register(b0, space1) {
    float4x4 mvp;
    float4x4 light_mvp;
};

struct VSInput {
    float3 pos : TEXCOORD0;
    float2 uv  : TEXCOORD1;
};

struct VSOutput {
    float4 pos       : SV_Position;
    float2 uv        : TEXCOORD0;
    float4 light_pos : TEXCOORD1;
};

VSOutput main(VSInput input) {
    VSOutput output;
    output.pos = mul(mvp, float4(input.pos, 1.0f));
    output.uv = input.uv;
    output.light_pos = mul(light_mvp, float4(input.pos, 1.0f));
    return output;
}
