Texture2D<float> depthTex : register(t0, space2);
SamplerState depthSamp : register(s0, space2);
Texture2D normalTex : register(t1, space2);
SamplerState normalSamp : register(s1, space2);

cbuffer LightPassUniforms : register(b0, space3) {
    float4x4 inv_vp;
};

struct PSInput {
    float4 pos          : SV_Position;
    float2 uv           : TEXCOORD0;
    float4 pos_rad      : TEXCOORD1;
    float4 col_int      : TEXCOORD2;
    float4 spot_dir_cos : TEXCOORD3;
};

float4 main(PSInput input) : SV_Target {
    float4 norm_sample = normalTex.SampleLevel(normalSamp, input.uv, 0);
    if (norm_sample.a < 0.5f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    float depth = depthTex.SampleLevel(depthSamp, input.uv, 0);
    if (depth >= 0.9999f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float4 clip = float4(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f, depth, 1.0f);
    float4 wp4 = mul(inv_vp, clip);
    float3 wp = wp4.xyz / wp4.w;

    float3 to_l = input.pos_rad.xyz - wp;
    float dist = length(to_l);
    float rad = max(input.pos_rad.w, 0.01f);
    if (dist >= rad) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    float3 ldir = to_l / max(dist, 1e-4f);
    float3 n = normalize(norm_sample.xyz * 2.0f - 1.0f);

    float atten = 1.0f - saturate(dist / rad);
    atten = atten * atten;

    // Slight wrap diffuse so low-to-ground lights gently illuminate flat terrain & walls
    float ndl = saturate((dot(n, ldir) + 0.18f) / 1.18f);

    float spot = 1.0f;
    if (input.spot_dir_cos.w > -1.0f) {
        float cos_a = dot(-ldir, normalize(input.spot_dir_cos.xyz));
        spot = smoothstep(input.spot_dir_cos.w, input.spot_dir_cos.w + 0.18f, cos_a);
    }

    float3 lit = input.col_int.rgb * (input.col_int.w * atten * ndl * spot);
    return float4(lit, 0.0f);
}
