#include "MeshMaterialInterface.hlsli"

#define MATERIAL_PARAMETER()

cbuffer MeshMaterialParameter : register(b5)
{
    MATERIAL_PARAMETER() float4 BaseColor;
    MATERIAL_PARAMETER() float Metallic;
    MATERIAL_PARAMETER() float Roughness;
};

void EvaluateVertex(inout MaterialVertex vertex)
{
}

#if !defined(MATERIAL_ALPHA_ONLY)
float3 GetFresnelF0(float3 baseColor, float metallic)
{
    return lerp(float3(0.04f, 0.04f, 0.04f), baseColor, metallic);
}

float3 EvaluateFresnelSchlick(float3 f0, float cosTheta)
{
    return f0 + (1.0f - f0) * pow(1.0f - cosTheta, 5.0f);
}

float3 EvaluatePBR(float3 baseColor, float3 normal, float3 viewDirection, float3 lightDirection)
{
    const float pi = 3.14159265f;
    const float minimumRoughness = 0.045f;
    float metallic = saturate(Metallic);
    float roughness = max(saturate(Roughness), minimumRoughness);
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;

    float3 halfSum = viewDirection + lightDirection;
    float3 halfVector = halfSum * rsqrt(max(dot(halfSum, halfSum), 1e-8f));
    float nDotV = saturate(dot(normal, viewDirection));
    float nDotL = saturate(dot(normal, lightDirection));
    float nDotH = saturate(dot(normal, halfVector));
    float vDotH = saturate(dot(viewDirection, halfVector));

    float nDotHSquared = nDotH * nDotH;
    float ggxDenominator = (1.0f - nDotHSquared) + nDotHSquared * alphaSquared;
    float distribution = alphaSquared / (pi * ggxDenominator * ggxDenominator);

    float visibilityView = nDotL * sqrt(lerp(alphaSquared, 1.0f, nDotV * nDotV));
    float visibilityLight = nDotV * sqrt(lerp(alphaSquared, 1.0f, nDotL * nDotL));
    float visibility = 0.5f / max(visibilityView + visibilityLight, 1e-5f);

    float3 f0 = GetFresnelF0(baseColor, metallic);
    float3 fresnel = EvaluateFresnelSchlick(f0, vDotH);
    float3 specular = distribution * visibility * fresnel;
    float3 diffuse = (1.0f - fresnel) * (1.0f - metallic) * baseColor / pi;
    return diffuse + specular;
}

float3 EvaluateAmbientDiffuse(float3 baseColor, float3 ambientLight)
{
    return ambientLight * baseColor * (1.0f - saturate(Metallic));
}

float3 EvaluateDirectPBR(
    float3 baseColor, float3 normal, float3 viewDirection, float3 directionToLight, float3 radiance)
{
    float nDotL = saturate(dot(normal, directionToLight));
    if (nDotL == 0 || !any(radiance))
    {
        return 0;
    }

    return EvaluatePBR(baseColor, normal, viewDirection, directionToLight) * radiance * nDotL;
}
#endif

float4 EvaluateSurface(SurfaceInput input)
{
#if defined(MATERIAL_ALPHA_ONLY)
    return float4(0, 0, 0, BaseColor.a * input.color.a);
#else
    float4 surface = BaseColor * input.color;
    float3 normal = normalize(input.worldNormal);
    float3 viewDirection = normalize(cameraPosition.xyz - input.worldPosition);
    float3 directionToLight;
    float3 radiance = EvaluateDirectionalLight(input.worldPosition, directionToLight);
    float3 directLighting = EvaluateDirectPBR(surface.rgb, normal, viewDirection, directionToLight, radiance);

    for (uint lightIndex = 0; lightIndex < spotLightCount; ++lightIndex)
    {
        radiance = EvaluateSpotLight(lightIndex, input.worldPosition, directionToLight);
        directLighting += EvaluateDirectPBR(surface.rgb, normal, viewDirection, directionToLight, radiance);
    }

    surface.rgb = directLighting + EvaluateAmbientDiffuse(surface.rgb, ambient.rgb);
    return surface;
#endif
}

float GetAlphaCutoff()
{
    return 0.0f;
}
