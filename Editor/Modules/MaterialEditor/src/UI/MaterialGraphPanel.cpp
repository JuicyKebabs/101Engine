#include "MaterialGraphPanel.h"
#include "Graph/MaterialGraph.h"
#include "Graph/NodeDefinition.h"

#include <imgui.h>

#include <algorithm>
#include <utility>

namespace ed = ax::NodeEditor;

void MaterialGraphPanel::Initialize()
{
	if (m_context)
	{
		return;
	}

	ed::Config config;
	config.SettingsFile = nullptr;

	m_context = ed::CreateEditor(&config);

	m_initializeLayout = true;
}

void MaterialGraphPanel::Finalize()
{
	if (m_context)
	{
		ed::DestroyEditor(m_context);
		m_context = nullptr;
	}

	m_links.clear();
	m_nextLinkId = 100;
}

void MaterialGraphPanel::Render(MaterialGraphPanelCallbacks& callbacks, MaterialGraph& graph)
{
	if (!m_context)
	{
		return;
	}

	const bool visible = ImGui::Begin("Material Graph");

	if (visible)
	{
		auto* previousContext = ed::GetCurrentEditor();

		ed::SetCurrentEditor(m_context);

		ed::Begin("MaterialGraphCanvas");

		if (m_initializeLayout)
		{
			ed::SetNodePosition(1, ImVec2(50.0f, 100.0f));
			ed::SetNodePosition(3, ImVec2(350.0f, 100.0f));

			m_initializeLayout = false;
		}

		RenderNodes(graph);
		RenderLinks(graph);

		HandleLinkCreation();
		HandleLinkDeletion();

		ed::End();

		ed::SetCurrentEditor(previousContext);
	}

	ImGui::End();
}

void MaterialGraphPanel::RenderNodes(MaterialGraph& graph)
{
	for (const auto& node : graph.GetNodes())
	{
		RenderNode(graph, node);
	}
}

void MaterialGraphPanel::RenderNode(MaterialGraph& graph, const graph::Node& node)
{
	const auto* definition = graph::FindNodeDefinition(node.type);

	if (!definition)
	{
		return;
	}

	ed::BeginNode(ed::NodeId(node.id.value));
	ImGui::TextUnformatted(definition->name.c_str());

	// Render input pins.
	for (std::size_t i = 0; i < node.inputs.size(); ++i)
	{
		auto* pin = graph.FindPin(node.inputs[i]);

		if (pin)
		{
			RenderPin(
				*pin,
				definition->inputs[i],
				graph::PinDirection::Input);
		}
	}

	// Render output pins.
	for (std::size_t i = 0; i < node.outputs.size(); ++i)
	{
		auto* pin = graph.FindPin(node.outputs[i]);
		if (pin)
		{
			RenderPin(
				*pin,
				definition->outputs[i],
				graph::PinDirection::Output);
		}
	}

	ed::EndNode();
}

void MaterialGraphPanel::RenderLinks(const MaterialGraph& graph)
{
	for (const auto& link : m_links)
	{
		ed::Link(
			link.id,
			link.startPin,
			link.endPin);
	}
}

void MaterialGraphPanel::RenderPin(
	graph::Pin& pin,
	const graph::PinDefinition& definition,
	graph::PinDirection direction)
{
	const auto kind =
		direction == graph::PinDirection::Input ?
		ed::PinKind::Input : ed::PinKind::Output;

	ed::BeginPin(ed::PinId(pin.id.value), kind);

	ImGui::TextUnformatted(definition.name.c_str());

	ed::EndPin();

	if (pin.defaultValue.has_value())
	{
		ImGui::SameLine();
		RenderPinValue(pin);
	}
}

void MaterialGraphPanel::RenderPinValue(graph::Pin& pin)
{
	if (!pin.defaultValue)
	{
		return;
	}

	const auto widgetId = std::to_string(pin.id.value);

	ImGui::PushID(widgetId.c_str());
	ImGui::SetNextItemWidth(100.0f);

	std::visit(
		[](auto& value)
		{
			using T = std::decay_t<decltype(value)>;

			if constexpr (std::is_same_v<T, float>)
			{
				ImGui::DragFloat("##Value", &value, 0.01f);
			}
			else if constexpr (std::is_same_v<T, Vector2>)
			{
				ImGui::DragFloat2("##Value", &value.x, 0.01f);
			}
			else if constexpr (std::is_same_v<T, Vector3>)
			{
				ImGui::DragFloat3("##Value", &value.x, 0.01f);
			}
			else if constexpr (std::is_same_v<T, Vector4>)
			{
				ImGui::DragFloat4("##Value", &value.x, 0.01f);
			}
		},
		*pin.defaultValue);

	ImGui::PopID();
}

void MaterialGraphPanel::HandleLinkCreation()
{
	if (ed::BeginCreate())
	{
		ed::PinId startPin;
		ed::PinId endPin;

		if (ed::QueryNewLink(&startPin, &endPin))
		{
			if (startPin && endPin)
			{
				// Normalize the connection direction.
				if (startPin == ed::PinId(4))
				{
					std::swap(startPin, endPin);
				}

				const bool valid =
					startPin == ed::PinId(2) &&
					endPin == ed::PinId(4) &&
					m_links.empty();

				if (valid)
				{
					if (ed::AcceptNewItem())
					{
						m_links.push_back(
							{
								ed::LinkId(m_nextLinkId++),
								startPin,
								endPin
							});
					}
				}
				else
				{
					ed::RejectNewItem(
						ImColor(255, 64, 64),
						2.0f);
				}
			}
		}
	}

	ed::EndCreate();
}

void MaterialGraphPanel::HandleLinkDeletion()
{
	if (ed::BeginDelete())
	{
		ed::LinkId linkId;

		while (ed::QueryDeletedLink(&linkId))
		{
			if (ed::AcceptDeletedItem())
			{
				std::erase_if(
					m_links,
					[linkId](const Link& link)
					{
						return link.id == linkId;
					});
			}
		}

		// Fixed nodes cannot be deleted.
		ed::NodeId nodeId;

		while (ed::QueryDeletedNode(&nodeId))
		{
			ed::RejectDeletedItem();
		}
	}

	ed::EndDelete();
}