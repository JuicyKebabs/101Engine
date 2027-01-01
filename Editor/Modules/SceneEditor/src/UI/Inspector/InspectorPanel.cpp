#include "InspectorPanel.h"
#include "Engine/Scene/ComponentRegistry.h"
#include "Engine/Actor/ActorTag.h"
#include "Engine/Scene/SceneBase.h"
#include "EditorCore/UI/AssetPicker.h"
#include "UI/EditorUI.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

void InspectorPanel::Render(Actor* selectedActor, const InspectorContext& context, const Callbacks& callbacks)
{
	ImGui::Begin("Inspector");

	if (!selectedActor)
	{
		m_propertyEditDiagnostic.clear();
		m_propertyEditDiagnosticActorGuid = {};
		ImGui::Text("No actor selected.");
		ImGui::End();
		return;
	}

	// Basic info
	ImGui::Text("Name: %s", selectedActor->GetName().c_str());

	if (m_propertyEditDiagnosticActorGuid != selectedActor->GetGuid())
	{
		m_propertyEditDiagnostic.clear();
		m_propertyEditDiagnosticActorGuid = {};
	}

	bool readOnly = (context.state == InspectorState::ReadOnly);
	{
		EditorUI::DisabledScope disabledScope(readOnly);
		auto tags = TagRegistry::Get().GetRegisteredTags();
		const TagId currentTag = selectedActor->GetTag();

		if (std::none_of(
			tags.begin(),
			tags.end(),
			[currentTag](const auto& entry) { return entry.first == currentTag; }))
		{
			tags.emplace_back(currentTag, TagRegistry::Get().GetName(currentTag));
		}

		const std::string currentName = TagRegistry::Get().GetName(currentTag);

		if (ImGui::BeginCombo("Tag", currentName.c_str()))
		{
			for (const auto& [tagId, tagName] : tags)
			{
				const bool selected = tagId == currentTag;

				if (ImGui::Selectable(tagName.c_str(), selected) && !selected &&
					callbacks.onChangeActorTag &&
					!callbacks.onChangeActorTag(selectedActor->GetGuid(), tagId))
				{
					m_propertyEditDiagnostic = "The Actor tag edit could not be committed to the active Document.";
					m_propertyEditDiagnosticActorGuid = selectedActor->GetGuid();
				}

				if (selected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}

			ImGui::EndCombo();
		}
	}

	{
		EditorUI::DisabledScope disabledScope(readOnly);
		bool isActive = selectedActor->IsActive();

		if (ImGui::Checkbox("Active", &isActive))
		{
			selectedActor->SetActive(isActive);
		}
	}

	ImGui::Separator();

	if (!m_propertyEditDiagnostic.empty())
	{
		ImGui::PushStyleColor(
			ImGuiCol_Text,
			ImVec4(
				1.0f,
				0.45f,
				0.35f,
				1.0f));
		ImGui::TextWrapped("%s", m_propertyEditDiagnostic.c_str());
		ImGui::PopStyleColor();
		ImGui::Separator();
	}

	std::unordered_map<std::type_index, std::size_t> occurrenceCounts;

	ComponentRemovalRequest removalRequest;

	// Draw each component using the registered drawer functions
	for (auto& component : selectedActor->GetAllComponents())
	{
		if (!component || component->IsDestroyed())
		{
			continue;
		}

		const std::type_index typeId = typeid(*component);
		const std::size_t occurrenceIndex = occurrenceCounts[typeId]++;

		// Draw the component using reflection metadata.
		const bool removeRequested =
			DrawComponent(
				*component,
				occurrenceIndex,
				selectedActor->GetGuid(),
				context,
				callbacks,
				readOnly);

		if (removeRequested)
		{// If the "Remove" button was clicked, prepare a removal request
			const std::string componentName = ComponentRegistry::Get().GetNameByTypeIndex(typeId);

			if (!componentName.empty())
			{
				removalRequest.componentName = componentName;
				removalRequest.occurrenceIndex = occurrenceIndex;
				removalRequest.requested = true;
			}
		}
	}

	// Handle component removal request after the loop to avoid modifying the collection during iteration
	if (removalRequest.requested && callbacks.onRemoveComponent)
	{
		callbacks.onRemoveComponent(
			selectedActor->GetGuid(),
			removalRequest.componentName,
			removalRequest.occurrenceIndex
		);
	}

	ImGui::Separator();

	// Draw the "Add Component" section

	// Buffer to hold the name of the component to be added
	std::string pendingAddComponent;

	{
		EditorUI::DisabledScope addComponentDisabledScope(readOnly);

		if (ImGui::Button("Add Component", ImVec2(-1.0f, 0.0f)))
		{
			ImGui::OpenPopup("AddComponentPopup");
		}
	}

	if (ImGui::BeginPopup("AddComponentPopup"))
	{
		// Get the list of names of all registered components from the ComponentRegistry
		const std::vector<std::string> names = ComponentRegistry::Get().GetRegisteredComponentNames();

		for (const std::string& name : names)
		{
			// Check if the component can be added to the selected actor
			// based on its cardinality and existing components
			const bool canAdd = ComponentRegistry::Get().CanAddToActor(name, selectedActor);

			const bool disabled = readOnly || !canAdd;

			// Disable the following selectable item
			// if the component cannot be added
			ImGui::BeginDisabled(disabled);

			// Draw a selectable item for the component name
			if (ImGui::Selectable(name.c_str()))
			{
				pendingAddComponent = name;
			}

			ImGui::EndDisabled();
		}

		ImGui::EndPopup();
	}

	// If a component was selected to be added, invoke the callback
	if (!pendingAddComponent.empty() && callbacks.onAddComponent)
	{
		callbacks.onAddComponent(selectedActor->GetGuid(), pendingAddComponent);
	}

	ImGui::End();
}

bool InspectorPanel::DrawComponent(
	Component& component,
	std::size_t occurrenceIndex,
	const Guid& actorGuid,
	const InspectorContext& context,
	const Callbacks& callbacks,
	bool readOnly)
{
	const std::type_index typeId = std::type_index(typeid(component));

	// Get the registered name of the component type from the ComponentRegistry
	std::string componentName = ComponentRegistry::Get().GetNameByTypeIndex(typeId);

	// Get the component policy to judge if it can be removed (not unique required)
	const auto policy = ComponentRegistry::Get().GetPolicy(typeId);

	// Flag to indicate if the component can be removed (not unique required)
	const bool removable = policy && policy->cardinality != ComponentCardinality::UniqueRequired;

	if (componentName.empty())
	{
		// If the component name is not registered,
		// use the component's own name or a default
		componentName = component.GetName();

		if (componentName.empty())
		{
			// If the component has no name, show as "Unnamed Component"
			componentName = "Unnamed Component";
		}
	}

	ImGui::PushID(&component); // Ensure unique ID for ImGui

	// Draw a collapsible header for the component
	const bool opened = ImGui::CollapsingHeader(
		componentName.c_str(),
		ImGuiTreeNodeFlags_DefaultOpen |
		ImGuiTreeNodeFlags_AllowOverlap
	);

	// Flag to indicate if the component removal was requested
	bool removeRequested = false;

	// Draw a "Remove" button if the component is removable
	if (removable)
	{
		const float buttonWidth = ImGui::CalcTextSize("Remove").x + ImGui::GetStyle().FramePadding.x * 2.0f;

		ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - buttonWidth);

		// Draw the "Remove" button and set the flag if clicked
		EditorUI::DisabledScope disabledScope(readOnly);

		if (ImGui::SmallButton("Remove"))
		{
			removeRequested = true;
		}
	}

	// Draw the inspector UI for the component if the header is opened
	if (opened)
	{
		const TypeMetadata* metadata = ComponentRegistry::Get().GetMetadata(typeId);

		if (!metadata)
		{
			ImGui::TextDisabled("Reflection metadata is not registered for this component.");
		}
		else
		{
			ReflectionInspectorPolicy inspectorPolicy = ReflectionInspectorPolicy::Editable;

			if (readOnly)
			{
				inspectorPolicy = ReflectionInspectorPolicy::ReadOnly;
			}

			if (ReflectionInspector::BuildRows(*metadata, inspectorPolicy).empty())
			{
				ImGui::TextDisabled("No inspectable properties.");
			}
			else
			{
				ReflectionInspectorCallbacks reflectionCallbacks;
				reflectionCallbacks.onEditBegin = [this](
					const PropertyMetadata&,
					const PropertyValue&)
				{
					m_propertyEditDiagnostic.clear();
					m_propertyEditDiagnosticActorGuid = {};
				};

				SceneBase* editScene = context.scene;
				const Guid editActorGuid = actorGuid;
				const std::size_t editOccurrenceIndex = occurrenceIndex;

				reflectionCallbacks.restoreValue =
					[editScene, editActorGuid, typeId, editOccurrenceIndex](
						const PropertyMetadata& property,
						const PropertyValue& value)
						{
							ComponentPropertyIdentity identity{
								editActorGuid,
								typeId,
								editOccurrenceIndex,
								property.GetPath() };

							return ApplyComponentPropertyValue(editScene, identity, value);
						};

				reflectionCallbacks.onEditCommit =
					[&, typeId](
						const PropertyMetadata& property,
						const PropertyValue& before,
						const PropertyValue& after)
				{
					if (!callbacks.onEditProperty)
					{
						return false;
					}

					return callbacks.onEditProperty(
						ComponentPropertyIdentity{ actorGuid, typeId, occurrenceIndex, property.GetPath() },
						before,
						after);
				};

				ReflectionInspectorServices services;
				services.drawActorReference =
					[&context](
						const char* label,
						const PropertyMetadata&,
						const ActorReference& current,
						ActorReference& selected)
						{
							if (!context.scene)
							{
								return false;
							}

							Actor* currentActor = current.Resolve(*context.scene);
							const char* preview = "<None>";

							if (current.HasValue())
							{
								preview = "<Missing Actor>";

								if (currentActor)
								{
									preview = currentActor->GetName().c_str();
								}
							}

							if (!ImGui::BeginCombo(label, preview))
							{
								return false;
							}

							bool changed = false;

							if (ImGui::Selectable("<None>", !current.HasValue()) && current.HasValue())
							{
								selected.Clear();
								changed = true;
							}

							for (Actor* actor : context.scene->GetAllActors())
							{
								if (!actor)
								{
									continue;
								}

								if (actor->IsDestroyed())
								{
									continue;
								}

								if (actor->GetOwner() != context.scene)
								{
									continue;
								}

								const bool isSelected = current.GetGuid() == actor->GetGuid();
								ImGui::PushID(actor);

								if (ImGui::Selectable(actor->GetName().c_str(), isSelected) && !isSelected)
								{
									selected.Set(actor);
									changed = true;
								}

								ImGui::PopID();
							}

							ImGui::EndCombo();
							return changed;
						};

				services.drawAssetReference =
					[&context](
						const char* label,
						const PropertyMetadata& property,
						const AssetReferenceValue& current,
						AssetReferenceValue& selected)
						{
							if (!context.assetManager)
							{
								return false;
							}

							Guid selectedGuid;
							const bool selectionChanged = AssetPicker::Draw(
								label,
								*context.assetManager,
								property.GetAssetType(),
								current.guid,
								selectedGuid);

							if (!selectionChanged)
							{
								return false;
							}

							// AssetPicker only exposes catalog entries of the requested type, so
							// this is a validated live edit rather than a deferred load value.
							selected = { selectedGuid, property.GetAssetType(), true };
							return true;
						};

				// Preparres the specialized draw function for AnimationClipSlots, which is a custom property type.
				services.drawAnimationClipSlots =
					[this, &context, &actorGuid](const char* label, AnimationClipSlots& value)
					{
						if (!context.assetManager)
						{
							ImGui::TextDisabled("%s: Asset Manager unavailable", label);
							return false;
						}

						ImGui::TextUnformatted(label);
						ImGui::TextDisabled("Press Enter to apply an Alias.");

						const auto aliasExists = [&value](std::string_view alias)
							{
								return std::any_of(
									value.slots.begin(), value.slots.end(),
									[alias](const AnimationClipSlot& slot)
									{
										return slot.alias == alias;
									});
							};

						bool changed = false;
						std::optional<std::size_t> removeIndex;

						for (std::size_t index = 0; index < value.slots.size(); ++index)
						{
							AnimationClipSlot& slot = value.slots[index];
							ImGui::PushID(static_cast<int>(index));

							std::string alias = slot.alias;

							if (ImGui::InputText("Alias", &alias, ImGuiInputTextFlags_EnterReturnsTrue) && alias != slot.alias)
							{
								if (alias.empty() || aliasExists(alias))
								{
									m_propertyEditDiagnostic = "Clip aliases must be nonempty and unique.";
									m_propertyEditDiagnosticActorGuid = actorGuid;
								}
								else
								{
									if (value.defaultSlotAlias == slot.alias)
									{
										value.defaultSlotAlias = alias;
									}

									slot.alias = std::move(alias);
									changed = true;
								}
							}

							Guid selected;

							if (AssetPicker::Draw("Clip", *context.assetManager, AssetType::AnimationClip, slot.clipAssetId, selected))
							{
								slot.clipAssetId = selected;
								changed = true;
							}

							bool initial = value.defaultSlotAlias == slot.alias;

							if (ImGui::Checkbox("Initial Clip", &initial))
							{
								if (initial)
								{
									value.defaultSlotAlias = slot.alias;
								}
								else
								{
									value.defaultSlotAlias.clear();
								}

								changed = true;
							}

							ImGui::SameLine();

							if (ImGui::SmallButton("Remove Slot"))
							{
								removeIndex = index;
							}

							ImGui::PopID();
						}

						if (removeIndex)
						{
							auto removed = value.slots.begin() + static_cast<std::ptrdiff_t>(*removeIndex);

							if (value.defaultSlotAlias == removed->alias)
							{
								value.defaultSlotAlias.clear();
							}

							value.slots.erase(removed);
							changed = true;
						}

						if (ImGui::SmallButton("Add Slot"))
						{
							std::size_t number = 1;
							AnimationClipSlot slot;
							slot.alias = "Clip " + std::to_string(number);

							while (aliasExists(slot.alias))
							{
								++number;
								slot.alias = "Clip " + std::to_string(number);
							}

							value.slots.push_back(std::move(slot));
							changed = true;
						}

						return changed;
					};

				m_reflectionInspector.Draw(
					*metadata,
					typeId,
					&component,
					inspectorPolicy,
					reflectionCallbacks,
					services);

			}
		}
	}

	ImGui::PopID(); // Pop the unique ID for ImGui

	return removeRequested; // Return whether removal was requested
}
