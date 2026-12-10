#include "MeshMaterialInterface.hlsli"

struct SkinVertexInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    uint4 boneIndices : BLENDINDICES;
    float4 boneWeights : BLENDWEIGHT;
};

struct BoneMatrices
{
    row_major float4x4 transform;
};

StructuredBuffer<BoneMatrices> gBoneMatrices : register(t5);

typedef SkinVertexInput FactoryVertexInput;

MaterialVertex GetMaterialVertex(FactoryVertexInput input)
{
    uint boneCount;
    uint elementStride;
    gBoneMatrices.GetDimensions(boneCount, elementStride);
    
    float3 skinnedPosition = 0;
    float3 skinnedNormal = 0;
    float totalWeight = 0;
    
    // Maximum 4 bone can affect a vertex (also limited in Framework)
    [unroll]
    for (uint influence = 0; influence < 4; ++influence)
    {
        float weight = input.boneWeights[influence];
        uint bone = input.boneIndices[influence];
        
        if (weight > 0 && bone < boneCount)
        {
            float4x4 transform = gBoneMatrices[bone].transform;
            skinnedPosition += mul(float4(input.position, 1), transform).xyz * weight;
            skinnedNormal += mul(float4(input.normal, 0), transform).xyz * weight;
            totalWeight += weight;
        }
    }
    
    float3 localPosition = input.position;
    float3 localNormal = input.normal;
    
    if (totalWeight > 0)
    {
        localPosition = skinnedPosition / totalWeight;
        
        if (dot(skinnedNormal, skinnedNormal) > 1e-12f)
        {
            localNormal = normalize(skinnedNormal);
        }
    }
    
    MaterialVertex vertex;
    vertex.positionOS = localPosition;
    vertex.normalOS = localNormal;
    vertex.uv = input.uv;
    vertex.color = input.color;
    
    return vertex;
}