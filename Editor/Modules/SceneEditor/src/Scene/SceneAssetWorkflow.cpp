#include "SceneAssetWorkflow.h"
#include "Core/AssetFileWorkflow.h"
#include "Engine/Resource/AssetManager.h"
#include "Engine/Scene/SceneWriter.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;

namespace
{

bool Fail(SceneAssetWorkflowError* error, const fs::path& path, std::string message)
{
	if (error)
	{
		*error = {path.generic_string(), std::move(message)};
	}

	return false;
}

}

bool SceneAssetWorkflow::NormalizeName(
	std::string_view input,
	std::string& outName,
	SceneAssetWorkflowError* outError)
{
	outName.assign(input);
	while (!outName.empty() && std::isspace(static_cast<unsigned char>(outName.front())))
		outName.erase(outName.begin());
	while (!outName.empty() && std::isspace(static_cast<unsigned char>(outName.back())))
		outName.pop_back();

	if (outName.size() > 6)
	{
		std::string suffix = outName.substr(outName.size() - 6);
		std::transform(
			suffix.begin(),
			suffix.end(),
			suffix.begin(),
			[](unsigned char c)
			{
				return static_cast<char>(std::tolower(c));
			});

		if (suffix == ".scene")
		{
			outName.resize(outName.size() - 6);
		}
	}

	if (outName.empty() || outName == "." || outName == "..")
	{
		return Fail(outError, {}, "Scene name must not be empty.");
	}

	if (outName.find_first_of("<>:\"/\\|?*") != std::string::npos ||
		outName.back() == '.' || outName.back() == ' ')
	{
		return Fail(outError, {}, "Scene name contains characters that are not valid in a Windows filename.");
	}

	std::string upper = outName;
	std::transform(
		upper.begin(),
		upper.end(),
		upper.begin(),
		[](unsigned char c)
		{
			return static_cast<char>(std::toupper(c));
		});

	static constexpr const char* reserved[] = {
		"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
		"LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};

	for (const char* value : reserved)
	{
		if (upper == value)
		{
			return Fail(outError, {}, "Scene name is reserved by Windows.");
		}
	}

	return true;
}

bool SceneAssetWorkflow::Create(
	const fs::path& relativeDirectory,
	std::string_view name,
	SceneBase& scene,
	AssetManager& assetManager,
	Guid& outGuid,
	std::string& outPath,
	SceneAssetWorkflowError* outError)
{
	if (outError)
	{
		*outError = {};
	}

	outGuid = {};
	outPath.clear();
	std::string normalizedName;

	if (!NormalizeName(name, normalizedName, outError))
	{
		return false;
	}

	const std::string filename = normalizedName + ".scene";
	const fs::path relativePath = relativeDirectory / fs::u8path(filename);

	nlohmann::json sceneJson;

	try
	{
		if (!SceneWriter::SerializeScene(&scene, sceneJson))
		{
			return Fail(outError, relativePath, "Could not serialize the initial Scene.");
		}

		std::string diagnostic;

		bool success = AssetFileWorkflow::CreateGenerated(
			assetManager,
			relativeDirectory,
			normalizedName,
			L".scene",
			sceneJson.dump(4),
			outGuid,
			diagnostic);

		if (!success)
		{
			return Fail(outError, relativePath, std::move(diagnostic));
		}
	}
	catch (const std::exception& exception)
	{
		return Fail(outError, relativePath, exception.what());
	}

	outPath = assetManager.GetAssetPath(outGuid);
	return true;
}

bool SceneAssetWorkflow::Rename(
	const Guid& guid,
	std::string_view newName,
	AssetManager & assets,
	std::string & outPath,
	SceneAssetWorkflowError * outError)
{
	outPath.clear();

	if (outError)
	{
		outError->path.clear();
		outError->message.clear();
	}

	const AssetEntry* entry = assets.GetAssetEntry(guid);
	std::filesystem::path errorPath;
	
	if (!entry || entry->type != AssetType::Scene)
	{
		return Fail(outError, errorPath, "Scene asset is unavailable.");
	}
	
	errorPath = std::filesystem::path(entry->relativePath);
	std::string error;
	
	if (!AssetFileWorkflow::Rename(assets, guid, newName, outPath, error))
	{
		return Fail(outError, errorPath, error);
	}

	return true;
}
