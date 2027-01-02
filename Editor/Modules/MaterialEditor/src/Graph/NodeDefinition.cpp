#include "NodeDefinition.h"

#include <algorithm>

namespace graph
{

namespace
{

//----------------------------------------------------------------------------
// Node definitions for the material graph.
//----------------------------------------------------------------------------
const NodeDefinition k_definitions[] =
{
	//-----------------------------
	// Constants
	//-----------------------------
	{
		.name = "Constant Float",
		.type = NodeType::ConstantFloat,
		.category = "Constant",
		.inputs = {},
		.outputs = {
			{ "Value", ValueType::Float, 0.0f }
		}
	},
	{
		.name = "Constant Float2",
		.type = NodeType::ConstantFloat2,
		.category = "Constant",
		.inputs = {},
		.outputs = {
			{ "Value", ValueType::Float2, Vector2(0.0f, 0.0f) }
		}
	},
	{
		.name = "Constant Float3",
		.type = NodeType::ConstantFloat3,
		.category = "Constant",
		.inputs = {},
		.outputs = {
			{ "Value", ValueType::Float3, Vector3(0.0f, 0.0f, 0.0f) }
		}
	},
	{
		.name = "Constant Float4",
		.type = NodeType::ConstantFloat4,
		.category = "Constant",
		.inputs = {},
		.outputs = {
			{ "Value", ValueType::Float4, Vector4(0.0f, 0.0f, 0.0f, 0.0f) }
		}
	},
	//-----------------------------
	// Math operations
	//-----------------------------
	{
		.name = "Add",
		.type = NodeType::Add,
		.category = "Math",
		.inputs = {
			{ "A", ValueType::Float },
			{ "B", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Subtract",
		.type = NodeType::Subtract,
		.category = "Math",
		.inputs = {
			{ "A", ValueType::Float },
			{ "B", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Multiply",
		.type = NodeType::Multiply,
		.category = "Math",
		.inputs = {
			{ "A", ValueType::Float },
			{ "B", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Divide",
		.type = NodeType::Divide,
		.category = "Math",
		.inputs = {
			{ "A", ValueType::Float },
			{ "B", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Modulo",
		.type = NodeType::Modulo,
		.category = "Math",
		.inputs = {
			{ "A", ValueType::Float },
			{ "B", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Saturate",
		.type = NodeType::Saturate,
		.category = "Math",
		.inputs = {
			{ "Value", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	{
		.name = "Clamp",
		.type = NodeType::Clamp,
		.category = "Math",
		.inputs = {
			{ "Value", ValueType::Float },
			{ "Min", ValueType::Float },
			{ "Max", ValueType::Float }
		},
		.outputs = {
			{ "Result", ValueType::Float }
		}
	},
	//-----------------------------
	// Others
	//-----------------------------
	{
		.name = "Material Output",
		.type = NodeType::MaterialOutput,
		.category = "Output",
		.inputs = {
			{ "Base Color", ValueType::Float4, Vector4(1.0f, 1.0f, 1.0f, 1.0f) },
			{ "Metallic", ValueType::Float, 0.0f },
			{ "Roughness", ValueType::Float, 1.0f }
		},
		.outputs = {}
	}
};

}

std::span<const NodeDefinition> GetNodeDefinitions()
{
	return k_definitions;
}

const NodeDefinition* FindNodeDefinition(NodeType type)
{
	const auto definitions = GetNodeDefinitions();

	const auto it = std::ranges::find(
		definitions,
		type,
		&NodeDefinition::type);

	return it != definitions.end() ? &*it : nullptr;
}

}