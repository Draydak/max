struct PSInput {
    float4 pos       : SV_Position;
    float3 world_n   : TEXCOORD0;
    float2 uv        : TEXCOORD1;
    float4 light_pos : TEXCOORD2;
    float3 world_pos : TEXCOORD3;
    float4 world_t   : TEXCOORD4;
};

float4 main(PSInput input) : SV_Target {
    float3 n = normalize(input.world_n);
    return float4(n * 0.5f + 0.5f, 1.0f);
}
