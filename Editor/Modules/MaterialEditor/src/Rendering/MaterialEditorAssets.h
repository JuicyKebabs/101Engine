#pragma once

#include "Renderer/Renderer.h"
#include "Renderer/LightTypes.h"

class RenderAssetResources;

class MaterialEditorAssets
{
public:
	MaterialEditorAssets() = default;
	MaterialEditorAssets(const MaterialEditorAssets&) = delete;
	MaterialEditorAssets& operator=(const MaterialEditorAssets&) = delete;

	rendering::Result LoadMaterialEditorAssets(
		rendering::Renderer& renderer,
		const RenderAssetResources& sharedAssets);
	void Finalize(rendering::Renderer& renderer) noexcept;

	rendering::GeometryHandle Quad() const noexcept { return m_quad; }
	rendering::GeometryHandle Sphere() const noexcept { return m_sphere; }
	rendering::GeometryHandle Cube() const noexcept { return m_cube; }
	rendering::MaterialHandle DefaultMaterial() const noexcept { return m_defaultMaterial; }

	rendering::DirectionalLight DefaultDirectionalLight() const noexcept
	{
		rendering::DirectionalLight light;
		light.lightDirection = { -0.5f, -1.0f, 0.0f, 0.0f };
		light.lightColor = { 1.0f, 1.0f, 1.0f, 1.0f };
		light.ambient = { 0.15f, 0.15f, 0.15f, 0.0f };
		return light;
	}

private:
	rendering::GeometryHandle m_quad{};
	rendering::GeometryHandle m_sphere{};
	rendering::GeometryHandle m_cube{};
	rendering::MaterialHandle m_defaultMaterial{};
};
