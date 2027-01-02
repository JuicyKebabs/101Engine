#pragma once

#include "GraphValue.h"
#include "GraphNodeTypes.h"

#include <cstdint>
#include <limits>
#include <string>
#include <optional>
#include <vector>
#include <concepts>

//----------------------------------------------------------------------------
// GraphContents.h
// Defines the contents of a material graph, including nodes, pins and links.
//----------------------------------------------------------------------------

namespace graph
{

//-------------------------------------------------------------------------------
// ID for managing graph contents (nodes, pins, links).
// Each content type has its own ID type, which is a wrapper around RawContentId.
//-------------------------------------------------------------------------------
using RawContentId = std::uint64_t;
constexpr RawContentId InvalidContentId = std::numeric_limits<RawContentId>::max();

template <typename T>
struct ContentId
{
	RawContentId value = InvalidContentId;

	bool IsValid() const noexcept { return value != InvalidContentId; }

	static ContentId<T> Invalid() noexcept { return {}; }

	bool operator==(const ContentId&) const = default;
};

struct LinkTag;
struct PinTag;
struct NodeTag;

using LinkId = ContentId<LinkTag>;
using PinId = ContentId<PinTag>;
using NodeId = ContentId<NodeTag>;

// Limit the usable typs of ContentId to
// LinkId, PinId, and NodeId using a concept.
template <typename T>
concept ContentIdType =
	std::same_as<T, LinkId> ||
	std::same_as<T, PinId>  ||
	std::same_as<T, NodeId>;

// Hash function for ContentId types to be used in unordered_map.
struct ContentIdHash
{
	template <ContentIdType T>
	std::size_t operator()(const T& id) const noexcept
	{
		return std::hash<RawContentId>{}(id.value);
	}
};

//-------------------------------------------------------------------------------
// Graph content structures.
//-------------------------------------------------------------------------------
template <typename T>
struct Content
{
	using IdType = ContentId<T>;
	IdType id;
};

struct Link : Content<LinkTag>
{
	PinId outputPin;
	PinId inputPin;
};

enum class PinDirection
{
	Input,
	Output
};

struct Pin : Content<PinTag>
{
	NodeId ownerNodeId;
	ValueType type = ValueType::Float;
	std::optional<Value> defaultValue;
};

struct Node : Content<NodeTag>
{
	NodeType type = NodeType::ConstantFloat;

	std::vector<PinId> inputs;
	std::vector<PinId> outputs;
};

}