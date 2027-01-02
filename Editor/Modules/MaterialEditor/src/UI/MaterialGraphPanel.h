#pragma once

#include "Core/EditorCallbacks.h"

#include <imgui_node_editor.h>
#include <vector>
#include <cstdint>

class MaterialGraph;
namespace graph { struct PinDefinition; };

//------------------------------------------------------------------------
// MaterialGraphPanel
// Rendering and managing the material graph editor panel.
// This class is activated only when the editing material is Graph asset.
//------------------------------------------------------------------------

class MaterialGraphPanel
{
public:
	MaterialGraphPanel() = default;

	MaterialGraphPanel(const MaterialGraphPanel&) = delete;
	MaterialGraphPanel& operator=(const MaterialGraphPanel&) = delete;

	void Initialize();
	void Finalize();
	void Render(MaterialGraphPanelCallbacks& callbacks, MaterialGraph& graph);

private:
	struct Link
	{
		ax::NodeEditor::LinkId id;
		ax::NodeEditor::PinId startPin;
		ax::NodeEditor::PinId endPin;
	};

	ax::NodeEditor::EditorContext* m_context = nullptr;

	std::vector<Link> m_links;

	std::uintptr_t m_nextLinkId = 100;
	float m_constantValue = 0.5f;

	bool m_initializeLayout = true;

private:
	void RenderNodes(MaterialGraph& graph);
	void RenderNode(MaterialGraph& graph, const graph::Node& node);

	void RenderPin(
		graph::Pin& pin,
		const graph::PinDefinition& definition,
		graph::PinDirection direction);
	void RenderPinValue(graph::Pin& pin);

	void RenderLinks(const MaterialGraph& graph);

	void HandleLinkCreation();
	void HandleLinkDeletion();
};