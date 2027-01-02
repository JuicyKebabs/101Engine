#pragma once

#include "GraphContents.h"
#include "ContentStorage.h"

#include <unordered_map>

//---------------------------------------------------
// MaterialGraph class
// Represents a whole graph of nodes, pins and links
// that can be used to define a material shader.
//---------------------------------------------------

class MaterialGraph
{
public:
	graph::NodeId CreateNode(graph::NodeType type);
	graph::PinId CreatePin(
		graph::NodeId ownerNodeId,
		graph::PinDirection direction,
		graph::ValueType type,
		std::optional<graph::Value> defaultValue = std::nullopt);
	graph::LinkId CreateLink(graph::PinId outputPin, graph::PinId inputPin);
	
	bool RemoveNode(graph::NodeId id);
	bool RemovePin(graph::PinId id);
	bool RemoveLink(graph::LinkId id);

	graph::Node* FindNode(graph::NodeId id) { return m_nodeStorage.Find(id); }
	graph::Pin* FindPin(graph::PinId id) { return m_pinStorage.Find(id); }
	graph::Link* FindLink(graph::LinkId id) { return m_linkStorage.Find(id); }

	const graph::Node* FindNode(graph::NodeId id) const { return m_nodeStorage.Find(id); }
	const graph::Pin* FindPin(graph::PinId id) const { return m_pinStorage.Find(id); }
	const graph::Link* FindLink(graph::LinkId id) const { return m_linkStorage.Find(id); }

	const std::vector<graph::Node>& GetNodes() const noexcept { return m_nodeStorage.GetContents(); }
	const std::vector<graph::Pin>& GetPins() const noexcept { return m_pinStorage.GetContents(); }
	const std::vector<graph::Link>& GetLinks() const noexcept { return m_linkStorage.GetContents(); }

private:
	graph::ContentStorage<graph::Node> m_nodeStorage;
	graph::ContentStorage<graph::Pin> m_pinStorage;
	graph::ContentStorage<graph::Link> m_linkStorage;

	graph::RawContentId m_nextId = 1;

private:
	template<typename IdType>
		requires graph::ContentIdType<IdType>
	IdType AllocateId()
	{
		return IdType{m_nextId++};
	}
};