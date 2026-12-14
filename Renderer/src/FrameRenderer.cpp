#include "FrameRenderer.h"
#include "FrameDrawContext.h"
#include "Failure.h"
#include "SceneOutputResources.h"
#include "Graph/RenderPassContext.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rendering
{

PassRecordingInputs MakePassRecordingInputs(const FrameRenderData& frame, const PlannedPass& pass)
{
	PassRecordingInputs inputs;
	inputs.view = &pass.renderView;
	inputs.billboardSource = &frame.views[pass.sourceViewIndex];
	inputs.shadow = pass.shadow;
	inputs.viewId = pass.renderView.id;
	inputs.passName = pass.name;
	return inputs;
}

PassRecordingInputs MakeShadowRecordingInputs(
	const FrameRenderData& frame,
	const PlannedPass& pass,
	const PlannedShadowView& shadowView)
{
	PassRecordingInputs inputs = MakePassRecordingInputs(frame, pass);
	inputs.view = &shadowView.renderView;
	inputs.shadowPass = true;
	inputs.extentOverride = shadowView.extent;

	return inputs;
}

bool SameViewOutput(const ViewOutput& left, const ViewOutput& right) noexcept
{
	if (left.index() != right.index())
	{
		return false;
	}

	if (const auto* window = std::get_if<WindowOutputHandle>(&left))
	{
		return window->value == std::get<WindowOutputHandle>(right).value;
	}

	return std::get<RenderTargetTextureHandle>(left) == std::get<RenderTargetTextureHandle>(right);
}

// Frame-local View IDs must be unique; referenced target IDs must exist.
// Only one Scene may clear/write each color output, making Depth and clear ordering unambiguous.
// Overlay may later load that output without introducing another Scene Depth owner.
Result ValidateViewStructure(const FrameRenderData& frame)
{
	for (std::size_t index = 0; index < frame.views.size(); ++index)
	{
		const auto& view = frame.views[index];

		if (view.kind != ViewKind::Scene && view.kind != ViewKind::Overlay)
		{
			return detail::Fail("Submit: invalid View kind.");
		}

		// Compare with previous checked Views.
		for (std::size_t previous = 0; previous < index; ++previous)
		{
			const auto& other = frame.views[previous];

			// Duplicated views are not allowed.
			if (view.id == other.id)
			{
				return detail::Fail("Submit: View IDs must be unique within a Frame.");
			}

			// Multiple scene Views are not allowed.
			const bool bothScene = view.kind == ViewKind::Scene && other.kind == ViewKind::Scene;

			if (bothScene && SameViewOutput(view.output, other.output))
			{
				return detail::Fail("Submit: only one Scene View may write each output.");
			}
		}

		for (float component : view.clearColor)
		{
			if (!std::isfinite(component))
			{
				return detail::Fail("Submit: clear color must be finite.");
			}
		}
	}

	// Auxiliary source IDs must refer to normal Views, so a recursive source
	// graph cannot be expressed. The array supplies order within each source.
	for (std::size_t passIndex = 0; passIndex < frame.auxiliaryPasses.size(); ++passIndex)
	{
		const AuxiliaryPass& pass = frame.auxiliaryPasses[passIndex];
		const auto source = std::find_if(
			frame.views.begin(), frame.views.end(),
			[&pass](const RenderView& view) { return view.id == pass.sourceViewId; });

		if (source == frame.views.end())
		{
			return detail::Fail("Auxiliary source View does not exist.");
		}

		const bool sceneStage = source->kind == ViewKind::Scene && pass.stage == AuxiliaryStage::BeforeDisplayTransform;
		const bool overlayStage = source->kind == ViewKind::Overlay && pass.stage == AuxiliaryStage::AfterOverlay;

		if (!sceneStage && !overlayStage)
		{
			return detail::Fail("Auxiliary insertion stage does not match its source View.");
		}

		if (pass.useSourceDepth && source->kind != ViewKind::Scene)
		{
			return detail::Fail("Overlay source has no Depth attachment to Load.");
		}

		if (pass.colorLoad != AuxiliaryColorLoad::Clear && pass.colorLoad != AuxiliaryColorLoad::Load)
		{
			return detail::Fail("Unknown auxiliary color load operation.");
		}

		const bool ordinaryCollision = std::any_of(
			frame.views.begin(), frame.views.end(),
			[&pass](const RenderView& view) { return view.id == pass.id; });

		if (ordinaryCollision)
		{
			return detail::Fail("Auxiliary IDs must be distinct from normal View IDs.");
		}

		for (std::size_t previous = 0; previous < passIndex; ++previous)
		{
			if (frame.auxiliaryPasses[previous].id == pass.id)
			{
				return detail::Fail("Duplicate auxiliary Pass ID.");
			}
		}

		for (float channel : pass.clearColor)
		{
			if (!std::isfinite(channel))
			{
				return detail::Fail("Auxiliary clear color must be finite.");
			}
		}

		for (const AuxiliaryDraw& draw : pass.draws)
		{
			if (draw.objectIndex >= frame.objects.size())
			{
				return detail::Fail("Auxiliary Draw references an out-of-range original Object index.");
			}
		}
	}

	for (const auto& object : frame.objects)
	{
		for (ViewId targetId : object.targetViews)
		{
			const bool exists = std::any_of(frame.views.begin(), frame.views.end(),
											[targetId](const RenderView& view) { return view.id == targetId; });
			const bool auxiliaryExists =
				std::any_of(frame.auxiliaryPasses.begin(), frame.auxiliaryPasses.end(),
							[targetId](const AuxiliaryPass& pass) { return pass.id == targetId; });

			if (!exists && !auxiliaryExists)
			{
				return detail::Fail("Submit: Object references an unknown View ID.");
			}
		}
	}

	return {};
}

// Classify using the final Pipeline's blend mode after View overrides.
// Opaque draws preserve source order; transparent draws sort by Camera-space z back-to-front.
// Stable sort keeps submission order for equal depth. Overlay deliberately bypasses this Scene ordering.
Result FrameRenderer::SelectViewDraws(
	const FrameRenderData& frame, const PassRecordingInputs& pass,
	detail::FrameDrawContext& context, detail::RenderList& indices) const
{
	const RenderView& view = *pass.view;
	detail::RenderList available;
	Result result = context.SelectAvailableDraws(view.drawSettings, available, pass);

	if (!result.IsSuccess())
	{
		return result;
	}

	if (view.kind == ViewKind::Overlay)
	{
		indices = std::move(available);
		return {};
	}

	detail::RenderList opaque;
	detail::RenderList transparent;

	for (std::size_t objectIndex : available)
	{
		if (context.UsesAlphaBlending(objectIndex, view.drawSettings, pass))
		{
			transparent.push_back(objectIndex);
		}
		else
		{
			opaque.push_back(objectIndex);
		}
	}

	// Use the View matrix, not world Z or another View's Camera.
	// This is Object-origin sorting, not a general solution for intersecting transparent triangles.
	std::stable_sort(
		transparent.begin(), transparent.end(),
		[&frame, &view](std::size_t left, std::size_t right)
		{
			const auto leftPosition = frame.objects[left].world.GetTranslation();
			const auto rightPosition = frame.objects[right].world.GetTranslation();
			return view.view.TransformPoint(leftPosition).z > view.view.TransformPoint(rightPosition).z;
		});

	opaque.insert(opaque.end(), transparent.begin(), transparent.end());
	indices = std::move(opaque);

	return {};
}

namespace
{

Result ReserveInternalId(const FrameRenderData& frame, const std::vector<PlannedPass>& lists, ViewId& output)
{
	ViewId candidate = (std::numeric_limits<ViewId>::max)();

	for (;;)
	{
		const bool ordinaryUse = std::any_of(
			frame.views.begin(), frame.views.end(),
			[candidate](const RenderView& view)
			{
				return view.id == candidate;
			});

		const bool auxiliaryUse = std::any_of(
			frame.auxiliaryPasses.begin(), frame.auxiliaryPasses.end(),
			[candidate](const AuxiliaryPass& pass)
			{
				return pass.id == candidate;
			});

		const bool internalUse = std::any_of(
			lists.begin(), lists.end(),
			[candidate](const PlannedPass& list)
			{
				return list.renderView.id == candidate;
			});

		if (!ordinaryUse && !auxiliaryUse && !internalUse)
		{
			output = candidate;
			return {};
		}

		if (candidate == 0)
		{
			return detail::Fail("No Frame-local ID remains for the private display transform.");
		}

		--candidate;
	}
}

RenderView MakeShadowView(const RenderView& source, const DirectionalLight& light, RenderTargetTextureHandle hdrOutput)
{
	Vector3 direction;
	direction.x = light.lightDirection[0];
	direction.y = light.lightDirection[1];
	direction.z = light.lightDirection[2];
	direction = direction.Normalized();

	Vector3 up = Vector3::Up();

	if (std::abs(direction.Dot(up)) > 0.95f)
	{
		up = Vector3::Right();
	}

	const Vector3 eye = source.cameraPosition - direction * 80.0f;

	RenderView shadow = source;
	shadow.output = hdrOutput; // Only an extent lookup; the Pass writes Depth only.
	shadow.view = Matrix4x4::CreateLookAt(eye, source.cameraPosition, up);
	shadow.projection = Matrix4x4::CreateOrthographic(40, 40, 0.1f, 400);
	shadow.cameraPosition = eye;

	shadow.viewport.reset();

	return shadow;
}

DrawSettings MakeAuxiliaryDrawSettings(const AuxiliaryPass& pass, const AuxiliaryDraw& draw)
{
	DrawSettings settings;
	settings.materialOverride = draw.materialOverride;
	settings.pipelineOverride = draw.pipelineOverride;
	settings.passParameters = draw.passParameters;
	settings.passShader = pass.passShader;

	if (!pass.useSourceDepth)
	{
		settings.depthOverride = DepthMode::Disabled;
	}

	return settings;
}

DrawSettings MakeViewDrawSettings(const RenderView& view)
{
	DrawSettings settings = view.drawSettings;

	if (view.kind == ViewKind::Overlay)
	{
		settings.depthOverride = DepthMode::Disabled;
	}

	return settings;
}

DrawSettings MakeShadowDrawSettings(const FrameRenderData& frame, const RenderView& source)
{
	DrawSettings settings;
	settings.passShader = frame.shadowPassShader;

	if (settings.passShader == PassShaderHandle{})
	{
		settings.depthOverride = source.drawSettings.depthOverride;
	}
	else
	{
		settings.depthOverride = DepthMode::ReadWrite;
	}

	return settings;
}

Result AppendShadowView(
	const FrameRenderData& frame,
	detail::FrameDrawContext& context,
	PlannedPass& pass,
	const RenderView& view,
	backend::DepthTexture& depth,
	std::uint32_t slice)
{
	PlannedShadowView shadow;
	shadow.renderView = view;
	shadow.depth = &depth;
	shadow.slice = slice;

	const auto description = depth.Resource()->GetDesc();
	shadow.extent.width = static_cast<std::uint32_t>(description.Width);
	shadow.extent.height = static_cast<std::uint32_t>(description.Height);

	const auto inputs = MakeShadowRecordingInputs(frame, pass, shadow);

	// Select the objects that can be drawn in this ShadowView.
	detail::RenderList objects;
	const Result selected = context.SelectAvailableDraws(view.drawSettings, objects, inputs);

	if (!selected.IsSuccess())
	{
		return selected;
	}

	// Collect only the objects that can be prepared for this ShadowView.
	for (std::size_t index : objects)
	{
		PlannedDraw draw;
		draw.objectIndex = index;
		draw.settings = view.drawSettings;
		shadow.draws.push_back(draw);
	}

	pass.shadowViews.push_back(std::move(shadow));

	return {};
}

Result AppendAuxiliaryPasses(
	FrameRenderData& frame,
	detail::FrameDrawContext& context,
	std::size_t viewIndex,
	detail::SceneOutputImages* images,
	const ShadowInputs& shadow,
	std::vector<PlannedPass>& lists)
{
	const RenderView& source = frame.views[viewIndex];

	for (const AuxiliaryPass& pass : frame.auxiliaryPasses)
	{
		if (pass.sourceViewId != source.id)
		{
			continue;
		}

		PlannedPass auxiliary;
		auxiliary.sourceViewIndex = viewIndex;
		auxiliary.renderView = source;
		auxiliary.renderView.id = pass.id;
		auxiliary.renderView.kind = ViewKind::Overlay;

		DrawSettings auxiliarySettings;
		auxiliary.renderView.drawSettings = auxiliarySettings;

		auxiliary.renderView.clearColor = pass.clearColor;

		if (pass.colorOutput)
		{
			auxiliary.renderView.output = *pass.colorOutput;
		}
		else if (images)
		{
			auxiliary.renderView.output = images->hdrColor;
		}

		auxiliary.name = "Auxiliary[" + std::to_string(pass.id) + "] " + pass.name;
		auxiliary.colorLoad =
			pass.colorLoad == AuxiliaryColorLoad::Load ?
			graph::AttachmentLoadOp::Load : graph::AttachmentLoadOp::Clear;
		
		if (pass.useSourceDepth)
		{
			auxiliary.depthLoad = graph::AttachmentLoadOp::Load;
		}

		auxiliary.shadow.directionalTexture = shadow.directionalTexture;
		auxiliary.shadow.viewProjection = shadow.viewProjection;
		auxiliary.shadow.enabled = shadow.enabled;

		if (pass.useSourceDepth)
		{
			auxiliary.depth = context.SceneDepth(*images);
		}

		// A borrowed Camera/Viewport/Depth is expressed in source pixel
		// coordinates. Reject incompatible auxiliary allocations before
		// Graph import; a color-only Mask must obey the same extent.
		std::uint32_t sourceWidth = 0;
		std::uint32_t sourceHeight = 0;
		std::uint32_t auxiliaryWidth = 0;
		std::uint32_t auxiliaryHeight = 0;
		Result extent = context.GetViewExtent(source, sourceWidth, sourceHeight);

		if (!extent.IsSuccess())
		{
			return extent;
		}

		extent = context.GetViewExtent(auxiliary.renderView, auxiliaryWidth, auxiliaryHeight);

		if (!extent.IsSuccess())
		{
			return extent;
		}

		if (sourceWidth != auxiliaryWidth || sourceHeight != auxiliaryHeight)
		{
			return detail::Fail("Auxiliary output extent must match the borrowed source View.");
		}

		const PassRecordingInputs auxiliaryInputs = MakePassRecordingInputs(frame, auxiliary);

		for (const AuxiliaryDraw& draw : pass.draws)
		{
			const DrawSettings settings = MakeAuxiliaryDrawSettings(pass, draw);

			if (context.SelectExplicitDraw(draw.objectIndex, settings, auxiliaryInputs))
			{
				PlannedDraw planned;
				planned.objectIndex = draw.objectIndex;
				planned.settings = settings;
				auxiliary.draws.push_back(planned);
			}
		}

		lists.push_back(std::move(auxiliary));
	}

	return {};
}

} // namespace

void CollectFrameVariantRequests(
	const FrameRenderData& frame,
	detail::DrawResources& resources,
	std::vector<detail::ShaderVariantRequest>& requests)
{
	const bool hasSpotShadow =
		std::any_of(
			frame.lights.spotLights.begin(), frame.lights.spotLights.end(),
			[](const SpotLight& light)
			{
				return light.castShadows;
			});

	const bool hasShadowLight = frame.lights.directionalLight.has_value() || hasSpotShadow;

	for (const RenderView& view : frame.views)
	{
		const DrawSettings viewSettings = MakeViewDrawSettings(view);
		const DrawSettings shadowSettings = MakeShadowDrawSettings(frame, view);
		const bool hasShadow = view.kind == ViewKind::Scene && hasShadowLight;

		for (const RenderObject& object : frame.objects)
		{
			const bool targetsView =
				object.targetViews.empty() || 
				std::find(object.targetViews.begin(), object.targetViews.end(), view.id)
				!= object.targetViews.end();
			
			if (!targetsView)
			{
				continue;
			}

			resources.CollectVariantRequest(object, viewSettings, requests);

			if (hasShadow && object.castShadow)
			{
				resources.CollectVariantRequest(object, shadowSettings, requests);
			}
		}
	}

	for (const AuxiliaryPass& pass : frame.auxiliaryPasses)
	{
		for (const AuxiliaryDraw& draw : pass.draws)
		{
			if (draw.objectIndex < frame.objects.size())
			{
				const DrawSettings settings = MakeAuxiliaryDrawSettings(pass, draw);
				resources.CollectVariantRequest(frame.objects[draw.objectIndex], settings, requests);
			}
		}
	}
}

Result FrameRenderer::BuildPassPlan(
	FrameRenderData& frame,
	detail::FrameDrawContext& context,
	std::vector<PlannedPass>& plannedPasses) const
{
	//--------------------------------------------------------------------
	// Collect the ShadowViews for each shadow-casting light.
	//--------------------------------------------------------------------
	context.PlanSpotShadowViews();

	//--------------------------------------------------------------------
	// Plan each Scene View in this order:
	// Shadow -> SceneHDR -> Auxiliary -> DisplayTransform.
	//--------------------------------------------------------------------

	for (std::size_t viewIndex = 0; viewIndex < frame.views.size(); ++viewIndex)
	{
		const RenderView& sourceView = frame.views[viewIndex];
		const bool isSceneView = sourceView.kind == ViewKind::Scene;

		// Skip the overlay Views.
		if (!isSceneView)
		{
			continue;
		}

		//--------------------------------------------------------------------
		// 1. Prepare the images required to render the Scene.
		//--------------------------------------------------------------------

		detail::SceneOutputImages* sceneImages = nullptr;
		Result shadowPreparationResult;

		// Prepare the Scene output images and the Shadow depth image if a directional light exists.
		const Result scenePreparationResult = context.PrepareSceneImages(
			sourceView,
			sceneImages,
			shadowPreparationResult);

		if (!scenePreparationResult.IsSuccess())
		{
			return scenePreparationResult;
		}

		//--------------------------------------------------------------------
		// 2. Plan the Shadow pass.
		//--------------------------------------------------------------------
		// Use disabled shadows unless a Shadow pass can be planned.
		// Update the texture and matrix after planning a valid Shadow pass.
		ShadowInputs sceneShadowInputs;
		sceneShadowInputs.directionalTexture = &context.DisabledShadow();	// Initialize the directional shadow texture to a disabled fallback.

		const bool hasDirectionalLight = frame.lights.directionalLight.has_value();
		const bool isShadowPreparationSuccessful = shadowPreparationResult.IsSuccess();
		const bool hasShadowDepthTexture = sceneImages->shadowDepth != nullptr;

		// If the scene has a directional light,
		// the shadow preparation succeeded,
		// and the shadow depth texture is available, then a Shadow pass can be planned.
		const bool canPlanShadowPass =
			hasDirectionalLight &&
			isShadowPreparationSuccessful &&
			hasShadowDepthTexture;

		// Plan the shadow pass for this Scene View.
		PlannedPass shadowPass;
		shadowPass.sourceViewIndex = viewIndex;	// The Scene View that owns this Shadow pass (For applying billboard to shadow draws).
		shadowPass.name = "Shadow[" + std::to_string(sourceView.id) + "]";
		shadowPass.renderView = sourceView;
		shadowPass.shadow.directionalTexture = &context.DisabledShadow();	// Initialize the directional shadow texture to a disabled fallback.
		const auto shadowSettings = MakeShadowDrawSettings(frame, sourceView);

		// Create the ShadowView for the directional light and append it to the shadow pass if possible.
		if (canPlanShadowPass)
		{
			RenderView view = MakeShadowView(sourceView, *frame.lights.directionalLight, sceneImages->hdrColor);
			view.drawSettings = shadowSettings;
			const auto planned = AppendShadowView(frame, context, shadowPass, view, *sceneImages->shadowDepth, 0);
			
			if (!planned.IsSuccess())
			{
				return planned;
			}

			sceneShadowInputs.directionalTexture = sceneImages->shadowDepth.get();
			sceneShadowInputs.viewProjection = view.view * view.projection;
			sceneShadowInputs.enabled = true;
		}

		// ShadowViews for each shadow-casting SpotLight are already collected
		// in FrameDrawContext at the beginning of this function.
		const auto spotViews = context.SpotShadowViews();

		if (!spotViews.empty())
		{
			// Prepare the SpotShadow depth texture for all SpotLights in this Scene View.
			// Reuse the texture if it already exists, or create a new one if it does not.
			const Result prepared = context.PrepareSpotShadowDepth(*sceneImages);
			
			if (prepared.IsSuccess())
			{
				// For each SpotLight shadow, create a ShadowView and append it to the shadow pass.
				for (std::uint32_t slice = 0; slice < spotViews.size(); ++slice)
				{
					// Set all view parameters for the SpotLight shadow.
					const SpotShadowView& spot = spotViews[slice];
					RenderView view = sourceView;	// For the access to the objects drawn in this Scene View.
					view.output = sceneImages->hdrColor;
					view.view = spot.view;	// View is from spot light's position and direction.
					view.projection = spot.projection;	// Determined by the spot light's out cone angle and range.
					view.cameraPosition = frame.lights.spotLights[spot.lightIndex].position;	// Use the spot light's position as the camera position for the shadow view.
					view.viewport.reset();
					view.drawSettings = shadowSettings;

					// Append the SpotLight shadow view to the shadow pass.
					const auto planned =
						AppendShadowView(
							frame,
							context,
							shadowPass,
							view,
							*sceneImages->spotShadowDepth,
							slice);
					
					if (!planned.IsSuccess())
					{
						return planned;
					}
				}

				// Store the SpotLight shadow depth texture in the
				// ShadowInputs for use in the SceneHDR pass.
				sceneShadowInputs.spotTexture = sceneImages->spotShadowDepth.get();
			}
			else if (prepared.failureKind != FailureKind::General)
			{
				return prepared;
			}
			else
			{
				context.ReportViewFailure(sourceView.id, "SpotShadowPrepare", prepared.message);
			}
		}

		// Report any SpotLight shadows that were omitted due to the slice limit or an invalid projection.
		if (context.OmittedSpotShadows() != 0)
		{
			context.ReportViewFailure(
				sourceView.id,
				"SpotShadowPrepare",
				std::to_string(context.OmittedSpotShadows()) +
				" SpotLight shadows omitted because of the four-slice limit or an invalid projection.");
		}

		if (!shadowPass.shadowViews.empty())
		{
			// Add the shadow pass for this Scene View to the plan.
			plannedPasses.push_back(std::move(shadowPass));
		}

		// A Shadow preparation failure is diagnostic; Scene rendering continues.
		if (!isShadowPreparationSuccessful)
		{
			context.ReportViewFailure(
				sourceView.id,
				"ShadowPrepare",
				shadowPreparationResult.message);
		}

		//--------------------------------------------------------------------
		// 3. Plan the SceneHDR pass.
		//--------------------------------------------------------------------

		PlannedPass scenePass;
		scenePass.sourceViewIndex = viewIndex;
		scenePass.name = "SceneHDR[" + std::to_string(sourceView.id) + "]";

		// Preserve the source Camera and draw settings, but render Color to HDR.
		scenePass.renderView = sourceView;
		scenePass.renderView.drawSettings = MakeViewDrawSettings(sourceView);
		scenePass.renderView.output = sceneImages->hdrColor;

		scenePass.colorLoad = graph::AttachmentLoadOp::Clear;
		scenePass.depthLoad = graph::AttachmentLoadOp::Clear;
		scenePass.shadow = sceneShadowInputs;

		const PassRecordingInputs sceneRecordingInputs =
			MakePassRecordingInputs(frame, scenePass);

		detail::RenderList sceneObjectIndices;

		// Place opaque Objects first, followed by transparent Objects back to front.
		const Result sceneSelectionResult = SelectViewDraws(
			frame,
			sceneRecordingInputs,
			context,
			sceneObjectIndices);

		if (!sceneSelectionResult.IsSuccess())
		{
			return sceneSelectionResult;
		}

		for (std::size_t objectIndex : sceneObjectIndices)
		{
			PlannedDraw sceneDraw;
			sceneDraw.objectIndex = objectIndex;
			sceneDraw.settings = scenePass.renderView.drawSettings;

			scenePass.draws.push_back(sceneDraw);
		}

		plannedPasses.push_back(std::move(scenePass));

		//--------------------------------------------------------------------
		// 4. Plan Auxiliary passes associated with this Scene View.
		//--------------------------------------------------------------------

		const Result sceneAuxiliaryResult =
			AppendAuxiliaryPasses(
				frame,
				context,
				viewIndex,
				sceneImages,
				sceneShadowInputs,
				plannedPasses);

		if (!sceneAuxiliaryResult.IsSuccess())
		{
			return sceneAuxiliaryResult;
		}

		//--------------------------------------------------------------------
		// 5. Plan the DisplayTransform pass.
		//--------------------------------------------------------------------

		PlannedPass displayPass;
		displayPass.sourceViewIndex = viewIndex;
		displayPass.name = "DisplayTransform[" + std::to_string(sourceView.id) + "]";

		// Render to the output specified by the source View.
		displayPass.renderView = sourceView;
		displayPass.renderView.kind = ViewKind::Overlay;
		displayPass.colorLoad = graph::AttachmentLoadOp::Clear;
		displayPass.shadow.directionalTexture = &context.DisabledShadow();

		// Convert the entire HDR image without inheriting a partial Viewport.
		displayPass.renderView.viewport.reset();

		DrawSettings displayDrawSettings;
		displayPass.renderView.drawSettings = displayDrawSettings;

		// Use a private ID so the internal Object cannot enter normal Scene selection.
		const Result displayIdReservationResult =
			ReserveInternalId(
				frame,
				plannedPasses,
				displayPass.renderView.id);

		if (!displayIdReservationResult.IsSuccess())
		{
			return displayIdReservationResult;
		}

		// Draw a fullscreen triangle using the Display Material.
		ProceduralGeometry fullscreenTriangle;
		fullscreenTriangle.vertexCount = 3;

		RenderObject displayObject;
		displayObject.materialBinding.handle = sceneImages->displayMaterial;
		displayObject.procedural = fullscreenTriangle;
		displayObject.targetViews.push_back(displayPass.renderView.id);

		const std::size_t displayObjectIndex = frame.objects.size();
		frame.objects.push_back(std::move(displayObject));

		PlannedDraw displayDraw;
		displayDraw.objectIndex = displayObjectIndex;
		displayDraw.settings = displayPass.renderView.drawSettings;

		displayPass.draws.push_back(displayDraw);

		plannedPasses.push_back(std::move(displayPass));
	}

	//--------------------------------------------------------------------
	// After all Scene Views, plan each Overlay View in this order:
	// Overlay -> Auxiliary.
	//--------------------------------------------------------------------

	for (std::size_t viewIndex = 0; viewIndex < frame.views.size(); ++viewIndex)
	{
		const RenderView& sourceView = frame.views[viewIndex];
		const bool isOverlayView = sourceView.kind == ViewKind::Overlay;

		if (!isOverlayView)
		{
			continue;
		}

		//--------------------------------------------------------------------
		// 6. Plan the Overlay pass.
		//--------------------------------------------------------------------

		PlannedPass overlayPass;
		overlayPass.sourceViewIndex = viewIndex;
		overlayPass.name = "Overlay[" + std::to_string(sourceView.id) + "]";

		overlayPass.renderView = sourceView;
		overlayPass.renderView.drawSettings = MakeViewDrawSettings(sourceView);
		overlayPass.shadow.directionalTexture = &context.DisabledShadow();

		// Preserve existing contents if a previous pass writes to this output.
		bool hasPreviousColorOutput = false;

		for (const PlannedPass& previousPass : plannedPasses)
		{
			const bool hasColorAttachment =
				previousPass.colorLoad.has_value();

			if (!hasColorAttachment)
			{
				continue;
			}

			const bool writesToSameOutput = SameViewOutput(
				previousPass.renderView.output,
				sourceView.output);

			if (writesToSameOutput)
			{
				hasPreviousColorOutput = true;
				break;
			}

		}

		overlayPass.colorLoad = graph::AttachmentLoadOp::Clear;

		if (hasPreviousColorOutput)
		{
			overlayPass.colorLoad = graph::AttachmentLoadOp::Load;
		}

		const PassRecordingInputs overlayRecordingInputs = MakePassRecordingInputs(frame, overlayPass);

		detail::RenderList overlayObjectIndices;

		// SelectViewDraws preserves input order without sorting Overlay Objects.
		const Result overlaySelectionResult =
			SelectViewDraws(
				frame,
				overlayRecordingInputs,
				context,
				overlayObjectIndices);

		if (!overlaySelectionResult.IsSuccess())
		{
			return overlaySelectionResult;
		}

		for (std::size_t objectIndex : overlayObjectIndices)
		{
			PlannedDraw overlayDraw;
			overlayDraw.objectIndex = objectIndex;
			overlayDraw.settings = overlayPass.renderView.drawSettings;

			overlayPass.draws.push_back(overlayDraw);
		}

		const ShadowInputs overlayShadowInputs = overlayPass.shadow;

		plannedPasses.push_back(std::move(overlayPass));

		//--------------------------------------------------------------------
		// 7. Plan Auxiliary passes associated with this Overlay View.
		//--------------------------------------------------------------------

		detail::SceneOutputImages* overlaySceneImages = nullptr;

		const Result overlayAuxiliaryResult =
			AppendAuxiliaryPasses(
				frame,
				context,
				viewIndex,
				overlaySceneImages,
				overlayShadowInputs,
				plannedPasses);

		if (!overlayAuxiliaryResult.IsSuccess())
		{
			return overlayAuxiliaryResult;
		}

	}

	return {};
}

Result FrameRenderer::AddStepPass(
	const FrameRenderData& frame,
	const PlannedPass& list,
	detail::FrameDrawContext& context,
	graph::RenderGraph& graph) const
{
	graph::ViewTargets targets;
	Result result;

	if (list.colorLoad.has_value())
	{
		result = context.PrepareViewTargets(list.renderView, targets);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	if (list.depth)
	{
		result = context.ImportDepth(*list.depth, targets.depth);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	graph::RenderPassBuilder builder;
	result = builder.SetName(list.name);

	if (!result.IsSuccess())
	{
		return result;
	}

	if (list.colorLoad.has_value())
	{
		graph::ColorAttachment color;
		color.texture = targets.color;
		color.loadOp = *list.colorLoad;
		color.clearColor = list.renderView.clearColor;
		result = builder.ColorOutput(color);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	const bool includesDepth = list.depthLoad.has_value();

	if (includesDepth)
	{
		graph::DepthAttachment depth;
		depth.texture = targets.depth;
		depth.loadOp = *list.depthLoad;
		depth.clearDepth = 1;
		result = builder.DepthOutput(depth);

		if (!result.IsSuccess())
		{
			return result;
		}
	}

	std::vector<graph::GraphTextureHandle> shadowTargets;
	shadowTargets.reserve(list.shadowViews.size());

	for (const PlannedShadowView& view : list.shadowViews)
	{
		// Import the depth texture for each shadow view into the graph
		graph::GraphTextureHandle target;
		result = context.ImportDepth(*view.depth, target);

		if (!result.IsSuccess())
		{
			return result;
		}

		if (std::find(shadowTargets.begin(), shadowTargets.end(), target) == shadowTargets.end())
		{
			// Declare this shadow depth texture as a cleared depth output for the graph pass.
			result = builder.ClearedDepthOutput(target);

			if (!result.IsSuccess())
			{
				return result;
			}
		}

		shadowTargets.push_back(target);
	}

	result = ForEachPassDrawList(frame, list,
		[&](const PassRecordingInputs& recording, const std::vector<PlannedDraw>& draws)
		{
			return context.DeclareDrawResources(builder, draws, recording);
		});

	if (!result.IsSuccess())
	{
		return result;
	}

	// The frame plan and its resource owners outlive graph execution.
	result = builder.SetExecute(
		[&frame, &list, &context, shadowTargets = std::move(shadowTargets)](graph::RenderPassContext& pass)
		{
			if (shadowTargets.empty())
			{
				const auto recording = MakePassRecordingInputs(frame, list);
				return context.RecordPass(pass, recording, list.draws);
			}

			for (std::size_t index = 0; index < shadowTargets.size(); ++index)
			{
				const auto& view = list.shadowViews[index];
				const Result selected = pass.SelectDepthSlice(shadowTargets[index], view.slice);
				if (!selected.IsSuccess())
				{
					return selected;
				}

				const auto recording = MakeShadowRecordingInputs(frame, list, view);
				const Result recorded = context.RecordPass(pass, recording, view.draws);
				if (!recorded.IsSuccess())
				{
					return recorded;
				}
			}

			return Result{};
		});

	if (!result.IsSuccess())
	{
		return result;
	}

	std::optional<graph::RenderPass> pass;
	result = std::move(builder).Build(pass);

	if (!result.IsSuccess())
	{
		return result;
	}

	return graph.AddPass(std::move(*pass));
}

Result FrameRenderer::BuildRenderPasses(
	const FrameRenderData& frame,
	detail::FrameDrawContext& context,
	const std::vector<PlannedPass>& lists,
	graph::RenderGraph& graph) const
{
	// A known current-frame clear supplies a valid binding for disabled shadows.
	// A graph execution/submission failure still aborts the Frame as a whole.
	graph::GraphTextureHandle disabledShadow;
	Result result = context.ImportDepth(context.DisabledShadow(), disabledShadow);

	if (!result.IsSuccess())
	{
		return result;
	}

	graph::GraphTextureHandle disabledSpotShadow;
	result = context.ImportDepth(context.DisabledSpotShadow(), disabledSpotShadow);
	if (!result.IsSuccess())
	{
		return result;
	}

	graph::RenderPassBuilder disabledBuilder;
	result = disabledBuilder.SetName("InitializeDisabledShadow");

	if (result.IsSuccess())
	{
		result = disabledBuilder.ClearedDepthOutput(disabledShadow);
	}

	if (result.IsSuccess())
	{
		result = disabledBuilder.ClearedDepthOutput(disabledSpotShadow);
	}

	if (result.IsSuccess())
	{
		result = disabledBuilder.SetExecute([](graph::RenderPassContext&) { return Result{}; });
	}

	if (!result.IsSuccess())
	{
		return result;
	}

	std::optional<graph::RenderPass> disabledPass;
	result = std::move(disabledBuilder).Build(disabledPass);

	if (!result.IsSuccess())
	{
		return result;
	}

	result = graph.AddPass(std::move(*disabledPass));

	if (!result.IsSuccess())
	{
		return result;
	}

	std::vector<RenderTargetTextureHandle> producers;

	for (const PlannedPass& list : lists)
	{
		result = ForEachPassDrawList(frame, list,
			[&](const PassRecordingInputs& inputs, const std::vector<PlannedDraw>& draws)
			{
				return context.CheckOutputReadOrder(draws, inputs, producers);
			});

		if (!result.IsSuccess())
		{
			return result;
		}

		result = AddStepPass(frame, list, context, graph);

		if (!result.IsSuccess())
		{
			return result;
		}

		if (list.colorLoad.has_value())
		{
			if (const auto* target = std::get_if<RenderTargetTextureHandle>(&list.renderView.output))
			{
				producers.push_back(*target);
			}
		}
	}

	return {};
}

} // namespace rendering
