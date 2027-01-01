#include "MaterialEditState.h"

#include "Engine/Resource/AssetManager.h"
#include "engine/Core/Debug/Debug.h"

#include <utility>

void MaterialEditState::StartNewMaterial(MaterialAsset asset, std::string shaderSource, ShaderSourceEditMode editMode)
{
	m_editingAssetState = std::move(asset);
	m_savedAssetState.reset();
	m_materialAssetPath.clear();
	m_previewUpdateState = PreviewUpdateState::Pending;
	m_editingShaderSource = std::move(shaderSource);
	m_savedShaderSource.clear();
	m_shaderSourceEditMode = editMode;
}

void MaterialEditState::OpenMaterialAsset(
	std::filesystem::path path,
	MaterialAsset asset,
	std::string shaderSource)
{
	MaterialAsset snapshot = asset;

	ApplyLoadedShaderSource(std::move(shaderSource));
	m_editingAssetState = std::move(asset);
	MarkSaved(std::move(path), std::move(snapshot));
	m_shaderSourceEditMode = ShaderSourceEditMode::HLSL;
}

void MaterialEditState::MarkSaved(std::filesystem::path path, MaterialAsset snapshot) noexcept
{
	m_materialAssetPath = std::move(path);
	m_savedAssetState = std::move(snapshot);
}

void MaterialEditState::ApplyLoadedShaderSource(std::string source)
{
	m_savedShaderSource = source;
	m_editingShaderSource = std::move(source);
	MarkPreviewUpdatePending();
}

std::vector<rendering::MaterialParameter> MaterialEditState::GetMaterialOverrides(AssetManager& assetManager) const
{
	if (!m_editingAssetState || m_previewUpdateState != PreviewUpdateState::Applied)
	{
		return {};
	}

	std::vector<rendering::MaterialParameter> outputs;
	outputs.reserve(m_editingAssetState->parameters.size());

	for (const auto& param : m_editingAssetState->parameters)
	{
		rendering::MaterialParameter output;

		auto result = ConvertMaterialParameter(param, [&](const Guid& guid)
			{
				const auto handle = assetManager.LoadAsset(guid).GetHandle<TextureAssetHandle>();
				const auto* texture = handle ? assetManager.FindAssetContent(*handle) : nullptr;
				return texture ? texture->texture : rendering::TextureHandle{};
			}, output);

		if (!result.IsSuccess())
		{
			DBG("GetMaterialOverrides: Material parameter conversion failed: %s", result.message.c_str());
			continue;
		}

		outputs.push_back(std::move(output));
	}

	return outputs;
}

void MaterialEditState::SetBlendMode(rendering::BlendMode mode)
{
	switch (mode)
	{
	case rendering::BlendMode::Opaque:
		break;
	case rendering::BlendMode::Alpha:
		break;
	default:
		return;
		break;
	}

	m_editingAssetState->renderSettings.blend = mode;
	m_previewUpdateState = PreviewUpdateState::Pending;
}

void MaterialEditState::SetDepthMode(rendering::DepthMode mode)
{
	switch (mode)
	{
	case rendering::DepthMode::Disabled:
		break;
	case rendering::DepthMode::ReadOnly:
		break;
	case rendering::DepthMode::ReadWrite:
		break;
	default:
		return;
		break;
	}

	m_editingAssetState->renderSettings.depth = mode;
	m_previewUpdateState = PreviewUpdateState::Pending;
}

void MaterialEditState::SetCullMode(rendering::CullMode mode)
{
	switch (mode)
	{
	case rendering::CullMode::None:
		break;
	case rendering::CullMode::Back:
		break;
	case rendering::CullMode::Front:
		break;
	default:
		return;
		break;
	}

	m_editingAssetState->renderSettings.cull = mode;
	m_previewUpdateState = PreviewUpdateState::Pending;
}

void MaterialEditState::SetFillMode(rendering::FillMode mode)
{
	switch (mode)
	{
	case rendering::FillMode::Solid:
		break;
	case rendering::FillMode::Wireframe:
		break;
	default:
		return;
		break;
	}

	m_editingAssetState->renderSettings.fill = mode;
	m_previewUpdateState = PreviewUpdateState::Pending;
}

void MaterialEditState::SetParameterValue(const std::string& name, const MaterialAssetValue& value)
{
	if (!m_editingAssetState)
	{
		return;
	}

	for (auto& parameter : m_editingAssetState->parameters)
	{
		if (parameter.name != name || parameter.defaultValue.index() != value.index())
		{
			continue;
		}

		const MaterialAssetParameter candidate{ name, value };

		if (parameter == candidate)
		{
			return;
		}

		parameter.defaultValue = value;

		if (IsPreviewUpdateFailed())
		{
			MarkPreviewUpdatePending();
		}

		return;
	}
}

void MaterialEditState::OverwriteParameterValues(const std::vector<MaterialAssetParameter>& parameters)
{
	if (!m_editingAssetState)
	{
		return;
	}

	m_editingAssetState->parameters.clear();
	m_editingAssetState->parameters.reserve(parameters.size());

	for (const auto& param : parameters)
	{
		m_editingAssetState->parameters.push_back(param);
	}
}
