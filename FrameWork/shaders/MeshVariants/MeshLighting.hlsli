
Texture2D<float> RendererShadowMap : register(t15);
SamplerComparisonState RendererShadowSampler : register(s2);

float EvaluateDirectionalShadow(float3 worldPosition)
{
    if (shadowInformation.x < 0.5)
    {
        return 1;
    }
    
    float4 lightClip = mul(float4(worldPosition, 1), shadowViewProjection);
    float3 projected = lightClip.xyz / lightClip.w;
    float2 textureUV = projected.xy * float2(0.5, -0.5) + 0.5;
    
    bool outsideTexture = any(textureUV < 0) || any(textureUV > 1);
    bool outsideDepth = projected.z < 0 || projected.z > 1;

    if (outsideTexture || outsideDepth)
    {
        return 1;
    }
    
    return RendererShadowMap.SampleCmpLevelZero(
        RendererShadowSampler,
        textureUV,
        projected.z - shadowInformation.y);
}

float3 EvaluateLighting(float3 baseColor, SurfaceInput input)
{
    float3 normal = normalize(input.worldNormal);
    float lambert = saturate(dot(normal, normalize(-lightDirection.xyz)));
    float shadow = EvaluateDirectionalShadow(input.worldPosition);
    return baseColor * (ambient.rgb + lightColor.rgb * lambert * shadow);
}
