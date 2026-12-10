#include "BuiltinMeshSurface.hlsli"
#define MATERIAL_LIT 0

void EvaluateVertex(inout MaterialVertex vertex)
{
    vertex.positionOS.xy = vertex.positionOS.xy * LocalQuadTransform.xy + LocalQuadTransform.zw;
}