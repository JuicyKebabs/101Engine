#include "MaterialGraph.h"
#include "NodeDefinition.h"

#include <algorithm>
#include <utility>

graph::NodeId MaterialGraph::CreateNode(graph::NodeType type)
{
	const auto* definition = graph::FindNodeDefinition(type);

	if (!definition)
	{
		return graph::NodeId::Invalid();
	}

	graph::Node node;
	node.id = AllocateId<graph::NodeId>();
	node.type = type;

	const auto id = node.id;

	if (!m_nodeStorage.Insert(std::move(node)))
	{
		return graph::NodeId::Invalid();
	}

	// Construct the input and output pins based on the node definition.
	// Rollback node creation if any pin creation fails.
	try
	{
		for (const auto& pin : definition->inputs)
		{
			if (!CreatePin(
				id,
				graph::PinDirection::Input,
				pin.type,
				pin.defaultValue).IsValid())
			{
				RemoveNode(id);
				return {};
			}
		}

		for (const auto& pin : definition->outputs)
		{
			if (!CreatePin(
				id,
				graph::PinDirection::Output,
				pin.type,
				pin.defaultValue).IsValid())
			{
				RemoveNode(id);
				return {};
			}
		}
	}
	catch (...)
	{
		RemoveNode(id);
		throw;
	}

	return id;
}

graph::PinId MaterialGraph::CreatePin(
	graph::NodeId ownerNodeId,
	graph::PinDirection direction,
	graph::ValueType type,
	std::optional<graph::Value> defaultValue = std::nullopt)
{
	auto* ownerNode = m_nodeStorage.Find(ownerNodeId);

	if (!ownerNode)
	{
		return graph::PinId::Invalid();
	}

	graph::Pin pin;
	pin.id = AllocateId<graph::PinId>();
	pin.ownerNodeId = ownerNodeId;
	pin.type = type;
	pin.defaultValue = std::move(defaultValue);

	auto id = pin.id;

	// Add to the pins list in the owner node.
	auto& pins =
		direction == graph::PinDirection::Input
		? ownerNode->inputs : ownerNode->outputs;

	pins.push_back(id);

	try
	{
		if (!m_pinStorage.Insert(std::move(pin)))
		{
			pins.pop_back();	// Rollback the addition to the owner node's pin list if insertion fails.
			return graph::PinId::Invalid();
		}
	}
	catch (...)
	{
		pins.pop_back();
		throw;
	}

	return id;
}

graph::LinkId MaterialGraph::CreateLink(graph::PinId outputPin, graph::PinId inputPin)
{
	const auto* output = FindPin(outputPin);
	const auto* input = FindPin(inputPin);

	// Validate existence of the pins.
	if (!output || !input)
	{
		return graph::LinkId::Invalid();
	}

	// Prevent connections within the same node.
	if (output->ownerNodeId == input->ownerNodeId)
	{
		return graph::LinkId::Invalid();
	}

	const auto* outputNode = FindNode(output->ownerNodeId);
	const auto* inputNode = FindNode(input->ownerNodeId);

	// Validate existence of the nodes.
	if (!outputNode || !inputNode)
	{
		return graph::LinkId::Invalid();
	}

	// Validate pin directions.
	if (std::ranges::find(outputNode->outputs, outputPin) == outputNode->outputs.end())
	{
		return graph::LinkId::Invalid();
	}

	if (std::ranges::find(inputNode->inputs, inputPin) == inputNode->inputs.end())
	{
		return graph::LinkId::Invalid();
	}

	// Validate value types.
	if (output->type != input->type)
	{
		return graph::LinkId::Invalid();
	}

	// An input pin can have only one incoming link.
	// (An output pin can have multiple outgoing links.)
	for (const auto& link : GetLinks())
	{
		if (link.inputPin == inputPin)
		{
			return graph::LinkId::Invalid();
		}
	}

	// Create and register the link.
	graph::Link link;
	link.id = AllocateId<graph::LinkId>();
	link.outputPin = outputPin;
	link.inputPin = inputPin;

	const auto id = link.id;

	if (!m_linkStorage.Insert(std::move(link)))
	{
		return graph::LinkId::Invalid();
	}

	return id;
}

bool MaterialGraph::RemoveNode(graph::NodeId id)
{
	auto* node = FindNode(id);

	if (!node)
	{
		return false;
	}

	// Remove all input pins.
	while (!node->inputs.empty())
	{
		if (!RemovePin(node->inputs.back()))
		{
			return false;
		}
	}

	// Remove all output pins.
	while (!node->outputs.empty())
	{
		if (!RemovePin(node->outputs.back()))
		{
			return false;
		}
	}

	return m_nodeStorage.Remove(id);
}

bool MaterialGraph::RemovePin(graph::PinId id)
{
	const auto* pin = FindPin(id);

	if (!pin)
	{
		return false;
	}

	auto* ownerNode = FindNode(pin->ownerNodeId);

	if (!ownerNode)
	{
		return false;
	}

	// Remove all connected links to given pin.
	// Iterate in reverse because remove operation uses the Swap-and-Pop method,
	// which can change the order of elements in the vector.
	for (std::size_t i = GetLinks().size(); i > 0; --i)
	{
		const auto& link = GetLinks()[i - 1];

		if (link.outputPin == id || link.inputPin == id)
		{
			RemoveLink(link.id);
		}
	}

	// Remove the pin ID from its owner node.
	std::erase(ownerNode->inputs, id);
	std::erase(ownerNode->outputs, id);

	// Remove the pin itself.
	return m_pinStorage.Remove(id);
}

bool MaterialGraph::RemoveLink(graph::LinkId id)
{
	return m_linkStorage.Remove(id);
}