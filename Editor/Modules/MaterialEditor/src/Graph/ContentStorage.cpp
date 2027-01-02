#include "ContentStorage.h"

namespace graph
{

template <ContentType T>
bool ContentStorage<T>::Insert(T content)
{
	const auto id = content.id;

	if (Contains(id))
	{
		return false; // Content with the same ID already exists
	}

	auto index = m_contents.size();
	m_contents.push_back(std::move(content));

	try
	{
		m_indexMap.emplace(id, index);
	}
	catch (...)
	{
		m_contents.pop_back(); // Rollback if insertion into the map fails
		throw;
	}

	return true;
}

template <ContentType T>
bool ContentStorage<T>::Remove(IdType id)
{
	const auto it = m_indexMap.find(id);

	if (it == m_indexMap.end())
	{
		return false; // Content with the given ID does not exist
	}

	const auto index = it->second;
	const auto lastIndex = m_contents.size() - 1;

	if (index != lastIndex)
	{
		// Swap the element to be removed with the last element
		std::swap(m_contents[index], m_contents[lastIndex]);

		// Update the index of the swapped element in the map
		m_indexMap[m_contents[index].id] = index;
	}

	m_contents.pop_back();	// Remove the last element (which is now the one we want to remove)
	m_indexMap.erase(it);	// Remove the ID from the index map

	return true;
}

template <ContentType T>
T* ContentStorage<T>::Find(IdType id)
{
	const auto it = m_indexMap.find(id);

	if (it == m_indexMap.end())
	{
		return nullptr;
	}

	return &m_contents[it->second];
}
	
template <ContentType T>
const T* ContentStorage<T>::Find(IdType id) const
{
	const auto it = m_indexMap.find(id);

	if (it == m_indexMap.end())
	{
		return nullptr;
	}

	return &m_contents[it->second];
}

template <ContentType T>
bool ContentStorage<T>::Contains(IdType id) const
{
	return m_indexMap.contains(id);
}

template <ContentType T>
void ContentStorage<T>::Clear()
{
	m_contents.clear();
	m_indexMap.clear();
}

// Specific template instantiations for Node, Pin, and Link
template class ContentStorage<Node>;
template class ContentStorage<Pin>;
template class ContentStorage<Link>;

}