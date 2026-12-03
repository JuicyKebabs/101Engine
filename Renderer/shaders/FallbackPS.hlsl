Texture2D BaseTexture : register(t0);
SamplerState LinearWrap : register(s0);
float4 main(float4 position : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET
{
    return BaseTexture.Sample(LinearWrap, uv);
}
