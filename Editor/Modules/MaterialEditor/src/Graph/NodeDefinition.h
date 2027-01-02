#pragma once

#include "GraphNodeTypes.h"
#include "GraphValue.h"

#include <string>
#include <optional>
#include <vector>
#include <span>

namespace graph
{

struct PinDefinition
{
	std::string name;
	ValueType type = ValueType::Float;
	std::optional<Value> defaultValue = std::nullopt;
};

struct NodeDefinition
{
	std::string name;
	NodeType type;
	std::string category;

	std::vector<PinDefinition> inputs;
	std::vector<PinDefinition> outputs;
};

// Returns a pointer to the NodeDefinition for the given NodeType, or nullptr if not found.
const NodeDefinition* FindNodeDefinition(NodeType type);

// Returns a span of all available NodeDefinitions.
std::span<const NodeDefinition> GetNodeDefinitions();

}