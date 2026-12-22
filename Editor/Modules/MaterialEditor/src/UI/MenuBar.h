#pragma once
#include "Core/EditorCallbacks.h"

#include <functional>

class MenuBar
{
public:
	MenuBar() = default;
	~MenuBar() = default;

	void Render(const MenuBarCallbacks& callbacks);

private:

};