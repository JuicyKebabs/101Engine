#include "MaterialPreviewState.h"
#include "Renderer/Renderer.h"

namespace
{

}

bool MaterialPreviewState::NeedsShaderUpdate(const rendering::MaterialShaderDesc& shaderDesc) const
{
	return m_previewMaterialHandle.has_value() || (shaderDesc != m_lastShaderDesc);
}

bool MaterialPreviewState::NeedsAssetUpdate(const MaterialAsset& asset) const
{
	return m_previewMaterialHandle.has_value() || (asset != m_lastAsset);
}