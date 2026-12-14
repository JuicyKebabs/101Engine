#include "BuiltinMeshSurface.hlsli"

void EvaluateVertex(inout MaterialVertex vertex)
{
    vertex.positionOS.xy = vertex.positionOS.xy * LocalQuadTransform.xy + LocalQuadTransform.zw;
}
