struct VSInput {
    float2 ndc_xy       : TEXCOORD0;
    float4 pos_rad      : TEXCOORD1;
    float4 col_int      : TEXCOORD2;
    float4 spot_dir_cos : TEXCOORD3;
};

struct VSOutput {
    float4 pos          : SV_Position;
    float2 uv           : TEXCOORD0;
    float4 pos_rad      : TEXCOORD1;
    float4 col_int      : TEXCOORD2;
    float4 spot_dir_cos : TEXCOORD3;
};

VSOutput main(VSInput input) {
    VSOutput o;
    o.pos = float4(input.ndc_xy, 0.0f, 1.0f);
    o.uv = float2(input.ndc_xy.x * 0.5f + 0.5f, 0.5f - input.ndc_xy.y * 0.5f);
    o.pos_rad = input.pos_rad;
    o.col_int = input.col_int;
    o.spot_dir_cos = input.spot_dir_cos;
    return o;
}
