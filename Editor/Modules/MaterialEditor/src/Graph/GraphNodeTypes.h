#pragma once

//-----------------------------------------------------------------
// GraphNodeTypes.h
// Definitions of node types that can be used in a material graph.
//-----------------------------------------------------------------

namespace graph
{

enum class NodeType
{
	//-----------------------------
	// Constants
	//-----------------------------
	ConstantFloat,
	ConstantFloat2,
	ConstantFloat3,
	ConstantFloat4,

	//-----------------------------
	// Math operations
	//-----------------------------
	Add,
	Subtract,
	Multiply,
	Divide,
	Modulo,
	Saturate,
	Clamp,

	//-----------------------------
	// Others
	//-----------------------------
	MaterialOutput
};

}