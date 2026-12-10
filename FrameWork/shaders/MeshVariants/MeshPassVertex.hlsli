#include "VertexFactory.hlsli"

PixelInput VSMain(FactoryVertexInput input)
{
    MaterialVertex vertex = GetMaterialVertex(input);
    EvaluateVertex(vertex);
    return ProjectMaterialVertex(vertex);
}