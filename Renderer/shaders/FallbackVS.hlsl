#include "Common.hlsli"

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
