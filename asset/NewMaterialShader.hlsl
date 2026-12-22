#include "MeshMaterialInterface.hlsli"

void EvaluateVertex(inout MaterialVertex vertex)
{
}

float4 EvaluateSurface(SurfaceInput input)
{
	return float4(1.0f, 1.0f, 1.0f, 1.0f);
}

float GetAlphaCutoff()
{
	return 0.0f;
}
