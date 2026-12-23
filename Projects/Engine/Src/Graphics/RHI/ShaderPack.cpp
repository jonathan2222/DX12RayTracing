#include "PreCompiled.h"
#include "Graphics/RHI/ShaderPack.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace RS::RHI
{
	namespace
	{
		constexpr char Magic[4] = { 'R', 'S', 'S', 'P' };
		// Of one text or shader. A broken file must not ask for all of the memory.
		constexpr uint32 MaxBlockSize = 64u * 1024u * 1024u;

		std::mutex					s_RecordMutex;
		std::optional<ShaderPack>	s_Recorded;
		std::optional<ShaderPack>	s_Active;

		// The same in every build (std::hash does not promise that).
		uint64 HashText(const std::string& text)
		{
			uint64 hash = 14695981039346656037ull;
			for (const char c : text)
				hash = (hash ^ (uint8)c) * 1099511628211ull;
			return hash;
		}

		void WriteUInt(std::ostream& stream, uint32 value) { stream.write(reinterpret_cast<const char*>(&value), sizeof(value)); }
		void WriteBlock(std::ostream& stream, const void* pData, size_t size)
		{
			WriteUInt(stream, (uint32)size);
			stream.write(static_cast<const char*>(pData), (std::streamsize)size);
		}

		bool ReadUInt(std::istream& stream, uint32& outValue) { return (bool)stream.read(reinterpret_cast<char*>(&outValue), sizeof(outValue)); }
		template<typename Container>
		bool ReadBlock(std::istream& stream, Container& outData)
		{
			uint32 size = 0;
			if (!ReadUInt(stream, size) || size > MaxBlockSize)
				return false;
			outData.resize(size);
			return size == 0 || (bool)stream.read(reinterpret_cast<char*>(outData.data()), size);
		}

		bool Fail(std::string* pError, const std::string& message)
		{
			if (pError)
				*pError = message;
			return false;
		}
	}

	std::string ShaderPack::MakeKey(const ShaderDesc& desc)
	{
		std::string key = (desc.isInternalPath ? "engine:" : "game:") + desc.path + "|" + std::to_string(desc.typeFlags.GetConst());
		for (const auto& [type, entryPoint] : desc.customEntryPoints)
			key += "|entry " + std::to_string(type.GetConst()) + "=" + entryPoint;
		std::vector<std::string> defines = desc.defines;
		std::sort(defines.begin(), defines.end());
		for (const std::string& define : defines)
			key += "|define " + define;
		if (desc.bindings)
			key += "|bindings " + desc.bindings->GetName() + "=" + std::to_string(HashText(desc.bindings->GenerateHLSLDeclarations()));
		return key;
	}

	void ShaderPack::Add(const ShaderDesc& desc, std::vector<Stage> stages)
	{
		m_Shaders[MakeKey(desc)] = std::move(stages);
	}

	const std::vector<ShaderPack::Stage>* ShaderPack::Find(const ShaderDesc& desc) const
	{
		const auto it = m_Shaders.find(MakeKey(desc));
		return it != m_Shaders.end() ? &it->second : nullptr;
	}

	bool ShaderPack::Save(const std::string& path, std::string* pError) const
	{
		const std::filesystem::path filePath(path);
		std::error_code ec;
		if (filePath.has_parent_path())
			std::filesystem::create_directories(filePath.parent_path(), ec);
		std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
		if (!file)
			return Fail(pError, "Could not open '" + path + "' for writing.");
		file.write(Magic, sizeof(Magic));
		WriteUInt(file, FormatVersion);
		WriteUInt(file, (uint32)m_Shaders.size());
		for (const auto& [key, stages] : m_Shaders)
		{
			WriteBlock(file, key.data(), key.size());
			WriteUInt(file, (uint32)stages.size());
			for (const Stage& stage : stages)
			{
				WriteUInt(file, stage.type);
				WriteBlock(file, stage.code.data(), stage.code.size());
			}
		}
		file.close();
		return file || Fail(pError, "Could not write '" + path + "'.");
	}

	std::optional<ShaderPack> ShaderPack::Load(const std::string& path, std::string* pError)
	{
		std::ifstream file(std::filesystem::path(path), std::ios::binary);
		if (!file)
		{
			Fail(pError, "Could not open '" + path + "'.");
			return std::nullopt;
		}

		char magic[4] = {};
		uint32 version = 0;
		uint32 count = 0;
		if (!file.read(magic, sizeof(magic)) || !std::equal(magic, magic + 4, Magic) || !ReadUInt(file, version))
		{
			Fail(pError, "'" + path + "' is not a shader pack.");
			return std::nullopt;
		}
		if (version != FormatVersion)
		{
			Fail(pError, "'" + path + "' is a shader pack of version " + std::to_string(version) + "; this build reads version " + std::to_string(FormatVersion) + ".");
			return std::nullopt;
		}

		ShaderPack pack;
		bool isValid = ReadUInt(file, count);
		for (uint32 i = 0; isValid && i < count; ++i)
		{
			std::string key;
			uint32 stageCount = 0;
			isValid = ReadBlock(file, key) && ReadUInt(file, stageCount) && stageCount <= ShaderTypeFlag::COUNT;
			std::vector<Stage> stages(isValid ? stageCount : 0);
			for (Stage& stage : stages)
			{
				isValid = isValid && ReadUInt(file, stage.type) && ReadBlock(file, stage.code);
			}
			pack.m_Shaders[key] = std::move(stages);
		}
		if (!isValid)
		{
			Fail(pError, "The shader pack '" + path + "' is damaged.");
			return std::nullopt;
		}
		return pack;
	}

	void ShaderPack::StartRecording()
	{
		std::lock_guard<std::mutex> lock(s_RecordMutex);
		s_Recorded.emplace();
	}

	bool ShaderPack::IsRecording()
	{
		std::lock_guard<std::mutex> lock(s_RecordMutex);
		return s_Recorded.has_value();
	}

	void ShaderPack::Record(const ShaderDesc& desc, std::vector<Stage> stages)
	{
		std::lock_guard<std::mutex> lock(s_RecordMutex);
		if (s_Recorded)
			s_Recorded->Add(desc, std::move(stages));
	}

	bool ShaderPack::SaveRecorded(const std::string& path, std::string* pError)
	{
		std::lock_guard<std::mutex> lock(s_RecordMutex);
		if (!s_Recorded)
			return Fail(pError, "No shaders were recorded.");
		if (!s_Recorded->Save(path, pError))
			return false;
		s_Recorded.reset();
		return true;
	}

	void ShaderPack::SetActive(std::optional<ShaderPack> pack) { s_Active = std::move(pack); }
	const ShaderPack* ShaderPack::GetActive() { return s_Active ? &*s_Active : nullptr; }
}
