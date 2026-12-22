#include "MaterialAsset.h"
#include "RendererAssets/AssetFiles.h"
#include "Engine/Core/GUID/GuidGenerator.h"
#include "nlohmann/json.hpp"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace
{

using Json = nlohmann::json;
using namespace rendering;

constexpr int MaterialAssetVersion = 1;

// Require a condition to be true,
// otherwise throw a runtime error with the given message.
void Require(bool condition, std::string message)
{
	if (!condition)
	{
		throw std::runtime_error(message);
	}
}

//--------------------------------------------------------------------------
// Conversion struct between pipeline setting enums and their string names.
//--------------------------------------------------------------------------
template<class Enum>
struct SettingName
{
	Enum value;
	const char* name;
};

constexpr SettingName<BlendMode> BlendNames[] = {
	{ BlendMode::Opaque, "Opaque" },
	{ BlendMode::Alpha, "Alpha" } };


constexpr SettingName<DepthMode> DepthNames[] = {
	{DepthMode::Disabled, "Disabled"},
	{DepthMode::ReadOnly, "ReadOnly"}, 
	{DepthMode::ReadWrite, "ReadWrite"}};

constexpr SettingName<CullMode> CullNames[] = {
	{CullMode::None, "None"},
	{CullMode::Back, "Back"},
	{CullMode::Front, "Front"}};

constexpr SettingName<FillMode> FillNames[] = {
	{FillMode::Solid, "Solid"},
	{FillMode::Wireframe, "Wireframe"}};

// Read a setting from the JSON object, given the field name and the array of known names.
template<class Enum, std::size_t Count>
Enum ReadSetting(
	const Json& settings,
	const char* field,
	const SettingName<Enum>(&names)[Count])
{
	const auto name = settings.at(field).get<std::string>();

	for (const auto& entry : names)
	{
		if (name == entry.name)
		{
			return entry.value;
		}
	}

	throw std::invalid_argument(std::string(field) + ": unknown render setting '" + name + "'.");
}

// Write a setting to the JSON object, given the field name and the array of known names.
template<class Enum, std::size_t Count>
const char* WriteSetting(Enum value, const SettingName<Enum>(&names)[Count])
{
	for (const auto& entry : names)
	{
		if (value == entry.value)
		{
			return entry.name;
		}
	}
	throw std::invalid_argument("WriteSetting: unknown render setting value.");
}

Guid ReadGuid(const Json& input)
{
	const auto text = input.get<std::string>();

	// Parse the GUID string and ensure it is valid.
	Guid guid;
	Require(
		text.find('\0') == std::string::npos && Guid::TryParse(text, guid),
		"ReadGuid: Expected a valid asset GUID.");

	return guid;
}

//--------------------------------------------------------------------------
// Conversion functions between JSON and MaterialAssetValue types.
//--------------------------------------------------------------------------
float ReadFloat(const Json& input)
{
	Require(input.is_number(), "Expected a number.");

	const auto value = input.get<double>();
	Require(std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max(), "Float is out of range.");
	
	return static_cast<float>(value);
}

template<class T>
T ReadInteger(const Json& input)
{
	Require(input.is_number_integer(), "Expected an integer.");

	if (input.is_number_unsigned())
	{
		const auto value = input.get<std::uint64_t>();
		Require(value <= static_cast<std::uint64_t>(std::numeric_limits<T>::max()), "Integer is out of range.");
		
		return static_cast<T>(value);
	}

	const auto value = input.get<std::int64_t>();
	Require(value >= std::numeric_limits<T>::min() && value <= std::numeric_limits<T>::max(), "Integer is out of range.");
	
	return static_cast<T>(value);
}

template<class T>
T ReadScalar(const Json& input)
{
	if constexpr (std::is_same_v<T, float>)
	{
		return ReadFloat(input);
	}
	else
	{
		return ReadInteger<T>(input);
	}
}

template<class T, std::size_t Count>
std::array<T, Count> ReadArray(const Json& input)
{
	Require(input.is_array() && input.size() == Count, "Incorrect number of components.");
	std::array<T, Count> values{};

	for (std::size_t index = 0; index < Count; ++index)
	{
		values[index] = ReadScalar<T>(input.at(index));
	}

	return values;
}

// Read a MaterialAssetValue from the JSON object, given the expected type T.
template<class T>
MaterialAssetValue ReadValue(const Json& input)
{
	if constexpr (std::is_same_v<T, Guid>)
	{
		return ReadGuid(input);
	}
	else if constexpr (std::is_same_v<T, bool>)
	{
		return input.get<bool>();
	}
	else if constexpr (std::is_arithmetic_v<T>)
	{
		return ReadScalar<T>(input);
	}
	else if constexpr (std::is_same_v<T, Vector2>)
	{
		const auto values = ReadArray<float, 2>(input);
		return Vector2(values[0], values[1]);
	}
	else if constexpr (std::is_same_v<T, Vector3>)
	{
		const auto values = ReadArray<float, 3>(input);
		return Vector3(values[0], values[1], values[2]);
	}
	else if constexpr (std::is_same_v<T, Vector4>)
	{
		const auto values = ReadArray<float, 4>(input);
		return Vector4(values[0], values[1], values[2], values[3]);
	}
	else if constexpr (std::is_same_v<T, Matrix4x4>)
	{
		auto values = ReadArray<float, 16>(input);
		return Matrix4x4(values.data());
	}
	else
	{
		return ReadArray<typename T::value_type, std::tuple_size_v<T>>(input);
	}
}

//--------------------------------------------------------------------------
// Conversion functions from MaterialAssetValue types to JSON.
//--------------------------------------------------------------------------
float WriteFloat(float value)
{
	Require(std::isfinite(value), "Cannot save a non-finite Float.");
	return value;
}

std::string WriteGuid(const Guid& guid)
{
	Require(guid.IsValid(), "Expected a valid asset GUID.");
	return guid.ToString();
}

template<class T>
Json WriteValue(const T& value)
{
	if constexpr (std::is_same_v<T, Guid>)
	{
		return WriteGuid(value);
	}
	else if constexpr (std::is_same_v<T, float>)
	{
		return WriteFloat(value);
	}
	else if constexpr (std::is_same_v<T, Vector2>)
	{
		return Json::array({WriteFloat(value.x), WriteFloat(value.y)});
	}
	else if constexpr (std::is_same_v<T, Vector3>)
	{
		return Json::array({WriteFloat(value.x), WriteFloat(value.y), WriteFloat(value.z)});
	}
	else if constexpr (std::is_same_v<T, Vector4>)
	{
		return Json::array({WriteFloat(value.x), WriteFloat(value.y), WriteFloat(value.z), WriteFloat(value.w)});
	}
	else if constexpr (std::is_same_v<T, Matrix4x4>)
	{
		Json output = Json::array();

		for (const auto& row : value.m)
		{
			for (float component : row)
			{
				output.push_back(WriteFloat(component));
			}
		}

		return output;
	}
	else
	{
		return value;
	}
}

// A single table defines the on-disk names and both directions of conversion.
struct ParameterFormat
{
	std::string_view name;	// Type name.

	// Function pointers for conversion between JSON and MaterialAssetValue.
	MaterialAssetValue(*read)(const Json&);		// Json object -> MaterialAssetValue converter.
	bool (*matches)(const MaterialAssetValue&);	// MaterialAssetValue matches the expected type T.
	Json(*write)(const MaterialAssetValue&);	// MaterialAssetValue -> Json object converter.
};

// Function to create a ParameterFormat for a specific type T, given the on-disk name.
template<class T>
constexpr ParameterFormat Format(std::string_view name)
{
	ParameterFormat format;
	format.name = name;
	format.read = ReadValue<T>;

	format.matches = [](const MaterialAssetValue& value) -> bool
		{
			// Check if the MaterialAssetValue holds the expected type T.
			return std::holds_alternative<T>(value);
		};

	format.write = [](const MaterialAssetValue& value) -> Json
		{
			return WriteValue(std::get<T>(value));
		};

	return format;
}

// A static array of all supported parameter formats, mapping type names to conversion functions.
constexpr ParameterFormat Formats[] = {
	Format<float>("Float"), Format<Vector2>("Float2"), Format<Vector3>("Float3"), Format<Vector4>("Float4"),
	Format<std::int32_t>("Int"), Format<std::array<std::int32_t, 2>>("Int2"),
	Format<std::array<std::int32_t, 3>>("Int3"), Format<std::array<std::int32_t, 4>>("Int4"),
	Format<std::uint32_t>("UInt"), Format<std::array<std::uint32_t, 2>>("UInt2"),
	Format<std::array<std::uint32_t, 3>>("UInt3"), Format<std::array<std::uint32_t, 4>>("UInt4"),
	Format<bool>("Bool"), Format<Matrix4x4>("Matrix4x4"), Format<Guid>("Texture2D")};

static_assert(std::size(Formats) == std::variant_size_v<MaterialAssetValue>);

void CheckName(const std::string& name, std::unordered_set<std::string>& names)
{
	Require(
		!name.empty() && name.find('\0') == std::string::npos,
		"CheckName: Parameter name must be non-empty and cannot contain null characters.");

	// Add to the set of names and check for duplicates.
	if (!names.insert(name).second)
	{
		throw std::invalid_argument("CheckName: Duplicate parameter name '" + name + "'.");
	}
}

MaterialAsset ReadAsset(const Json& root)
{
	Require(
		root.is_object(),
		"ReadAsset: Expected a JSON object at the root of the material asset file.");

	const auto& version = root.at("version");
	Require(
		version.is_number_integer() && version == MaterialAssetVersion,
		"ReadAsset: Unsupported material asset version.");

	MaterialAsset asset;
	asset.shader = ReadGuid(root.at("shader"));

	const auto& settings = root.at("renderSettings");
	asset.renderSettings.blend = ReadSetting(settings, "blend", BlendNames);
	asset.renderSettings.depth = ReadSetting(settings, "depth", DepthNames);
	asset.renderSettings.cull = ReadSetting(settings, "cull", CullNames);
	asset.renderSettings.fill = ReadSetting(settings, "fill", FillNames);

	const auto& parameters = root.at("parameters");
	Require(parameters.is_array(), "ReadAsset: Expected 'parameters' to be an array.");
	std::unordered_set<std::string> names;

	for (const auto& entry : parameters)
	{
		MaterialAssetParameter parameter;
		parameter.name = entry.at("name").get<std::string>();

		CheckName(parameter.name, names);

		const auto type = entry.at("type").get<std::string>();
		const auto format = std::ranges::find(Formats, std::string_view(type), &ParameterFormat::name);

		if (format == std::end(Formats))
		{
			throw std::invalid_argument("ReadAsset: Unknown parameter type '" + type + "'.");
		}

		try
		{
			parameter.defaultValue = format->read(entry.at("default"));
		}
		catch (const std::exception& error)
		{
			throw std::invalid_argument(std::string("ReadAsset: Error reading parameter '") + parameter.name + "': " + error.what());
		}

		asset.parameters.push_back(std::move(parameter));
	}

	return asset;
}

Json WriteAsset(const MaterialAsset& asset)
{
	Json root;
	root["version"] = MaterialAssetVersion;
	root["shader"] = WriteGuid(asset.shader);
	Json & settings = root["renderSettings"];
	settings["blend"] = WriteSetting(asset.renderSettings.blend, BlendNames);
	settings["depth"] = WriteSetting(asset.renderSettings.depth, DepthNames);
	settings["cull"] = WriteSetting(asset.renderSettings.cull, CullNames);
	settings["fill"] = WriteSetting(asset.renderSettings.fill, FillNames);

	Json& parameters = root["parameters"] = Json::array();
	std::unordered_set<std::string> names;

	for (const auto& parameter : asset.parameters)
	{
		CheckName(parameter.name, names);

		const auto format =
			std::ranges::find_if(Formats, [&](const ParameterFormat& candidate)
			{
				return candidate.matches(parameter.defaultValue);
			});

		Require(format != std::end(Formats), "WriteAsset: Unknown parameter type for '" + parameter.name + "'.");

		Json entry;
		entry["name"] = parameter.name;
		entry["type"] = format->name;
		entry["default"] = format->write(parameter.defaultValue);

		parameters.push_back(std::move(entry));
	}

	return root;
}

rendering::Result FileError(const std::filesystem::path& path, const std::string& message)
{
	const auto utf8Path = path.u8string();

	rendering::Result result;
	result.succeeded = false;
	result.message = std::string(utf8Path.begin(), utf8Path.end()) + ": " + message;

	return result;
}

}

rendering::Result LoadProjectMaterialShader(
	const std::filesystem::path& assetRoot,
	const std::filesystem::path& relativePath,
	const Guid& guid,
	const std::vector<rendering::ShaderSource>& includes,
	rendering::MaterialShaderDesc& output)
{
	// Load shader source code.
	std::vector<std::byte> sourceBytes;
	rendering::Result loaded = rendering::assets::LoadShader(assetRoot, relativePath, sourceBytes);

	if (!loaded.IsSuccess())
	{
		return loaded;
	}

	// Create a MaterialShaderDesc for virtual inclusion of the given material shader source.
	// The created file is included by the "MaterialImplementation.hlsli" file connecting the PassShader to the material shader.
	rendering::MaterialShaderDesc description;
	description.source.logicalPath = "ProjectMaterial-" + guid.ToString() + ".hlsl";
	description.source.text.assign(reinterpret_cast<const char*>(sourceBytes.data()), sourceBytes.size());
	description.includes = includes;
	output = std::move(description);

	return {};
}

rendering::Result LoadMaterialAsset(const std::filesystem::path& path, MaterialAsset& output)
{
	try
	{
		std::ifstream input(path, std::ios::binary);

		if (!input)
		{
			return FileError(path, "LoadMaterialAsset: Could not open MaterialAsset.");
		}

		auto asset = ReadAsset(Json::parse(input));
		output = std::move(asset);

		return {};
	}
	catch (const std::exception& error)
	{
		return FileError(path, error.what());
	}
}

rendering::Result SaveMaterialAsset(const std::filesystem::path& path, const MaterialAsset& asset)
{
	try
	{
		const auto contents = WriteAsset(asset).dump(2) + "\n";

		// Generate GUID for temporary file name to avoid conflicts with existing files.
		const Guid temporaryId = GuidGenerator::Generate();
		Require(temporaryId.IsValid(), "SaveMaterialAsset: Failed to generate a temporary GUID for saving.");

		// Create a temporary file name in the same directory as the target path.
		auto temporary = path;
		temporary += "." + temporaryId.ToString() + ".tmp";

		struct TemporaryFile
		{
			std::filesystem::path path;
			~TemporaryFile()
			{
				std::error_code ignored;
				std::filesystem::remove(path, ignored);
			}
		};

		TemporaryFile cleanup{ temporary };

		// Write the contents to the temporary file.
		std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
		output << contents;
		output.close();

		if (!output)
		{
			return FileError(path, "SaveMaterialAsset: Could not write temporary MaterialAsset.");
		}

		// Replace the target file with the temporary file, ensuring atomicity.
		if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			const auto error = GetLastError();
			return FileError(path, "SaveMaterialAsset: Could not replace MaterialAsset (Windows error " + std::to_string(error) + ").");
		}

		return {};
	}
	catch (const std::exception& error)
	{
		return FileError(path, error.what());
	}
}

bool MaterialAssetParameter::operator==(const MaterialAssetParameter& other) const
{
	if (name != other.name)
	{
		return false;
	}

	return std::visit([&other](const auto& value)
	{
		using Value = std::decay_t<decltype(value)>;
		const auto* rhs = std::get_if<Value>(&other.defaultValue);

		if (!rhs)
		{
			return false;
		}

		if constexpr (std::is_same_v<Value, rendering::Vector2>)
		{
			return value.x == rhs->x && value.y == rhs->y;
		}
		else if constexpr (std::is_same_v<Value, rendering::Vector3>)
		{
			return value.x == rhs->x && value.y == rhs->y && value.z == rhs->z;
		}
		else if constexpr (std::is_same_v<Value, rendering::Vector4>)
		{
			return value.x == rhs->x && value.y == rhs->y &&
				value.z == rhs->z && value.w == rhs->w;
		}
		else if constexpr (std::is_same_v<Value, rendering::Matrix4x4>)
		{
			for (std::size_t row = 0; row < 4; ++row)
			{
				if (!std::equal(std::begin(value.m[row]), std::end(value.m[row]), std::begin(rhs->m[row])))
				{
					return false;
				}
			}
			return true;
		}
		else
		{
			return value == *rhs;
		}
	}, defaultValue);
}
