#pragma once

#include "GraphContents.h"

#include <unordered_map>
#include <vector>
#include <utility>
#include <cstddef>
#include <functional>

//---------------------------------------------------------------------------------------
// ContentStorage class
// A generic storage class for graph contents (nodes, pins, links).
// IdType is defined in the every contentn struct automatically by the Content template,
// so we can use it to create a generic storage class for all content types.
//---------------------------------------------------------------------------------------

namespace graph
{

// Concept to constrain the template parameter T
// to be one of the content types (Node, Pin, Link)
template <typename T>
concept ContentType = 
	std::same_as<T, Node> ||
	std::same_as<T, Pin> ||
	std::same_as<T, Link>;

template <ContentType T>
class ContentStorage
{
public:
	using IdType = typename T::IdType;

	bool Insert(T content);
	bool Remove(IdType id);

	T* Find(IdType id);
	const T* Find(IdType id) const;

	bool Contains(IdType id) const;
	void Clear();

	const std::vector<T>& GetContents() const noexcept { return m_contents; }
	std::size_t GetSize() const noexcept { return m_contents.size(); }

private:
	std::unordered_map<IdType, std::size_t, ContentIdHash> m_indexMap;
	std::vector<T> m_contents;
};

}