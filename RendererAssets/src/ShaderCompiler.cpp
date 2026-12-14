#include "RendererAssets/ShaderCompiler.h"

#include <windows.h>
#include <objbase.h>
#include <bcrypt.h>
#include <dxcapi.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace rendering::assets
{

namespace
{

using Microsoft::WRL::ComPtr;
using Path = std::filesystem::path;
using Digest = std::array<unsigned char, 32>;	// SHA-256 produces a 32-byte digest.

constexpr std::string_view CacheFormat = "101Engine.ShaderCache.v1";
constexpr std::string_view CompositionVersion = "101Engine.IncludeComposition.v1";
constexpr std::uintmax_t MaxCacheBytecodeSize = 64 * 1024 * 1024;

std::string Utf8(const Path& path)
{
	const auto utf8 = path.generic_u8string();
	return std::string(utf8.begin(), utf8.end());
}

bool MakeLogicalPath(const Path& input, Path& output)
{
	if (input.empty() || input.has_root_path())
	{
		return false;
	}

	const Path normalized = input.lexically_normal();

	if (normalized.empty() || normalized.filename() == L".")
	{
		return false;
	}

	for (const Path& part : normalized)
	{
		const auto& text = part.native();

		if (part == L".." ||
			text.find_first_of(L"\"<>|:*?#\r\n")
			!= std::wstring::npos ||
			text.find(L'\0') != std::wstring::npos)
		{
			return false;
		}
	}

	output = normalized;
	return true;
}

Result Failure(std::string message)
{
	Result result;
	result.succeeded = false;
	result.message = std::move(message);
	return result;
}

// Returns true if the name is a valid identifier
// (starts with a letter or underscore, followed by letters, digits, or underscores).
bool IsIdentifier(std::wstring_view name)
{
	const auto isLetter = [](wchar_t ch)
		{
			return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z') || ch == L'_';
		};

	if (name.empty() || !isLetter(name.front()))
	{
		return false;
	}

	for (wchar_t ch : name)
	{
		if (!isLetter(ch) && (ch < L'0' || ch > L'9'))
		{
			return false;
		}
	}

	return true;
}

Result ValidateSource(const ShaderSource& source, Path& path)
{
	if (!MakeLogicalPath(source.logicalPath, path) ||
		source.text.size() > (std::numeric_limits<UINT32>::max)() ||
		source.text.find('\0') != std::string::npos)
	{
		return Failure("Shader Compiler: Invalid shader source path or text: " + Utf8(source.logicalPath));
	}

	return {};
}

// Map of include paths to the corresponding source text.
// The main shader source is not included in this index.
using SourceIndex = std::map<Path, const std::string*>;

// Builds an index of include paths to their corresponding source text.
Result BuildIncludeIndex(
	const ShaderCompileDesc& desc,
	const Path& mainPath,
	SourceIndex& index)
{
	for (const ShaderSource& include : desc.includes)
	{
		Path path;
		Result validated = ValidateSource(include, path);

		if (!validated.IsSuccess())
		{
			return validated;
		}

		// Try to add the include path to the index.
		// If it already exists, return an error.
		if (path == mainPath || !index.emplace(path, &include.text).second)
		{
			return Failure("Shader Compiler: Duplicate include path: " + Utf8(path));
		}
	}

	return {};
}

// Create a bridge shader source that includes the actual implementation file.
// The bridge source is located in the same directory as the Pass Shader,
// and include the implementation file using a relative path. (So called virtual include.)
ShaderSource MakeIncludeBridge(
	const Path& pass,			// Where the Pass Shader is located, relative to the source set.
	const Path& implementation,	// Where the actual implementation is stored, relative to the pass.
	const wchar_t* fileName)
{
	Path passDirectory = pass.parent_path();

	if (passDirectory.empty())
	{
		passDirectory = L".";
	}

	// Compute the relative path from the pass directory to the implementation file.
	const Path relativeImplementation = implementation.lexically_relative(passDirectory);

	ShaderSource bridge;
	bridge.logicalPath = passDirectory / fileName;							// Place the bridge in the same directory as the pass shader.
	bridge.text = "#include \"" + Utf8(relativeImplementation) + "\"\n";	// Write the include directive to the bridge source.

	return bridge;
}

//----------------------------------------------------------------------------------------------------------------------------
// SourceIncludeHandler
// Implements the IDxcIncludeHandler interface for resolving include directives during shader compilation.
// This is used for virtual includes which connects the Pass Shader to the implementation Material Shader and Vertex Factory.
//----------------------------------------------------------------------------------------------------------------------------
class SourceIncludeHandler final : public IDxcIncludeHandler
{
public:
	SourceIncludeHandler(ComPtr<IDxcUtils> utils, const SourceIndex& sources)
		: m_utils(std::move(utils)), m_sources(sources)
	{}

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** output) noexcept override
	{
		if (output == nullptr)
		{
			return E_POINTER;
		}

		*output = nullptr;

		if (iid == __uuidof(IUnknown) || iid == __uuidof(IDxcIncludeHandler))
		{
			*output = static_cast<IDxcIncludeHandler*>(this);
			AddRef();
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	ULONG STDMETHODCALLTYPE AddRef() noexcept override
	{
		return ++m_references;
	}

	ULONG STDMETHODCALLTYPE Release() noexcept override
	{
		const ULONG remaining = --m_references;
		if (remaining == 0)
		{
			delete this;
		}

		return remaining;
	}

	HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR fileName, IDxcBlob** output) noexcept override
	{
		if (fileName == nullptr || output == nullptr)
		{
			return E_POINTER;
		}

		*output = nullptr;
		try
		{
			Path normalizedPath;

			if (!MakeLogicalPath(Path(fileName), normalizedPath))
			{
				return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
			}

			// Find the normalized path in the source index.
			const auto found = m_sources.find(normalizedPath);

			if (found == m_sources.end())
			{
				return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
			}

			const std::string& text = *found->second;	// The source text of virtual file.
			ComPtr<IDxcBlobEncoding> blob;

			// Convert the source text to a UTF-8 encoded blob
			// which DXC can use for compilation.
			const HRESULT hr = m_utils->CreateBlob(
				text.data(),
				static_cast<UINT32>(text.size()),
				CP_UTF8,
				&blob);

			if (FAILED(hr))
			{
				return hr;
			}

			m_dependencies.insert(normalizedPath);	// Record the dependency for later retrieval.
			*output = blob.Detach();				// Move ownership of the blob to the caller.

			return S_OK;

		}
		catch (const std::bad_alloc&)
		{
			return E_OUTOFMEMORY;
		}
		catch (...)
		{
			return E_FAIL;
		}
	}

	const std::set<Path>& GetDependencies() const noexcept
	{
		return m_dependencies;
	}

private:
	std::atomic<ULONG> m_references{ 1 };	// Reference count for COM object lifetime management.
	ComPtr<IDxcUtils> m_utils;				// Utility interface for creating blobs for DXC compilation.
	const SourceIndex& m_sources;			// Reference to the source index for resolving include paths.
	std::set<Path> m_dependencies;			// A set to store the dependencies encountered during compilation.
};

// Build the command-line arguments for the DXC based on the provided options and main shader path.
Result BuildArguments(
	const Path& mainPath,
	const ShaderCompileOptions& options,
	std::vector<std::wstring>& arguments)
{
	// Only support vertex and pixel shaders with DXC 6.0.
	const bool supportedProfile =
		options.targetProfile == L"vs_6_0" ||
		options.targetProfile == L"ps_6_0";

	if (!supportedProfile || !IsIdentifier(options.entryPoint))
	{
		return Failure("Shader Compiler: Invalid entry point or target profile.");
	}

	// Add the main shader path and the entry point and target profile to the arguments.
	arguments.push_back(mainPath.generic_wstring());
	arguments.insert(arguments.end(), { L"-E", options.entryPoint, L"-T", options.targetProfile });
	arguments.insert(arguments.end(), { L"-HV", L"2018", L"-I", L"." });
	arguments.push_back(options.optimize ? L"-O3" : L"-Od");

	std::set<std::wstring> definedNames;

	// Add the defines arguments to the command line.
	for (const ShaderDefine& define : options.defines)
	{
		const bool validValue =
			define.value.find_first_of(L"\r\n") == std::wstring::npos &&
			define.value.find(L'\0') == std::wstring::npos;

		if (!IsIdentifier(define.name) ||
			!validValue ||
			!definedNames.insert(define.name).second)
		{
			return Failure(
				"Shader Compiler: Invalid or duplicate define: " +
				Utf8(Path(define.name)));
		}

		arguments.push_back(L"-D");
		arguments.push_back(define.name + L"=" + define.value);
	}

	return {};
}

void AppendDiagnostic(std::string& output, std::string_view message)
{
	if (message.empty())
	{
		return;
	}

	if (!output.empty() && output.back() != '\n')
	{
		output.push_back('\n');
	}
	output.append(message);
}

Result RunDXC(
	IDxcCompiler3& compiler,
	const ShaderSource& source,
	const std::vector<std::wstring>& ownedArguments,
	SourceIncludeHandler& includeHandler,
	ComPtr<IDxcResult>& result,
	std::string& diagnostics)
{
	// Convert the owned arguments to LPCWSTR for DXC.
	std::vector<LPCWSTR> arguments;
	arguments.reserve(ownedArguments.size());

	for (const auto& arg : ownedArguments)
	{
		arguments.push_back(arg.c_str());
	}

	DxcBuffer input{};
	input.Ptr = source.text.data();
	input.Size = source.text.size();
	input.Encoding = DXC_CP_UTF8;

	// Run the DXC compiler.
	const HRESULT compiled = compiler.Compile(
		&input,
		arguments.data(),
		static_cast<UINT32>(arguments.size()),
		&includeHandler,
		IID_PPV_ARGS(&result));

	if (FAILED(compiled) || !result)
	{
		return Failure("Shader Compiler: DXC compilation failed.");
	}

	// Append the compiler messages to the diagnostics string.
	ComPtr<IDxcBlobUtf8> messages;
	const HRESULT hrMessages = result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr);

	if (SUCCEEDED(hrMessages) &&
		messages &&
		messages->GetStringLength() != 0)
	{
		AppendDiagnostic(diagnostics, std::string_view(messages->GetStringPointer(), messages->GetStringLength()));
	}

	// Check if the compilation was successful.
	HRESULT status = E_FAIL;

	if (FAILED(result->GetStatus(&status)) || FAILED(status))
	{
		return Failure("Shader Compiler: DXC rejected " + Utf8(source.logicalPath) + ". HRESULT=" + std::to_string(status));
	}

	return {};
}

// Returns the compiler version string in the format
// "major.minor:flags:commitCount:commitHash".
std::string CompilerVersion(IDxcCompiler3& compiler)
{
	ComPtr<IDxcVersionInfo2> version;

	if (FAILED(compiler.QueryInterface(IID_PPV_ARGS(&version))) || !version)
	{
		return {};
	}

	UINT32 major = 0;
	UINT32 minor = 0;
	UINT32 flags = 0;
	UINT32 commitCount = 0;
	char* rawCommit = nullptr;

	if (FAILED(version->GetVersion(&major, &minor)) || FAILED(version->GetFlags(&flags)))
	{
		return {};
	}

	const HRESULT hrCommit = version->GetCommitInfo(&commitCount, &rawCommit);
	const std::unique_ptr<char, decltype(&CoTaskMemFree)> commit(rawCommit, &CoTaskMemFree);

	if (FAILED(hrCommit) || !commit || commit.get()[0] == '\0')
	{
		return {};
	}

	return std::to_string(major) +
		"." + std::to_string(minor) + 
		":" + std::to_string(flags) +
		":" + std::to_string(commitCount) + ":" + commit.get();
}

bool HashBytes(std::span<const std::byte> bytes, Digest& digest)
{
	if (bytes.size() > (std::numeric_limits<ULONG>::max)())
	{
		return false;
	}

	auto* data = const_cast<PUCHAR>(reinterpret_cast<const unsigned char*>(bytes.data()));
	
	return BCRYPT_SUCCESS(
		BCryptHash(
			BCRYPT_SHA256_ALG_HANDLE,
			nullptr, 0, data,
			static_cast<ULONG>(bytes.size()), digest.data(),
			static_cast<ULONG>(digest.size())));
}

std::string Hex(std::span<const unsigned char> bytes)
{
	constexpr char digits[] = "0123456789abcdef";
	std::string output;
	output.reserve(bytes.size() * 2);

	for (const unsigned char byte : bytes)
	{
		output.push_back(digits[byte >> 4]);
		output.push_back(digits[byte & 0x0f]);
	}

	return output;
}

void AppendKeyField(std::string& fields, std::string_view value)
{
	fields.append(std::to_string(value.size()));
	fields.push_back(':');
	fields.append(value);
}

// Make a cache key for the compiled shader based
// on the information for the shader compilation.
// String fields -> Byte fields -> SHA-256 Digest -> Hexadecimal string.
std::string MakeCacheKey(
	std::string_view version,
	const ShaderSource& source,
	const std::vector<std::wstring>& arguments,
	const SourceIndex& sources,
	const std::set<Path>& dependencies)
{
	// Append every information to a single string.
	std::string fields;

	AppendKeyField(fields, CacheFormat);
	AppendKeyField(fields, CompositionVersion);
	AppendKeyField(fields, version);
	AppendKeyField(fields, std::to_string(arguments.size()));

	for (const std::wstring& argument : arguments)
	{
		const auto argumentUtf8 = Path(argument).u8string();
		AppendKeyField(fields, std::string(argumentUtf8.begin(), argumentUtf8.end()));
	}

	AppendKeyField(fields, source.text);
	AppendKeyField(fields, std::to_string(dependencies.size()));

	for (const Path& path : dependencies)
	{
		AppendKeyField(fields, Utf8(path));
		AppendKeyField(fields, *sources.at(path));
	}


	Digest digest{};

	// Hash the concatenated fields to produce a unique cache key.
	if (!HashBytes(std::as_bytes(std::span(fields)), digest))
	{
		return {};
	}

	// Convert the hash to a hexadecimal string representation.
	return Hex(digest);
}

// Make the path where the compiled shader will be stored in the cache directory.
// ShaderCompileDesc is for the composed shader.
Result MakePackagedShaderPath(const ShaderCompileDesc& desc, const Path& directory, Path& output)
{
	Path mainPath;
	Result result = ValidateSource(desc.source, mainPath);

	if (!result.IsSuccess())
	{
		return result;
	}

	SourceIndex index;
	result = BuildIncludeIndex(desc, mainPath, index);

	if (!result.IsSuccess())
	{
		return result;
	}

	std::vector<std::wstring> arguments;
	result = BuildArguments(mainPath, desc.options, arguments);

	if (!result.IsSuccess())
	{
		return result;
	}

	std::set<Path> suppliedIncludes;

	for (const auto& entry : index)
	{
		suppliedIncludes.insert(entry.first);
	}

	const std::string key =
		MakeCacheKey(
			"101Engine.ShaderPackage.v1",
			desc.source,
			arguments,
			index,
			suppliedIncludes);

	if (key.empty())
	{
		return Failure("Shader Compiler: Failed to generate cache key.");
	}

	output = directory / (key + ".bin");
	return {};
}

Path CacheIoPath(const Path& filePath, std::error_code& error)
{
	Path absolute = filePath.is_absolute() ? filePath : std::filesystem::absolute(filePath, error);
	if (error)
	{
		return {};
	}

	absolute.make_preferred();
	if (absolute.native().starts_with(LR"(\\?\)") || absolute.native().starts_with(LR"(\\.\)"))
	{
		return absolute;
	}

	absolute = absolute.lexically_normal();
	const auto& native = absolute.native();
	if (native.starts_with(LR"(\\)"))
	{
		return Path(LR"(\\?\UNC\)" + native.substr(2));
	}
	return Path(LR"(\\?\)" + native);
}

// Load the cached .bin file and verify its integrity using the SHA-256 digest stored in the first 32 bytes of the file.
// Cached file is consist of the first 32 bytes as the SHA-256 digest of the bytecode, followed by the actual DXIL bytecode.
// This function compare the stored digest with the computed digest of the DXIL bytecode
// to ensure that the cached file has not been tampered with or corrupted.
bool LoadCachedBytecode(const Path& filePath, std::vector<std::byte>& bytecode)
{
	std::error_code error;
	const Path ioPath = CacheIoPath(filePath, error);
	if (error)
	{
		return false;
	}

	std::ifstream file(ioPath, std::ios::binary | std::ios::ate);

	if (!file)
	{
		return false;
	}

	Digest expected{};	// The expected SHA-256 digest stored in the cache file.
	const auto fileSize = static_cast<std::streamoff>(file.tellg());

	if (fileSize <= static_cast<std::streamoff>(expected.size()) ||
		static_cast<std::uintmax_t>(fileSize) > MaxCacheBytecodeSize + expected.size())
	{
		return false;
	}

	const auto payloadSize = static_cast<std::size_t>(fileSize) - expected.size();
	std::vector<std::byte> candidate(payloadSize);

	file.seekg(0);
	file.read(reinterpret_cast<char*>(expected.data()), static_cast<std::streamsize>(expected.size()));
	file.read(reinterpret_cast<char*>(candidate.data()), static_cast<std::streamsize>(candidate.size()));

	Digest actual{};	// Computed hash of the DXIL bytecode in the cache file.

	// Compare the stored hash and the computed hash of the bytecode to verify integrity.
	if (!file || !HashBytes(candidate, actual) || actual != expected)
	{
		return false;
	}

	bytecode = std::move(candidate);

	return true;
}

// Save the DXIL bytecode to a cache file(.bin) with a SHA-256 digest for integrity verification.
// First 32 bytes are the SHA-256 digest of the bytecode, followed by the DXIL bytecode.
Result SaveCachedBytecode(const Path& filePath, std::span<const std::byte> bytecode)
{
	const auto failed = [](std::string message, const Path& path, std::error_code error = {})
	{
		message = "Shader Compiler: " + message + " at " + Utf8(path);
		if (error)
		{
			message += " (" + std::string(error.category().name()) + " error " + std::to_string(error.value()) + ")";
		}
		return Failure(std::move(message));
	};

	Digest digest{};
	if (bytecode.size() > MaxCacheBytecodeSize)
	{
		return failed("Shader bytecode exceeds the cache size limit", filePath);
	}
	if (!HashBytes(bytecode, digest))
	{
		return failed("Failed to hash shader bytecode", filePath);
	}

	std::error_code error;
	const Path ioPath = CacheIoPath(filePath, error);
	if (error)
	{
		return failed("Failed to resolve shader cache path", filePath, error);
	}

	const Path directory = ioPath.parent_path();
	std::filesystem::create_directories(directory, error);
	if (error)
	{
		return failed("Failed to create shader cache directory", directory, error);
	}

	std::array<unsigned char, 16> randomBytes{};
	const auto status = BCryptGenRandom(
		nullptr,
		randomBytes.data(),
		static_cast<ULONG>(randomBytes.size()),
		BCRYPT_USE_SYSTEM_PREFERRED_RNG);
	if (!BCRYPT_SUCCESS(status))
	{
		return failed("Failed to generate a shader cache temporary filename (NTSTATUS " +
			std::to_string(status) + ")", filePath);
	}

	// Write to a temporary file before replacing the existing bytecode.
	const Path temporary = directory / (Hex(randomBytes) + ".tmp");
	errno = 0;
	std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
	if (!file)
	{
		const std::error_code openError(errno, std::generic_category());
		return failed("Failed to open temporary shader bytecode", temporary, openError);
	}

	errno = 0;
	file.write(reinterpret_cast<const char*>(digest.data()), static_cast<std::streamsize>(digest.size()));
	if (file)
	{
		file.write(reinterpret_cast<const char*>(bytecode.data()), static_cast<std::streamsize>(bytecode.size()));
	}
	if (!file)
	{
		const std::error_code writeError(errno, std::generic_category());
		file.close();
		std::filesystem::remove(temporary, error);
		return failed("Failed to write temporary shader bytecode", temporary, writeError);
	}

	errno = 0;
	file.close();
	if (!file)
	{
		const std::error_code closeError(errno, std::generic_category());
		std::filesystem::remove(temporary, error);
		return failed("Failed to close temporary shader bytecode", temporary, closeError);
	}

	if (MoveFileExW(temporary.c_str(), ioPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		return {};
	}

	const std::error_code moveError(static_cast<int>(GetLastError()), std::system_category());
	std::filesystem::remove(temporary, error);
	return failed("Failed to replace shader bytecode", filePath, moveError);
}

}

ShaderCompositionResult ComposeShader(const ShaderCompositionDesc& desc)
{
	ShaderCompositionResult output;

	Path passPath;
	Path materialPath;
	Path factoryPath;

	// Validate all paths and shader source text.
	output.result = ValidateSource(desc.pass, passPath);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	output.result = ValidateSource(desc.material, materialPath);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	output.result = ValidateSource(desc.vertexFactory, factoryPath);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	ShaderCompileDesc candidate;
	candidate.source = desc.pass;	// Set the Pass Shader as the main source for compilation.
	candidate.options = desc.options;
	candidate.includes = desc.includes;

	// Add the Material Shader and Vertex Factory as includes to the Pass Shader.
	// They are included via bridge sources below.
	candidate.includes.push_back(desc.material);
	candidate.includes.push_back(desc.vertexFactory);

	// Add the includes of virtual bridge files that connect the Pass Shader to the Material Shader and Vertex Factory.
	candidate.includes.push_back(MakeIncludeBridge(passPath, materialPath, L"MaterialImplementation.hlsli"));
	candidate.includes.push_back(MakeIncludeBridge(passPath, factoryPath, L"VertexFactory.hlsli"));

	// Check the duplicates of include paths and build the
	// index of include paths to their corresponding source text.
	SourceIndex index;
	output.result = BuildIncludeIndex(candidate, passPath, index);

	if (output.result.IsSuccess())
	{
		output.compileDesc = std::move(candidate);
	}

	return output;
}

ShaderCompileResult CompileShader(const ShaderCompileDesc& desc)
{
	ShaderCompileResult output;
	Path mainPath;

	// Validate the main shader source path and text (Pass Shader).
	output.result = ValidateSource(desc.source, mainPath);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	// Build the index of include paths to their corresponding source text.
	SourceIndex index;
	output.result = BuildIncludeIndex(desc, mainPath, index);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	// Build the command-line arguments for the DXC compiler
	// based on the provided options and main shader path.
	std::vector<std::wstring> compileArguments;
	output.result = BuildArguments(mainPath, desc.options, compileArguments);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	ComPtr<IDxcUtils> utils;			// This converts source text to blobs.
	ComPtr<IDxcCompiler3> compiler;		// This compiles the shader source into DXIL bytecode.

	// Create instances of the DXC utility and compiler interfaces.
	if (FAILED(DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) ||
		FAILED(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))
	{
		output.result = Failure("Could not initialize DXC.");
		return output;
	}

	Path cacheFile;
	std::set<Path> scannedDependencies;

	// In case of a cache is specified, attempt to load the cached bytecode if it exists and is valid.
	if (!desc.options.cacheDirectory.empty())
	{
		// Get the compiler version which is a part of the cache key.
		const std::string version = CompilerVersion(*compiler.Get());

		if (!version.empty())
		{
			// Copy the compile arguments and add the "-P" flag to preprocess the shader source.
			auto preprocessArguments = compileArguments;
			preprocessArguments.push_back(L"-P");

			// Create a SourceIncludeHandler to handle include directives during preprocessing.
			ComPtr<SourceIncludeHandler> scanner;
			scanner.Attach(new SourceIncludeHandler(utils, index));

			// Preprocess the shader source to resolve includes and gather dependencies.
			ComPtr<IDxcResult> preprocessResult;
			output.result = RunDXC(
				*compiler.Get(),
				desc.source,
				preprocessArguments,
				*scanner.Get(),
				preprocessResult,
				output.diagnostics);

			// Retrieve the dependencies discovered during preprocessing.
			scannedDependencies = scanner->GetDependencies();
			output.dependencies.assign(scannedDependencies.begin(), scannedDependencies.end());

			if (!output.result.IsSuccess())
			{
				return output;
			}

			// Create a cache key.
			output.cacheKey = MakeCacheKey(
				version,
				desc.source,
				compileArguments,
				index,
				scannedDependencies);

			if (!output.cacheKey.empty())
			{
				// Attempt to load the cached bytecode if it exists.
				cacheFile = desc.options.cacheDirectory / (output.cacheKey + ".bin");

				if (LoadCachedBytecode(cacheFile, output.bytecode))
				{
					// Successfully loaded the cached bytecode, no need to compile.
					output.loadedFromCache = true;
					return output;
				}
			}
		}

		if (output.cacheKey.empty())
		{
			AppendDiagnostic(output.diagnostics, "Shader Compiler : Shader cache skipped because its key could not be created.");
		}
	}

	// Compile the shader source if the cached bytecode was not loaded or the check sum failed.
	ComPtr<SourceIncludeHandler> includeHandler;
	includeHandler.Attach(new SourceIncludeHandler(utils, index));

	ComPtr<IDxcResult> compileResult;
	output.result = RunDXC(
		*compiler.Get(),
		desc.source,
		compileArguments,
		*includeHandler.Get(),
		compileResult,
		output.diagnostics);

	const auto& compiledDependencies = includeHandler->GetDependencies();
	output.dependencies.assign(compiledDependencies.begin(), compiledDependencies.end());

	if (!output.result.IsSuccess())
	{
		return output;
	}
	
	// Retrieve the compiled bytecode from the DXC result.
	ComPtr<IDxcBlob> bytecode;
	const HRESULT hrBytecode = compileResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&bytecode), nullptr);

	if (FAILED(hrBytecode) || !bytecode || bytecode->GetBufferSize() == 0)
	{
		output.result = Failure("Shader Compiler: DXC did not produce bytecode.");
		return output;
	}

	// Copy the compiled bytecode into the output structure.
	const auto* firstByte = static_cast<const std::byte*>(bytecode->GetBufferPointer());
	output.bytecode.assign(firstByte, firstByte + bytecode->GetBufferSize());

	if (!cacheFile.empty())
	{
		// Compare the dependencies between the preprocessed shader and the compiled shader to ensure they match.
		if (compiledDependencies != scannedDependencies)
		{
			AppendDiagnostic(output.diagnostics, "Shader Compiler : Shader cache skipped because the dependencies changed after preprocessing.");
		}
		// If the dependencies match, attempt to save the compiled bytecode to the cache file for future use.
		else if (const Result saved = SaveCachedBytecode(cacheFile, output.bytecode); !saved.IsSuccess())
		{
			AppendDiagnostic(output.diagnostics, saved.message);
		}
	}

	return output;
}

ShaderCompileResult BakePackagedShaderStage(
	const ShaderCompileDesc& desc,
	const std::filesystem::path& directory)
{
	ShaderCompileResult output;
	Path filePath;
	output.result = MakePackagedShaderPath(desc, directory, filePath);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	ShaderCompileDesc bakeDesc = desc;
	bakeDesc.options.cacheDirectory.clear();	// Disable caching for the bake operation.
	output = CompileShader(bakeDesc);

	if (!output.result.IsSuccess())
	{
		return output;
	}

	output.result = SaveCachedBytecode(filePath, output.bytecode);

	return output;
}

ShaderCompileResult ReadPackagedShaderStage(const ShaderCompileDesc& desc, const Path& directory)
{
	ShaderCompileResult output;
	Path filePath;
	output.result = MakePackagedShaderPath(desc, directory, filePath);

	if (output.result.IsSuccess() && !LoadCachedBytecode(filePath, output.bytecode))
	{
		output.result = Failure("Shader package: Missing or invalid bytecode at " + Utf8(filePath));
	}

	return output;
}

}