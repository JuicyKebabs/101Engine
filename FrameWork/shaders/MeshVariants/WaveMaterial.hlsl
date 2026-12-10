#include "BuiltinMeshSurface.hlsli"
#define MATERIAL_LIT 1

void EvaluateVertex(inout MaterialVertex vertex)
{
    float phase = vertex.positionOS.x * WaveFrequency + time;
    vertex.positionOS.y += sin(phase) * WaveAmplitude;
}