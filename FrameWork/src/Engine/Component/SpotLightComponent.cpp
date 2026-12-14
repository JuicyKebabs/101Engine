#include "SpotLightComponent.h"
#include "Engine/Actor/Actor.h"
#include "Engine/Scene/SceneBase.h"

void SpotLightComponent::OnAttachOverride()
{
	Actor* actor = GetOwner();
	SceneBase* scene = actor ? actor->GetOwner() : nullptr;

	if (scene && !IsDestroyed())
	{
		scene->GetRenderSystem()->Register(this);
	}
}

void SpotLightComponent::OnDetachOverride()
{
	Actor* actor = GetOwner();
	SceneBase* scene = actor ? actor->GetOwner() : nullptr;

	if (scene)
	{
		scene->GetRenderSystem()->Unregister(this);
	}
}
