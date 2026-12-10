#include "MeshMaterialInterface.hlsli"

typedef VertexInput FactoryVertexInput;

MaterialVertex GetMaterialVertex(FactoryVertexInput input)
{
    MaterialVertex vertex;
    vertex.positionOS = input.position;
    vertex.normalOS = input.normal;
    vertex.uv = input.uv;
    vertex.color = input.color;
    
    return vertex;
}