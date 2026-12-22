#pragma once

#include "Core/EditorCallbacks.h"

#include <functional>

struct MaterialAsset;
class AssetManager;

class DetailsPanel
{
public:
	DetailsPanel() = default;
	~DetailsPanel() = default;

	void Render(
		const DetailsPanelCallbacks& callbacks,
		const MaterialAsset* asset,
		const AssetManager& assetManager);

private:

};
