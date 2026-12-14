#pragma once

#include "Renderer/Renderer.h"
#include "RendererAssets/AssetFiles.h"
#include "RendererAssets/MeshShaderVariants.h"
#include <cmath>

#include <array>
#include <filesystem>

namespace sandbox
{

	enum class SkinningPose
	{
		Bind,
		Translation,
		Blend
	};

	struct SkinningDemo
	{
		rendering::GeometryHandle geometry;
		rendering::GeometryHandle floor;
		rendering::TextureHandle texture;
		rendering::GeometryData bounds;
		rendering::assets::MeshShaderVariants shaders;
		std::array<rendering::BufferHandle, 2> palettes{};
		rendering::MaterialHandle material;
		rendering::MaterialHandle floorMaterial;
		float amplitude = 0.24f;
		float alphaCutoff = 0.0f;
	};

	inline rendering::Result UpdateSkinningPose(rendering::Renderer& renderer,
		rendering::BufferHandle palette, SkinningPose pose)
	{
		using namespace rendering;
		std::array matrices{ Matrix4x4::Identity(), Matrix4x4::Identity() };

		if (pose == SkinningPose::Translation)
		{
			const Vector3 translation{ 0.0f, 0.5f, 0.0f };
			matrices[0] = Matrix4x4::CreateTranslation(translation);
		}
		else if (pose == SkinningPose::Blend)
		{
			const Vector3 translation{ 0.0f, 0.45f, 0.0f };
			matrices[1] = Matrix4x4::CreateRotationX(0.85f) * Matrix4x4::CreateTranslation(translation);
		}

		static_assert(sizeof(Matrix4x4) == 64);
		return renderer.UpdateStructuredBuffer(palette, std::as_bytes(std::span(matrices)));
	}

	inline rendering::Result PrepareSkinningDemo(rendering::Renderer& renderer,
		const std::filesystem::path& shaderDirectory, SkinningDemo& demo)
	{
		using namespace rendering;

		Result registered = assets::RegisterMeshShaderVariants(renderer, shaderDirectory / "MeshVariants", demo.shaders);
		if (!registered.IsSuccess())
		{
			return registered;
		}

		// Multiple columns let the wave bend between the two endpoints.
		constexpr std::uint32_t columns = 17;
		std::array<MeshVertex, columns * 2> vertices{};
		std::array<assets::VertexSkinWeight, columns * 2> skinVertices{};
		std::vector<std::uint32_t> meshIndices;
		meshIndices.reserve((columns - 1) * 6);

		for (std::uint32_t column = 0; column < columns; ++column)
		{
			const float fraction = static_cast<float>(column) / (columns - 1);
			for (std::uint32_t row = 0; row < 2; ++row)
			{
				const std::uint32_t vertexIndex = column * 2 + row;
				auto& vertex = vertices[vertexIndex];
				vertex.position = Vector3{(fraction - 0.5f) * 0.64f, row == 0 ? -0.25f : 0.25f, 0.0f};
				vertex.normal.z = 1.0f;
				vertex.uv = Vector2{fraction, 1.0f - static_cast<float>(row)};

				auto& influence = skinVertices[vertexIndex];
				influence.boneIndices[1] = 1;
				influence.boneWeights[1] = fraction * 0.5f;
				influence.boneWeights[0] = 1.0f - influence.boneWeights[1];
			}

			if (column + 1 < columns)
			{
				const std::uint32_t first = column * 2;
				meshIndices.insert(meshIndices.end(), {first, first + 1, first + 3, first, first + 3, first + 2});
			}
		}

		GeometryDesc geometryDesc;
		geometryDesc.vertices = vertices;
		geometryDesc.indices = meshIndices;
		VertexStreamDesc influences;
		influences.slot = assets::kSkinWeightStreamSlot;
		influences.stride = sizeof(assets::VertexSkinWeight);
		influences.bytes = std::as_bytes(std::span(skinVertices));
		geometryDesc.streams = std::span(&influences, 1);
		const auto geometry = renderer.RegisterGeometry(geometryDesc);
		if (!geometry.result.IsSuccess())
		{
			return geometry.result;
		}

		demo.geometry = geometry.handle;
		Result queried = renderer.GetGeometryData(demo.geometry, demo.bounds);
		if (!queried.IsSuccess())
		{
			return queried;
		}

		// A separate receiver makes the cast shadow visible behind the moving meshes.
		std::array<MeshVertex, 4> floorVertices{};
		floorVertices[0].position = Vector3{-3.0f, -0.58f, -2.2f};
		floorVertices[1].position = Vector3{-3.0f, -0.58f, 2.2f};
		floorVertices[2].position = Vector3{3.0f, -0.58f, 2.2f};
		floorVertices[3].position = Vector3{3.0f, -0.58f, -2.2f};
		for (auto& vertex : floorVertices)
		{
			vertex.normal.y = 1.0f;
		}

		GeometryDesc floorDesc;
		floorDesc.vertices = floorVertices;
		const std::array<std::uint32_t, 6> floorIndices{0, 1, 2, 0, 2, 3};
		floorDesc.indices = floorIndices;
		const auto floor = renderer.RegisterGeometry(floorDesc);
		if (!floor.result.IsSuccess())
		{
			return floor.result;
		}
		demo.floor = floor.handle;

		constexpr std::size_t textureExtent = 8;
		std::array<std::byte, textureExtent * textureExtent * 4> pixels;
		pixels.fill(std::byte{255});
		for (std::size_t y = 2; y < 6; ++y)
		{
			for (std::size_t x = 2; x < 6; ++x)
			{
				pixels[(y * textureExtent + x) * 4 + 3] = std::byte{0};
			}
		}

		TextureMipDesc mip;
		mip.pixels = pixels;
		mip.rowPitch = textureExtent * 4;
		TextureDesc textureDesc;
		textureDesc.width = textureExtent;
		textureDesc.height = textureExtent;
		textureDesc.mips = std::span(&mip, 1);
		const auto texture = renderer.RegisterTexture(textureDesc);
		if (!texture.result.IsSuccess())
		{
			return texture.result;
		}

		demo.texture = texture.handle;

		ShaderMaterialDesc materialDesc;
		materialDesc.shader = demo.shaders.wave;
		materialDesc.renderSettings.cull = CullMode::None;

		MaterialParameter baseColor;
		baseColor.name = "BaseColor";
		const Vector4 green{ 0.25f, 0.75f, 0.5f, 1.0f };
		baseColor.value = green;
		materialDesc.parameters.push_back(baseColor);

		const Vector4 identityScaleOffset{ 1.0f, 1.0f, 0.0f, 0.0f };
		MaterialParameter uvTransform;
		uvTransform.name = "UVTransform";
		uvTransform.value = identityScaleOffset;
		materialDesc.parameters.push_back(uvTransform);

		MaterialParameter localQuadTransform;
		localQuadTransform.name = "LocalQuadTransform";
		localQuadTransform.value = identityScaleOffset;
		materialDesc.parameters.push_back(localQuadTransform);

		MaterialParameter baseTexture;
		baseTexture.name = "BaseTexture";
		baseTexture.value = texture.handle;
		materialDesc.parameters.push_back(baseTexture);

		MaterialParameter frequency;
		frequency.name = "WaveFrequency";
		frequency.value = 5.0f;
		materialDesc.parameters.push_back(frequency);
		const auto material = renderer.RegisterMaterial(materialDesc);
		if (!material.result.IsSuccess())
		{
			return material.result;
		}
		demo.material = material.handle;

		materialDesc.shader = demo.shaders.lit;
		materialDesc.parameters.front().value = Vector4{0.76f, 0.78f, 0.76f, 1.0f};
		MaterialParameter floorCutoff;
		floorCutoff.name = "AlphaCutoff";
		floorCutoff.value = 0.0f;
		materialDesc.parameters.push_back(floorCutoff);
		const auto floorMaterial = renderer.RegisterMaterial(materialDesc);
		if (!floorMaterial.result.IsSuccess())
		{
			return floorMaterial.result;
		}
		demo.floorMaterial = floorMaterial.handle;

		StructuredBufferDesc paletteDesc;
		paletteDesc.elementCount = 2;
		paletteDesc.elementStride = sizeof(Matrix4x4);

		for (BufferHandle& paletteHandle : demo.palettes)
		{
			const auto palette = renderer.CreateStructuredBuffer(paletteDesc);
			if (!palette.result.IsSuccess())
			{
				return palette.result;
			}

			Result initial = UpdateSkinningPose(renderer, palette.handle, SkinningPose::Bind);
			if (!initial.IsSuccess())
			{
				return initial;
			}

			paletteHandle = palette.handle;
		}

		return {};
	}

	inline void AppendSkinningDemo(
		rendering::FrameRenderData& frame, rendering::RenderView& view,
		const SkinningDemo& demo, float aspect, float time)
	{
		using namespace rendering;
		DirectionalLight light;
		light.lightDirection = { 0.0f, -0.6f, -0.8f, 0.0f };
		frame.lights.directionalLight = light;
		frame.time = time;
		frame.shadowPassShader = demo.shaders.shadow;
		view.drawSettings.passShader = demo.shaders.forward;
		view.cameraPosition = Vector3{0.0f, 1.4f, 3.3f};
		view.view = Matrix4x4::CreateLookAt(view.cameraPosition, Vector3{0.0f, -0.2f, 0.0f}, Vector3::Up());
		view.projection = Matrix4x4::CreatePerspectiveFov(0.85f, aspect, 0.1f, 30.0f);

		RenderObject floor;
		floor.geometry = demo.floor;
		floor.materialBinding.handle = demo.floorMaterial;
		floor.vertexFactoryBinding.handle = demo.shaders.staticMesh;
		frame.objects.push_back(std::move(floor));

		// The static mesh and both skinned meshes all use the same Wave material.
		constexpr std::array centers{ -0.82f, 0.0f, 0.82f };
		for (std::size_t index = 0; index < centers.size(); ++index)
		{
			RenderObject object;
			object.geometry = demo.geometry;
			object.materialBinding.handle = demo.material;
			object.castShadow = true;
			object.world = Matrix4x4::CreateTranslation(Vector3{centers[index], 0.0f, 0.0f});

			MaterialParameter amplitude;
			amplitude.name = "WaveAmplitude";
			amplitude.value = demo.amplitude;
			object.materialBinding.overrides.push_back(amplitude);

			MaterialParameter cutoff;
			cutoff.name = "AlphaCutoff";
			cutoff.value = demo.alphaCutoff;
			object.materialBinding.overrides.push_back(cutoff);

			if (index == 0)
			{
				object.vertexFactoryBinding.handle = demo.shaders.staticMesh;
				if (demo.bounds.hasBounds)
				{
					BoundingSphere bounds;
					// Translation preserves the local radius after adding wave displacement.
					bounds.center = object.world.TransformPoint(demo.bounds.boundsCenter);
					bounds.radius = demo.bounds.boundsRadius + std::abs(demo.amplitude);
					object.bounds = bounds;
					object.boundsGeometryRevision = demo.bounds.revision;
				}
			}
			else
			{
				object.vertexFactoryBinding.handle = demo.shaders.skinnedMesh;
				MaterialParameter palette;
				palette.name = "gBoneMatrices";
				palette.value = demo.palettes[index - 1];
				object.vertexFactoryBinding.overrides.push_back(palette);
			}

			frame.objects.push_back(std::move(object));
		}
	}

}
