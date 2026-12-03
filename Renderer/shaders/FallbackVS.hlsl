cbuffer RendererView : register(b1)
{
    row_major float4x4 view;
    row_major float4x4 projection;
    float4 cameraPosition;
    row_major float4x4 shadowViewProjection;
    float4 shadowInformation;
};
cbuffer RendererObject : register(b4)
{
    row_major float4x4 world;
    row_major float4x4 normalMatrix;
    float4 tint;
};
struct Output
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Output main(float3 position : POSITION, float2 uv : TEXCOORD0)
{
    Output output;
    output.position = mul(mul(mul(float4(position, 1), world), view), projection);
    output.uv = uv;
    return output;
}
