#include "PreCompiled.h"
#include "DXShader.h"

#include "Utils/Utils.h"
#include "Core/LaunchArguments.h"
#include "Graphics/RHI/RHIShaderPreprocessor.h"

#include <fstream>
#include <sstream>
#include <atomic>
#include <unordered_set>

namespace RS::DX12::_ShaderInternal
{
	// The code of a shader that did not come from the compiler.
	class CodeBlob final : public IDxcBlob
	{
	public:
		explicit CodeBlob(const std::vector<uint8>& code) : m_Code(code) {}

		LPVOID STDMETHODCALLTYPE GetBufferPointer() override { return m_Code.data(); }
		SIZE_T STDMETHODCALLTYPE GetBufferSize() override { return m_Code.size(); }

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** ppObject) override
		{
			if (!ppObject)
				return E_POINTER;
			*ppObject = nullptr;
			if (id != __uuidof(IUnknown) && id != __uuidof(IDxcBlob))
				return E_NOINTERFACE;
			*ppObject = static_cast<IDxcBlob*>(this);
			AddRef();
			return S_OK;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return ++m_References; }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const ULONG left = --m_References;
			if (left == 0)
				delete this;
			return left;
		}

	private:
		std::vector<uint8>	m_Code;
		std::atomic<ULONG>	m_References = 1;
	};

	struct ShaderTypeInfo
	{
		ShaderTypeFlags type;
		const char* name;
		const char* defaultEntryPoint;
		const char* typeStr; // e.g vs gs ps etc.
		const char* extension;
	};

#define DEF_SHADER_TYPE(type, name, defaultEntryPoint, typeStr, extension) {type, name, defaultEntryPoint, typeStr, extension},
	constexpr ShaderTypeInfo g_ShaderTypeInfos[] = {
#include "DXShaderTypes.h"
	};
#undef DEF_SHADER_TYPE

#define DEF_SHADER_TYPE(type, name, defaultEntryPoint, typeStr, extension) name,
	constexpr const char* g_ShaderTypeNames[] = {
#include "DXShaderTypes.h"
	};
#undef DEF_SHADER_TYPE

#define DEF_SHADER_TYPE(type, name, defaultEntryPoint, typeStr, extension) defaultEntryPoint,
	constexpr const char* g_ShaderTypeDefaultEntryPoints[] = {
#include "DXShaderTypes.h"
	};
#undef DEF_SHADER_TYPE

#define DEF_SHADER_TYPE(type, name, defaultEntryPoint, typeStr, extension) typeStr,
	constexpr const char* g_ShaderTypeStrs[] = {
#include "DXShaderTypes.h"
	};
#undef DEF_SHADER_TYPE

#define DEF_SHADER_TYPE(type, name, defaultEntryPoint, typeStr, extension) extension,
	constexpr const char* g_ShaderTypeExtensions[] = {
	".hlsl",
#include "DXShaderTypes.h"
	};
#undef DEF_SHADER_TYPE
}

RS::DX12::DXShader::~DXShader()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	for (auto& part : m_ShaderParts)
	{
		if (part.pPDBData || part.pPDBPathFromCompiler || part.pReflection || part.pShaderObject || part.type)
			LOG_ERROR("Shader part was not released!");
	}
}

bool RS::DX12::DXShader::Create(const RHI::ShaderDesc& description)
{
	if (!ValidateShaderTypes(description.typeFlags))
		return false;
	if (const RHI::ShaderPack* pPack = RHI::ShaderPack::GetActive())
		return CreateFromPack(*pPack, description);

	std::string shaderPath = RS::RHI::Shader::GetDiskPath(description.path, description.isInternalPath);

	if (LaunchArguments::Contains(LaunchParams::logShaderDebug))
		LOG_INFO("Compiling shader with types: {}, Path: {}", TypesToString(description.typeFlags), shaderPath);

	EntryPointsStringArray entryPointsStringArray = ConstructEntryPointsArray(description.customEntryPoints);

	// Path can be a path to a folder or a path with a filename (including or excluding the extension). Like this:
	// shaderPasses/coolShaderPass or shaderPasses/coolShaderPass.ps (for pixel shader) or a generic shaderPasses/coolShaderPass.hlsl
	// In this case 'coolShaderPass' migh be a folder, or it might be the name of the shader files, all of which uses the same name.
	// It might also be that the shader only has one file, but has different entry points within it for the different shader types.

	ShaderTypeFlags remainingTypesToCompile = description.typeFlags;
	ShaderTypeFlags totalTypesSeen = ShaderTypeFlag::NONE;
	ShaderTypeFlags types = ShaderTypeFlag::NONE;

	std::vector<PartData> shaderParts;

	auto path = std::filesystem::path(shaderPath);
	if (std::filesystem::is_directory(path)) // Folder with multiple shader files, with different names and extensions.
	{
		if (std::filesystem::is_empty(path))
		{
			LOG_ERROR("Found shader folder, but it is empty! Path: {}", shaderPath.c_str());
			return false;
		}

		for (const auto& entry : std::filesystem::directory_iterator(path))
		{
			if (!CreateShaderPartsFromFile(entry.path(), remainingTypesToCompile,
				types, totalTypesSeen, false, entryPointsStringArray, shaderPath, shaderParts, description.defines, description.bindings))
				return false;
		}

		if (!ValidateShaderTypesMatches(remainingTypesToCompile, types, totalTypesSeen, shaderPath))
			return false;
	}
	else if (path.extension().empty() == false) // Single file.
	{
		if (std::filesystem::exists(path))
		{
			if (!CreateShaderPartsFromFile(path, remainingTypesToCompile,
				types, totalTypesSeen, true, entryPointsStringArray, shaderPath, shaderParts, description.defines, description.bindings))
				return false;
		}
		else
		{
			const auto currentWorkingDirPath = std::filesystem::current_path().string();
			LOG_ERROR("Could not find shader file! Path: {} from current working directory {}", shaderPath.c_str(), currentWorkingDirPath.c_str());
			return false;
		}
	}
	else // Assume there are multiple shader files with the same name but different extensions.
	{
		auto stem = path.stem();
		auto pathDir = path.parent_path();
		for (const auto& entry : std::filesystem::directory_iterator(pathDir))
		{
			auto filePath = entry.path();
			auto eStem = filePath.stem();
			if (eStem == stem)
			{
				if (!CreateShaderPartsFromFile(filePath, remainingTypesToCompile,
					types, totalTypesSeen, false, entryPointsStringArray, shaderPath, shaderParts, description.defines, description.bindings))
					return false;
			}
		}

		if (!ValidateShaderTypesMatches(remainingTypesToCompile, types, totalTypesSeen, shaderPath))
			return false;

	}

	if (RHI::ShaderPack::IsRecording())
	{
		std::vector<RHI::ShaderPack::Stage> stages;
		for (const PartData& part : shaderParts)
		{
			const uint8* pCode = static_cast<const uint8*>(part.pShaderObject->GetBufferPointer());
			stages.push_back({ part.type.GetConst(), std::vector<uint8>(pCode, pCode + part.pShaderObject->GetBufferSize()) });
		}
		RHI::ShaderPack::Record(description, std::move(stages));
	}
	SetParts(description, std::move(shaderParts), types);
	return true;
}

bool RS::DX12::DXShader::CreateFromPack(const RHI::ShaderPack& pack, const RHI::ShaderDesc& description)
{
	const std::vector<RHI::ShaderPack::Stage>* pStages = pack.Find(description);
	if (!pStages)
	{
		LOG_ERROR("The shader '{}' is not in the game's shader pack. A game must create all of its shaders when it starts, so Build Game finds them. Wanted: {}",
			description.path, RHI::ShaderPack::MakeKey(description));
		return false;
	}

	std::vector<PartData> parts;
	ShaderTypeFlags types = ShaderTypeFlag::NONE;
	for (const RHI::ShaderPack::Stage& stage : *pStages)
	{
		PartData part;
		part.type = stage.type;
		part.pShaderObject = new _ShaderInternal::CodeBlob(stage.code);
		parts.push_back(part);
		types |= stage.type;
	}
	SetParts(description, std::move(parts), types);
	return true;
}

void RS::DX12::DXShader::SetParts(const RHI::ShaderDesc& description, std::vector<PartData> parts, ShaderTypeFlags types)
{
	if (m_ShaderParts.empty() == false)
		Release();
	std::lock_guard<std::mutex> lock(m_Mutex);
	m_ShaderParts = std::move(parts);
	m_ShaderVirtualPath = description.path;
	m_ShaderPath = RS::RHI::Shader::GetDiskPath(description.path, description.isInternalPath); // Mainly for debug purposes.
	m_Types = types;
	m_EntryPointStrings = ConstructEntryPointsArray(description.customEntryPoints);
	m_Description = description;
}

void RS::DX12::DXShader::Release()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	for (PartData& part : m_ShaderParts)
	{
		DX12_RELEASE(part.pPDBData);
		DX12_RELEASE(part.pPDBPathFromCompiler);
		DX12_RELEASE(part.pReflection);
		DX12_RELEASE(part.pShaderObject);
		part.type = ShaderTypeFlag::NONE;
	}
	m_ShaderPath = "";
}

void RS::DX12::DXShader::Invalidate()
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	for (PartData& part : m_ShaderParts)
	{
		part.pPDBData = nullptr;
		part.pPDBPathFromCompiler = nullptr;;
		part.pReflection = nullptr;
		part.pShaderObject = nullptr;
		part.type = ShaderTypeFlag::NONE;
	}
	m_ShaderPath = "";
}

bool RS::DX12::DXShader::Combine(DXShader& other)
{
	std::lock_guard<std::mutex> lock(m_Mutex);

	ShaderTypeFlags overlappingTypes = m_Types & other.m_Types;
	if (overlappingTypes)
	{
		LOG_ERROR("Failed to combine shaders! Types overlap!");
		return false;
	}

	auto it = m_ShaderParts.insert(m_ShaderParts.end(), other.m_ShaderParts.begin(), other.m_ShaderParts.end());
	if (it == m_ShaderParts.end())
		return false;

	// TODO: Might want to split this into an array?
	m_ShaderPath += other.m_ShaderPath;
	m_Types |= other.m_Types;

	other.Invalidate();

	return true;
}

D3D12_SHADER_BYTECODE RS::DX12::DXShader::GetShaderByteCode(ShaderTypeFlag type, bool supressWarnings)
{
	IDxcBlob* pShaderObject = GetShaderBlob(type, supressWarnings);
	if (pShaderObject)
		return CD3DX12_SHADER_BYTECODE(pShaderObject->GetBufferPointer(), pShaderObject->GetBufferSize());
	return CD3DX12_SHADER_BYTECODE(nullptr, 0);
}

IDxcBlob* RS::DX12::DXShader::GetShaderBlob(ShaderTypeFlag type, bool supressWarnings)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	if (!Utils::IsPowerOfTwo(type))
	{
		LOG_ERROR("Trying to fetch shader blob using multiple types! Type: {}", TypesToString(type));
		return nullptr;
	}

	for (const PartData& part : m_ShaderParts)
	{
		if (part.type & type)
			return part.pShaderObject;
	}

	if (!supressWarnings)
		LOG_WARNING("Fetching non-existing shader blob type! Type: {}", TypesToString(type));
	return nullptr;
}

ID3D12ShaderReflection* RS::DX12::DXShader::GetReflection(ShaderTypeFlag type, bool supressWarnings)
{
	std::lock_guard<std::mutex> lock(m_Mutex);
	if (!Utils::IsPowerOfTwo(type))
	{
		LOG_ERROR("Trying to fetch shader reflection using multiple types! Type: {}", TypesToString(type));
		return nullptr;
	}

	for (const PartData& part : m_ShaderParts)
	{
		if (part.type & type)
			return part.pReflection;
	}

	if (!supressWarnings)
		LOG_WARNING("Fetching non-existing shader reflection type! Type: {}", TypesToString(type));
	return nullptr;
}

bool RS::DX12::DXShader::CreateShaderPartsFromFile(const std::filesystem::path& filePath, ShaderTypeFlags& remainingTypesToCompile,
	ShaderTypeFlags& finalTypes, ShaderTypeFlags& totalTypesSeen, bool isTheOnlyFile,
	const EntryPointsStringArray& entryPointStrings, const std::string& shaderPath, std::vector<PartData>& shaderPartsOut,
	const std::vector<std::string>& defines, const RHI::ShaderBindingLayout* pBindings)
{
	// Load shader and its types.
	if (!CheckValidExtension(filePath))
	{
		LOG_ERROR("Extension is not supported as a shader file! FilePath: {}", filePath.string());
		return false;
	}

	File file = ReadFile(filePath.string(), defines, pBindings);
	if (!file.pData)
		return false;

	ShaderTypeFlags typesInFile = GetShaderTypesFromFile(file, entryPointStrings);

	totalTypesSeen |= typesInFile;

	// Check for duplicates (from different files) if AUTO was enabled.
	if (typesInFile & finalTypes)
	{
		std::string duplicateTypesStr = TypesToString(typesInFile & finalTypes);
		LOG_WARNING("Duplicate types found! Choosing the first one. Current Duplicate types: {}, FilePath: {}", duplicateTypesStr, filePath.string());
		typesInFile = typesInFile & ~(typesInFile & finalTypes);
	}

	// Fetch types to compile.
	ShaderTypeFlags currentTypes = remainingTypesToCompile;
	if (currentTypes == ShaderTypeFlag::Auto)
	{
		currentTypes = typesInFile;

		if (isTheOnlyFile && !ValidateShaderTypes(currentTypes))
			return false;
	}

	// Can validate the types earlier for single file shaders.
	if (isTheOnlyFile && !ValidateSingleFileTypes(currentTypes, typesInFile, shaderPath))
		return false;

	// Compile shaders.
	// TODO: Use a TriBool instead.
	uint8 result = 3; // 2: true
	for (uint32 typeIndex = 0; typeIndex < ShaderTypeFlag::COUNT; typeIndex++)
	{
		ShaderTypeFlags typeToCheck = 1 << typeIndex;
		if ((typeToCheck & currentTypes) & typesInFile)
		{
			std::optional<PartData> partData = CompileShaderPart(file, typeToCheck, entryPointStrings, shaderPath);
			if (partData.has_value())
				shaderPartsOut.push_back(partData.value());

			result &= partData.has_value() ? 1 : 0;
			if (result)
			{
				if (remainingTypesToCompile != ShaderTypeFlag::Auto)
					remainingTypesToCompile = remainingTypesToCompile & ~typeToCheck;
				finalTypes |= typeToCheck;
			}
		}
	}

	file.Release();

	if (result == 3 && LaunchArguments::Contains(LaunchParams::logShaderDebug))
		LOG_WARNING("No match of types in shader file! Path: {}", filePath.string());

	return result != 0;
}

RS::ShaderTypeFlags RS::DX12::DXShader::GetShaderTypesFromFile(const File& file, const EntryPointsStringArray& entryPointStrings)
{
	ShaderTypeFlags types = ShaderTypeFlag::NONE;
	if (!file.pData || file.size == 0)
		return types;

	if (LaunchArguments::Contains(LaunchParams::logShaderDebug))
		LOG_INFO("Parsing file: {}", file.name);

	// TODO: Make this code pretty. By using tokens and loop through them to check if they match. Then we can extend it to preprocess the shaders with more functionality.

	constexpr uint32 typeCount = ShaderTypeFlag::COUNT - 1;
	std::array<std::string, typeCount> entryPointStringsToSearch;
	for (uint32 i = 0; i < typeCount; i++)
		entryPointStringsToSearch[i] = entryPointStrings[i].empty() ? "" : entryPointStrings[i] + '(';

	uint32 cIndex = 0;
	std::unordered_set<uint8> typeIndexMatches;
	for (uint64 i = 0; i < file.size; ++i)
	{
		char c = ((char*)file.pData)[i];
		bool found = false;
		for (uint8 typeIndex = 0; typeIndex < typeCount; ++typeIndex)
		{
			uint32 len = (uint32)entryPointStringsToSearch[typeIndex].length();
			if (len > 0 && cIndex < len && c == entryPointStringsToSearch[typeIndex][cIndex])
			{
				if (cIndex != 0 && !typeIndexMatches.count(typeIndex))
					continue;

				found = true;
				cIndex++;
				typeIndexMatches.insert(typeIndex);
				if (cIndex == len) // Match!!
				{
					uint32 typeFlag = 1 << typeIndex;
					if ((ShaderTypeFlag::MASK & typeFlag) && !(typeFlag & ShaderTypeFlag::Auto))
					{
						types |= typeFlag;
						if (LaunchArguments::Contains(LaunchParams::logShaderDebug))
							LOG_INFO("\tFound type {}", TypesToString(typeFlag));
					}
					else
					{
						LOG_WARNING("Shader Parser Failed! Type is not supported!");
					}
				}
				break;
			}
		}
		if (!found)
		{
			cIndex = 0;
			typeIndexMatches.clear();
		}
	}

	return types;
}

bool RS::DX12::DXShader::ValidateSingleFileTypes(ShaderTypeFlags types, ShaderTypeFlags typesInFile, const std::string& shaderPath)
{
	ShaderTypeFlags combine = types & typesInFile;
	if (combine == 0)
	{
		std::string typeToFind = TypesToString(types);
		LOG_ERROR("No type matches the ones in the shader file! Types to find: {}, Path: {}", typeToFind, shaderPath);
		return false;
	}
	else if (combine != (types | typesInFile))
	{
		if ((~types) & typesInFile)
		{
			std::string unusedTypes = TypesToString((~types) & typesInFile);
			LOG_WARNING("Not all shader types in the file are used! Unused types: {}, Path: {}", unusedTypes, shaderPath);
		}
		else if (types & (~typesInFile))
		{
			std::string missingTypes = TypesToString(types & (~typesInFile));
			LOG_ERROR("One or more types are not in the shader file! Missing types: {}, Path: {}", missingTypes, shaderPath);
			return false;
		}
	}
	return true;
}

bool RS::DX12::DXShader::ValidateShaderTypes(ShaderTypeFlags types)
{
	if (types == ShaderTypeFlag::NONE)
	{
		LOG_ERROR("Invalid shader types. Zero shader types were used!");
		return false;
	}
	else if (types == ShaderTypeFlag::Auto)
	{
		return true;
	}

	if ((types & ShaderTypeFlag::Compute) && (types & ~ShaderTypeFlag::Compute))
	{
		LOG_ERROR("Cannot have a compute shader together with other types!");
		return false;
	}

	return true;
}

bool RS::DX12::DXShader::ValidateShaderTypesMatches(ShaderTypeFlags remainingTypesToCompile, ShaderTypeFlags finalTypes, ShaderTypeFlags totalTypesSeen, const std::string& shaderPath)
{
	if ((totalTypesSeen & (~finalTypes)) != ShaderTypeFlag::NONE)
	{
		std::string unusedTypes = TypesToString(totalTypesSeen & (~finalTypes));
		LOG_WARNING("There are one or more shader types that are unused in the files! Unused types: {}, Path {}", unusedTypes, shaderPath);
	}

	if (remainingTypesToCompile != ShaderTypeFlag::Auto && remainingTypesToCompile != ShaderTypeFlag::NONE)
	{
		std::string remainingTypesToCompileStr = TypesToString(remainingTypesToCompile);
		LOG_ERROR("Could not find all types. Remaining types are left! Remaining types: {}, Path: {}", remainingTypesToCompileStr, shaderPath);
		return false;
	}

	return true;
}

bool RS::DX12::DXShader::CheckValidExtension(const std::filesystem::path& path)
{
	if (path.has_extension())
	{
		std::filesystem::path extension = path.extension();
		for (auto& ext : _ShaderInternal::g_ShaderTypeExtensions)
		{
			if (ext == extension)
				return true;
		}
		if (extension == RHI::ShaderPreprocessor::Extension)
			return true;
	}
	return false;
}

bool RS::DX12::DXShader::CheckIfOnlyOneTypeIsSet(ShaderTypeFlags type)
{
	return Utils::IsPowerOfTwo(type);
}

std::optional<RS::DX12::DXShader::PartData> RS::DX12::DXShader::CompileShaderPart(const File& file, ShaderTypeFlags type,
	const EntryPointsStringArray& entryPointStrings, const std::string& shaderPath)
{
	std::string typeStr = TypesToString(type);
	if (!CheckIfOnlyOneTypeIsSet(type))
	{
		LOG_ERROR("Cannot compile a shader part with multiple types! Types passed: {}, Path: {}", typeStr, shaderPath);
		return {};
	}

	// These objects are not thread safe, create a speparate instance for each thread.
	Microsoft::WRL::ComPtr<IDxcUtils> utils;
	Microsoft::WRL::ComPtr<IDxcIncludeHandler> includeHandler;
	Microsoft::WRL::ComPtr<IDxcCompiler3> pCompiler;
	{ // TODO: Move this outside of here and in to an initialize function that all shaders uses. Shader library class?
		DXCallVerbose(DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(utils.ReleaseAndGetAddressOf())));
		DXCallVerbose(utils->CreateDefaultIncludeHandler(includeHandler.ReleaseAndGetAddressOf()));
		DXCallVerbose(DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&pCompiler)));
	}

	std::filesystem::path path(file.name);
	std::wstring directory = path.parent_path().wstring();
	std::wstring sourceName = file.name.empty() ? L"" : Utils::ToWString(file.name);
	std::wstring entryPoint = L"Main";
	std::wstring version = file.isRShader ? L"6_6" : L"6_0";
	std::vector<LPCWSTR> arguments;

	uint32 typeIndex = Utils::IndexOfPow2Bit(type);

	// Entry point
	{
		arguments.push_back(L"-E");

		entryPoint = Utils::ToWString(entryPointStrings[typeIndex]);
		arguments.push_back(entryPoint.c_str());
	}

	{ // Target Profile
		arguments.push_back(L"-T");

		version = Utils::ToWString(_ShaderInternal::g_ShaderTypeStrs[typeIndex]) + L"_" + version;
		arguments.push_back(version.c_str());
	}

	// -shaderDebug: keep debug info and reflection inside the shader blob, so RenderDoc and PIX can show the HLSL source,
	// variable names and constant buffer layouts, and can step through the shader. Works in every build configuration.
	static const bool s_EmbedShaderDebugInfo = []()
		{
			const bool enabled = LaunchArguments::Contains(LaunchParams::shaderDebug);
			if (enabled)
				RS_LOG_INFO("Shader debug info is embedded in compiled shaders (-shaderDebug).");
			return enabled;
		}();
	if (s_EmbedShaderDebugInfo)
	{
		arguments.push_back(L"-Qembed_debug");
	}
	else
	{
		// Strip data from the shader blob (can still retrive it from the compile results)
		arguments.push_back(L"-Qstrip_debug");
		arguments.push_back(L"-Qstrip_reflect");
	}
	//arguments.push_back(L"-Qstrip_priv");
	arguments.push_back(L"-Qstrip_rootsignature");

	arguments.push_back(DXC_ARG_WARNINGS_ARE_ERRORS); //-WX
	arguments.push_back(DXC_ARG_DEBUG); //-Zi
	//arguments.push_back(L"-Fd");
	//arguments.push_back(L"<pdbPath>");
	//arguments.push_back(L"-Fre");
	//arguments.push_back(L"<reflectionPath>");
	arguments.push_back(DXC_ARG_PACK_MATRIX_ROW_MAJOR); //-Zp

	arguments.push_back(L"-I");
	arguments.push_back(directory.c_str());

	if (!file.name.empty())
	{
		arguments.push_back(DXC_ARG_DEBUG_NAME_FOR_SOURCE);
		arguments.push_back(sourceName.c_str());
	}

	//for (const std::wstring& define : defines)
	//{
	//	arguments.push_back(L"-D");
	//	arguments.push_back(define.c_str());
	//}

	if (LaunchArguments::Contains(LaunchParams::logShaderDebug))
		LOG_INFO("Compiling shader part {}", typeStr);

	DxcBuffer sourceBuffer;
	sourceBuffer.Ptr = file.pData;
	sourceBuffer.Size = file.size;
	sourceBuffer.Encoding = 0;

	ComPtr<IDxcResult> pCompileResult;
	DXCall(pCompiler->Compile(&sourceBuffer, arguments.data(), (uint32)arguments.size(), includeHandler.Get(), IID_PPV_ARGS(pCompileResult.GetAddressOf())));

	{
		HRESULT hr;
		pCompileResult->GetStatus(&hr);

		// Assumes default utf8 encoding, use IDxcUtf16 with -encoding utf16
		ComPtr<IDxcBlobUtf8> errorMsgs;
		DXCallVerbose(pCompileResult->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errorMsgs), nullptr));

		if (errorMsgs && errorMsgs->GetStringLength())
		{
			const char* compileErrors = (const char*)errorMsgs->GetStringPointer();
			LOG_ERROR("Failed to compile shader part! Type: {}, Path: {}\nCompile returned HRESULT: {:#10x}, Errors/Warnings:\n{}", typeStr, file.name, hr, compileErrors);
			return {};
		}

		if (FAILED(hr))
		{
			LOG_ERROR("Failed to compile shader! Type: {}, Path: {}", typeStr, file.name);
			return {};
		}
	}

	PartData partData;
	partData.type = type;

	// Get shader object that should be passed to DX12.
	DXCallVerbose(pCompileResult->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&partData.pShaderObject), nullptr));

	// Generate PDB data for use in PIX for debugging.
	DXCallVerbose(pCompileResult->GetOutput(DXC_OUT_PDB, IID_PPV_ARGS(&partData.pPDBData), &partData.pPDBPathFromCompiler));
	// TODO: Write contents of the pdbData blob to a file for the path 'pdbPathFromCompiler'

	// Generate reflection of shader.
	{
		ComPtr<IDxcBlob> reflection;
		DXCallVerbose(pCompileResult->GetOutput(DXC_OUT_REFLECTION, IID_PPV_ARGS(&reflection), nullptr));

		DxcBuffer reflectionData =
		{
			reflection->GetBufferPointer(),
			reflection->GetBufferSize(),
			0U
		};

		DXCallVerbose(utils->CreateReflection(&reflectionData, IID_PPV_ARGS(&partData.pReflection)));
	}

	if (file.pBindings && partData.pReflection && !ValidateBindingsReflection(partData.pReflection, *file.pBindings, file.name))
	{
		DX12_RELEASE(partData.pReflection);
		DX12_RELEASE(partData.pShaderObject);
		DX12_RELEASE(partData.pPDBData);
		DX12_RELEASE(partData.pPDBPathFromCompiler);
		return {};
	}

	//m_ShaderParts.push_back(partData);

	return partData;
}

RS::DX12::DXShader::EntryPointsStringArray RS::DX12::DXShader::ConstructEntryPointsArray(const std::vector<std::pair<ShaderTypeFlags, std::string>>& customEntryPoints)
{
	EntryPointsStringArray result;
	constexpr uint32 typeCount = ShaderTypeFlag::COUNT - 1;

	// Fill entryPoints with default entry points and custom entry points if they exist.
	for (uint32 i = 0; i < typeCount; i++)
	{
		auto it = std::find_if(customEntryPoints.begin(), customEntryPoints.end(),
			[&](const std::pair<ShaderTypeFlags, std::string>& entry)->bool {
				return Utils::IndexOfPow2Bit(entry.first) == i;
			});

		if (it == customEntryPoints.end())
			result[i] = _ShaderInternal::g_ShaderTypeDefaultEntryPoints[i];
		else
			result[i] = it->second;
	}

	if (LaunchArguments::Contains(LaunchParams::logShaderDebug))
	{
		std::string entryPoints;
		for (uint32 i = 0; i < result.size(); i++)
			entryPoints += (i == 0 ? "" : ", ") + result[i];
		LOG_INFO("Using entry point set: {}", entryPoints);
	}

	return result;
}

RS::DX12::DXShader::File RS::DX12::DXShader::ReadFile(const std::string& path, const std::vector<std::string>& defines, const RHI::ShaderBindingLayout* pBindings)
{
	File file;
	if (std::filesystem::exists(path) == false)
	{
		LOG_ERROR("Shader file does not exist! Path: {}", path.c_str());
		return file;
	}

	std::ifstream stream(path, std::ios::binary);
	if (!stream.is_open())
	{
		LOG_ERROR("Failed to read shader file! Path: {}", path);
		return file;
	}
	std::string source((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

	// For debug purposes.
	file.name = path;

	// .rshader files: generate the bindings declarations (see RHIShaderPreprocessor.h).
	if (RHI::ShaderPreprocessor::IsRShaderPath(path))
	{
		std::string processed;
		std::string error;
		if (!RHI::ShaderPreprocessor::Process(source, path, pBindings, processed, error))
		{
			LOG_ERROR("Failed to preprocess shader '{}':\n{}", path, error);
			file.name.clear();
			return file;
		}
		source = std::move(processed);
		file.isRShader = true;
		file.pBindings = pBindings;
	}

	// Get defines string
	std::string definesStr;
	for (const std::string& define : defines)
		definesStr += Utils::Format("#define {}\n", define);

	const std::string data = definesStr + source;
	file.size = data.size();
	file.pData = new uint8[file.size];
	memcpy(file.pData, data.data(), file.size);
	return file;
}

bool RS::DX12::DXShader::ValidateBindingsReflection(ID3D12ShaderReflection* pReflection, const RHI::ShaderBindingLayout& layout, const std::string& path)
{
	ID3D12ShaderReflectionConstantBuffer* pBuffer = pReflection->GetConstantBufferByName(RHI::ShaderBindingLayout::ConstantBufferName);
	D3D12_SHADER_BUFFER_DESC bufferDesc = {};
	if (!pBuffer || FAILED(pBuffer->GetDesc(&bufferDesc)))
		return true; // The stage does not read the constant buffer.

	bool valid = true;
	for (const RHI::ShaderBindingEntry& entry : layout.GetEntries())
	{
		if (entry.kind == RHI::ShaderBindingKind::Constant)
			continue;
		const std::string name = RHI::IsResource(entry.kind) ? "RS_Index_" + entry.name : entry.name;
		ID3D12ShaderReflectionVariable* pVariable = pBuffer->GetVariableByName(name.c_str());
		D3D12_SHADER_VARIABLE_DESC variableDesc = {};
		if (!pVariable || FAILED(pVariable->GetDesc(&variableDesc)))
			continue;
		if (variableDesc.StartOffset != entry.cbufferOffset)
		{
			LOG_ERROR("Shader '{}': '{}' of the bindings struct '{}' is at byte {} in the constant buffer, but the engine packs it at byte {}. "
				"This is an engine bug in ShaderBindingLayout.", path, entry.name, layout.GetName(), variableDesc.StartOffset, entry.cbufferOffset);
			valid = false;
		}
	}
	if (bufferDesc.Size > layout.GetConstantBufferSize())
	{
		LOG_ERROR("Shader '{}': the bindings constant buffer is {} bytes, but the engine uploads {}.", path, bufferDesc.Size, layout.GetConstantBufferSize());
		valid = false;
	}
	return valid;
}

std::string RS::DX12::DXShader::TypesToString(ShaderTypeFlags types)
{
	std::string result;

	const uint32 typeCountWihtoutAUTO = ShaderTypeFlag::COUNT - 1;
	uint32 processedCount = 0;
	for (uint32 typeIndex = 0; typeIndex < typeCountWihtoutAUTO; typeIndex++)
	{
		if ((1 << typeIndex) & types)
		{
			result += (processedCount++ == 0 ? "" : " | ") + std::string(_ShaderInternal::g_ShaderTypeNames[typeIndex]);
		}
	}

	if (types & ShaderTypeFlag::Auto)
	{
		result += (processedCount++ == 0 ? "" : " | ") + std::string("AUTO");
	}

	if (!result.empty())
	{
		std::for_each(result.begin(), result.end(), [](char& c) {
			c = (char)std::toupper((unsigned char)c);
			});
	}

	return result;
}
