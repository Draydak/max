cbuffer ModelUniforms : register(b0, space1) {
    float4x4 mvp;
    float4x4 model;
    float4x4 light_mvp;
};

struct VSInput {
    float3 pos     : TEXCOORD0;
    float3 normal  : TEXCOORD1;
    float2 uv      : TEXCOORD2;
    float4 tangent : TEXCOORD3;
};

struct VSOutput {
    float4 pos       : SV_Position;
    float3 world_n   : TEXCOORD0;
    float2 uv        : TEXCOORD1;
    float4 light_pos : TEXCOORD2;
    float3 world_pos : TEXCOORD3;
    float4 world_t   : TEXCOORD4;
};

float DetSign3x3(float3x3 m) {
    float3 c0 = cross(m[1], m[2]);
    return (dot(m[0], c0) < 0.0f) ? -1.0f : 1.0f;
}

float3 TransformNormalCofactor(float3x3 m, float3 n, float det_sign) {
    float3 c0 = cross(m[1], m[2]);
    float3 c1 = cross(m[2], m[0]);
    float3 c2 = cross(m[0], m[1]);
    return normalize(float3(dot(c0, n), dot(c1, n), dot(c2, n)) * det_sign);
}

VSOutput main(VSInput input) {
    VSOutput output;
    float3x3 m3 = (float3x3)model;
    float det_sign = DetSign3x3(m3);
    output.pos = mul(mvp, float4(input.pos, 1.0f));
    output.world_n = TransformNormalCofactor(m3, input.normal, det_sign);
    output.uv = input.uv;
    output.light_pos = mul(light_mvp, float4(input.pos, 1.0f));
    output.world_pos = mul(model, float4(input.pos, 1.0f)).xyz;
    float3 wt = mul(m3, input.tangent.xyz);
    float tlen = length(wt);
    output.world_t = float4(tlen > 1e-6f ? wt / tlen : float3(1, 0, 0), input.tangent.w * det_sign);
    return output;
}
