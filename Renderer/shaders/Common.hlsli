//-----------------------------------------------------------------------------------------------
// Common shader include file
// Renderer common bindings use space1. Draw-specific bindings use space0.
//-----------------------------------------------------------------------------------------------

cbuffer RendererFrame : register(b0, space1)
{
    float time;
};

cbuffer RendererView : register(b1, space1)
{
    row_major float4x4 view;
    row_major float4x4 projection;
    float4 cameraPosition;
    // Renderer supplies these per source Scene View, never from Material b5.
    row_major float4x4 shadowViewProjection;
    float4 shadowInformation; // x: enabled, y: receiver bias; zw reserved zero
};

cbuffer RendererDirectionalLight : register(b2, space1)
{
    float4 lightDirection;
    float4 lightColor;
};

cbuffer RendererPass : register(b3, space1)
{
    float4 passColor;
};

cbuffer RendererObject : register(b4, space1)
{
    row_major float4x4 world;
    row_major float4x4 normalMatrix;
    float4 tint;
};

cbuffer RendererLightInformation : register(b5, space1)
{
    float4 ambient;
    uint spotLightCount;
    uint spotShadowCount;
};

struct SpotLightData
{
    float3 position;
    float range;
    float3 direction;
    float intensity;
    float3 color;
    float cosInnerCone;
    float cosOuterCone;
    int shadowIndex;
    float2 padding;
};

StructuredBuffer<SpotLightData> RendererSpotLights : register(t0, space1);

struct SpotShadowData
{
    row_major float4x4 viewProjection;
    float receiverBias;
    uint textureIndex;
    float2 padding;
    float4 stridePadding[3];
};

StructuredBuffer<SpotShadowData> RendererSpotShadows : register(t1, space1);
Texture2DArray<float> RendererSpotShadowMaps : register(t2, space1);
Texture2D<float> RendererShadowMap : register(t3, space1);
SamplerComparisonState RendererShadowSampler : register(s0, space1);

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
        textureUV, projected.z - shadowInformation.y);
}

float3 EvaluateDirectionalLight(float3 worldPosition, out float3 directionToLight)
{
    directionToLight = normalize(-lightDirection.xyz);
    return lightColor.rgb * EvaluateDirectionalShadow(worldPosition);
}

float EvaluateSpotShadow(int shadowIndex, float3 worldPosition)
{
    if (shadowIndex < 0 || (uint)shadowIndex >= spotShadowCount)
    {
        return 1;
    }

    SpotShadowData shadow = RendererSpotShadows[shadowIndex];
    float4 lightClip = mul(float4(worldPosition, 1), shadow.viewProjection);
    
    if (lightClip.w <= 0 || !all(isfinite(lightClip)))
    {
        return 1;
    }

    float3 projected = lightClip.xyz / lightClip.w;
    float2 textureUV = projected.xy * float2(0.5, -0.5) + 0.5;
    bool outsideTexture = any(textureUV < 0) || any(textureUV > 1);
    bool outsideDepth = projected.z < 0 || projected.z > 1;
    
    if (outsideTexture || outsideDepth)
    {
        return 1;
    }

    return RendererSpotShadowMaps.SampleCmpLevelZero(
        RendererShadowSampler,
        float3(textureUV, shadow.textureIndex),
        projected.z - shadow.receiverBias);
}

float3 EvaluateSpotLight(uint lightIndex, float3 worldPosition, out float3 directionToLight)
{
    SpotLightData light = RendererSpotLights[lightIndex];
    float3 toLight = light.position - worldPosition;
    float distanceToLight = length(toLight);
    directionToLight = 0;

    if (!(distanceToLight > 0 && distanceToLight < light.range))
    {
        return 0;
    }

    directionToLight = toLight / distanceToLight;
    float cosAngle = dot(light.direction, -directionToLight);

    // Narrow cones can have identical cosines at float precision.
    float coneAttenuation = step(light.cosOuterCone, cosAngle);
    
    if (light.cosInnerCone > light.cosOuterCone)
    {
        coneAttenuation = smoothstep(light.cosOuterCone, light.cosInnerCone, cosAngle);
    }

    float relativeDistance = distanceToLight / light.range;
    float rangeAttenuation = saturate(1.0f - relativeDistance * relativeDistance);
    float attenuation = rangeAttenuation * rangeAttenuation * coneAttenuation;
    
    if (attenuation == 0)
    {
        return 0;
    }

    float visibility = EvaluateSpotShadow(light.shadowIndex, worldPosition);
    return light.color * (light.intensity * attenuation * visibility);
}

float3 EvaluateLambertLighting(float3 baseColor, float3 worldPosition, float3 worldNormal)
{
    float3 normal = normalize(worldNormal);
    float3 directionToLight;
    float3 radiance = EvaluateDirectionalLight(worldPosition, directionToLight);
    float3 lighting = ambient.rgb + radiance * saturate(dot(normal, directionToLight));

    for (uint lightIndex = 0; lightIndex < spotLightCount; ++lightIndex)
    {
        radiance = EvaluateSpotLight(lightIndex, worldPosition, directionToLight);
        lighting += radiance * saturate(dot(normal, directionToLight));
    }

    return baseColor * lighting;
}

struct VertexInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float3 tangent : TANGENT;
    float4 color : COLOR0;
};

struct PixelInput
{
    float4 position : SV_POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float3 worldPosition : TEXCOORD1;
};

// Common function to transform a mesh vertex to pixel input,
PixelInput TransformMeshVertex(VertexInput input, float4 localQuadTransform)
{
    float3 localPosition = input.position;
    localPosition.xy = localPosition.xy * localQuadTransform.xy + localQuadTransform.zw;
    
    PixelInput output;
    float4 worldPosition = mul(float4(localPosition, 1), world);
    output.position = mul(mul(worldPosition, view), projection);
    output.worldPosition = worldPosition.xyz;
    output.normal = mul(float4(input.normal, 0), normalMatrix).xyz;
    output.uv = input.uv;
    output.color = input.color * tint;
    
    return output;
}

// Shared by visible textured draws and selection-alpha masks. Keep UV out of
// RenderObject: Material owns the logical parameters used by these shaders.
float2 ApplyMaterialUV(float2 inputUV, float4 transform)
{
    return inputUV * transform.xy + transform.zw;
}
