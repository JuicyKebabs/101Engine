#pragma once
#include <cstdint>
#include <string_view>
#include <vector>
#include "Component.h"
#include "Engine/Core/Math/Math.h"
#include "Engine/Graphics/RenderData.h"
#include "Renderer/DrawTypes.h"

class Canvas;

//-----------------------------------------------------------------------------------------------------------------------------------------------------------
// RendererComponent class
// Base class for all renderer components in the engine
// In this engine, all renderer components are affected by the Canvas component which is located in the same higher level of the same actor hierarchy.
// So, the base RendererComponent class provides common functionality considering the case of being affected by the Canvas component in the actor hierarchy.
// ----------------------------------------------------------------------------------------------------------------------------------------------------------

enum class RenderSpace
{
	World,	// Renderer operates in world space (3D)
	Screen,	// Renderer operates in screen space (2D)
};

// Common render proxy structure for draw packets (Specific renderer component has this structure with additional fields as needed)
struct CommonRendererProxy
{
	Vector3 position{};								// Position for this draw packet
	Matrix4x4 worldMatrix = {};						// World matrix for this draw packet
	Vector4 color{ 1,1,1,1 };						// Color for rendering
	bool visible = true;							// Visibility flag for this draw packet
	RenderSpace renderSpace = RenderSpace::World;	// Render space for this draw packet (World or Screen)
};

// Base RendererComponent Class (for common rendering properties and functionality)
class RendererComponent : public Component
{
public:
	RendererComponent() = default;
	~RendererComponent() = default;

	// Flush function to be called before rendering
	void Flush() { CheckIfTransformChanged(); }

	// Function to build the sort path for this renderer in the canvas hierarchy
	// Collects the sort order from the root canvas down to this renderer to create a hierarchical sort path
	std::vector<uint32_t> BuildCanvasSortPath() const;

	// Setters
	void SetVisible(bool visible)
	{
		m_isVisible = visible;
		m_isProxyDirty = true;
	}
	void SetColor(const Vector4& color)
	{
		m_color = color;
		m_isProxyDirty = true;
	}
	// Set a runtime override for this component. The last value for each name wins.
	void SetMaterialParameter(std::string_view name, rendering::MaterialValue value);

	virtual void SetGoverningCanvas(Canvas* canvas)
	{
		m_pGoverningCanvas = canvas;
		m_isProxyDirty = true;
	}
	void SetSortOrderInCanvas(uint32_t order)
	{
		m_sortOrderInCanvas = order;
		m_isProxyDirty = true;
	}
	// Shadow intent is an Engine Component value; Renderer defaults false.
	void SetCastShadow(bool value) { m_castShadow = value; }
	bool GetCastShadow() const { return m_castShadow; }
	virtual bool SynchronizeRenderResources() { return true; }

	// Getters
	bool GetVisible() const { return m_isVisible; }
	Vector4 GetColor() const { return m_color; }
	const std::vector<rendering::MaterialParameter>& GetMaterialParameterOverrides() const
	{
		return m_materialParameterOverrides;
	}
	virtual bool IsVisible() const;
	virtual bool IsConfigured() const { return false; }	// Check if the renderer has been configured with necessary resources
	Canvas* GetGoverningCanvas() const { return m_pGoverningCanvas; }
	uint32_t GetSortOrderInCanvas() const { return m_sortOrderInCanvas; }

	RenderSpace GetRenderSpace() const;

protected:
	Vector4 m_color{ 1,1,1,1 };		// Color for rendering (can be used to tint the rendered object)
	bool m_isVisible = true;		// Visibility flag for this renderer

	uint64_t m_transformGeneration = 0;	// Cached generation of the transform to detect changes
	bool m_isProxyDirty = true;			// Flag to indicate if the render proxy needs to be rebuilt due to transform changes

protected:
	// Override functions for component lifecycle
	virtual void OnStartOverride() override = 0;
	virtual void PreUpdateOverride(float deltaTime) override = 0;
	virtual void UpdateOverride(float deltaTime) override = 0;
	virtual void LateUpdateOverride(float deltaTime) override = 0;
	virtual void OnDestroyOverride() override = 0;

	// Function to check if the transform has changed and mark the proxy as dirty if needed
	void CheckIfTransformChanged();

private:
	std::vector<rendering::MaterialParameter> m_materialParameterOverrides;

	// Pointer to the governing Canvas component (if any) for this renderer
	// This is used to determine the rendering pass if this renderer is part of a UI hierarchy
	Canvas* m_pGoverningCanvas = nullptr;

	// Sort order for this renderer (used for sorting in the render queue)
	uint32_t m_sortOrderInCanvas = 0;

	bool m_castShadow = false;

private:
	virtual void OnAttachOverride() = 0;
};
