#pragma once

#include "DX12/Final/DXCore.h"
#include "Graphics/RHI/RHIPipeline.h"
#include "Graphics/RHI/ShaderPack.h"

#include <dxcapi.h>
#include <filesystem>

namespace RS::DX12
{
	class DXShader
	{
	public:
		~DXShader();

		/*
		* If succeeds, it will create the shader. If not, it will keep the state as it were before calling Create!
		*/
		bool Create(const RHI::ShaderDesc& description);
		void Release();
		void Invalidate();

		/*
		* Transfers and combines onership from one shader to this, validates the types. Return true if succeeded, otherwise false.
		*/
		bool Combine(DXShader& other);

		D3D12_SHADER_BYTECODE GetShaderByteCode(ShaderTypeFlag type, bool supressWarnings = false);
		IDxcBlob* GetShaderBlob(ShaderTypeFlag type, bool supressWarnings = false);
		ID3D12ShaderReflection* GetReflection(ShaderTypeFlag type, bool supressWarnings = false);

		const std::string& GetPath() const { return m_ShaderPath; }
		const std::string& GetVirtualPath() const { return m_ShaderVirtualPath; }

		const RHI::ShaderDesc& GetDescription() const { return m_Description; }

		ShaderTypeFlags GetTypes() const { return m_Types; }

	private:
		struct PartData
		{
			ShaderTypeFlags				type = ShaderTypeFlag::NONE;
			IDxcBlob* pShaderObject = nullptr;
			ID3D12ShaderReflection* pReflection = nullptr;
			IDxcBlob* pPDBData = nullptr;
			IDxcBlobUtf16* pPDBPathFromCompiler = nullptr;
		};

		struct File
		{
			std::string name;
			uint8* pData = nullptr;
			uint64 size = 0;
			bool isRShader = false;									// Preprocessed .rshader file (Shader Model 6.6).
			const RHI::ShaderBindingLayout* pBindings = nullptr;	// The C++ bindings struct of an .rshader file.

			void Release()
			{
				if (pData) delete[] pData;
				pData = nullptr;
				size = 0;
				name.clear();
			}
		};

		using EntryPointsStringArray = std::array<std::string, ShaderTypeFlag::COUNT - 1>;

		bool CreateShaderPartsFromFile(const std::filesystem::path& filePath, ShaderTypeFlags& remainingTypesToCompile,
			ShaderTypeFlags& finalTypes, ShaderTypeFlags& totalTypesSeen, bool isTheOnlyFile,
			const EntryPointsStringArray& entryPointStrings, const std::string& shaderPath,
			std::vector<PartData>& shaderPartsOut, const std::vector<std::string>& defines,
			const RHI::ShaderBindingLayout* pBindings);

		/*
		* Parse file to find the entry points. It will use the default entry points if not a custom one was specified.
		* It will ignore a type if a custom entry point was specified with an empty string.
		*/
		static ShaderTypeFlags GetShaderTypesFromFile(const File& file, const EntryPointsStringArray& entryPointStrings);
		static bool ValidateSingleFileTypes(ShaderTypeFlags types, ShaderTypeFlags typesInFile, const std::string& shaderPath);
		static bool ValidateShaderTypes(ShaderTypeFlags types);
		static bool ValidateShaderTypesMatches(ShaderTypeFlags remainingTypesToCompile, ShaderTypeFlags finalTypes, ShaderTypeFlags totalTypesSeen, const std::string& shaderPath);
		static bool CheckValidExtension(const std::filesystem::path& path);
		static bool CheckIfOnlyOneTypeIsSet(ShaderTypeFlags types);
		static std::optional<PartData> CompileShaderPart(const File& file, ShaderTypeFlags type, const EntryPointsStringArray& entryPointStrings, const std::string& shaderPath);

		static EntryPointsStringArray ConstructEntryPointsArray(const std::vector<std::pair<ShaderTypeFlags, std::string>>& customEntryPoints);

		static File ReadFile(const std::string& path, const std::vector<std::string>& defines, const RHI::ShaderBindingLayout* pBindings);
		// Checks that the constant buffer the compiler built matches the C++ bindings struct.
		static bool ValidateBindingsReflection(ID3D12ShaderReflection* pReflection, const RHI::ShaderBindingLayout& layout, const std::string& path);

		static std::string TypesToString(ShaderTypeFlags types);

	private:
		bool CreateFromPack(const RHI::ShaderPack& pack, const RHI::ShaderDesc& description);
		void SetParts(const RHI::ShaderDesc& description, std::vector<PartData> parts, ShaderTypeFlags types);

	private:
		RHI::ShaderDesc		m_Description;

		std::mutex				m_Mutex;

		ShaderTypeFlags			m_Types = ShaderTypeFlag::NONE;
		std::string				m_ShaderPath;
		std::string				m_ShaderVirtualPath;
		std::vector<PartData>	m_ShaderParts;

		// Temp data
		EntryPointsStringArray m_EntryPointStrings;
	};
}