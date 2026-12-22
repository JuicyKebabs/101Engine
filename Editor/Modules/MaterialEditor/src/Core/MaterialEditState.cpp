#include "MaterialEditState.h"

#include <utility>

void MaterialEditState::StartNewMaterial(MaterialAsset asset)
{
	m_editingAssetState = std::move(asset);
	m_savedAssetState.reset();
	m_materialAssetPass.clear();
	m_isApplied = false;
}

void MaterialEditState::OpenMaterialAsset(std::filesystem::path path, MaterialAsset asset)
{
	MaterialAsset snapshot = asset;
	m_editingAssetState = std::move(asset);
	MarkSaved(std::move(path), std::move(snapshot));
	m_isApplied = false;
}

void MaterialEditState::MarkSaved(std::filesystem::path path, MaterialAsset snapshot) noexcept
{
	m_materialAssetPass = std::move(path);
	m_savedAssetState = std::move(snapshot);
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
}

void MaterialEditState::SetParameterValue(const std::string& name, const MaterialAssetValue& value)
{
	if (!m_editingAssetState)
	{
		return;
	}

	for (auto& parameter : m_editingAssetState->parameters)
	{
		bool isSameType = std::visit(
			[&](const auto& v) -> bool
			{
				using T = std::decay_t<decltype(v)>;
				return std::holds_alternative<T>(value);
			},
			parameter.defaultValue);

		if (parameter.name == name && isSameType)
		{
			parameter.defaultValue = value;
			return;
		}
	}
}

void MaterialEditState::SetShaderAsset(const Guid& shaderAssetId)
{
	if (!m_editingAssetState || !shaderAssetId.IsValid())
	{
		return;
	}

	m_editingAssetState->shader = shaderAssetId;
}