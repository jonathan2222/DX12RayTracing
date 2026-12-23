#pragma once

#include "Graphics/RHI/RHIPipeline.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace RS::RHI
{
	/*
		Compiled shaders in one file, for a packaged game: it has no compiler and no HLSL source.

		-packShaders <file> makes a program record every shader that it compiles, and write them when it closes. Once a pack is
		loaded, shaders come only from it. So a game must create its shaders when it starts, or they are not in its pack.
	*/
	class ShaderPack
	{
	public:
		static constexpr uint32 FormatVersion = 1;

		struct Stage
		{
			uint32				type = ShaderTypeFlag::NONE;	// One of ShaderTypeFlag.
			std::vector<uint8>	code;

			bool operator==(const Stage&) const = default;
		};

		// What tells shaders apart: the path, stages, entry points, defines and the C++ bindings.
		static std::string MakeKey(const ShaderDesc& desc);

		void Add(const ShaderDesc& desc, std::vector<Stage> stages);
		// Null if it is not in the pack.
		const std::vector<Stage>* Find(const ShaderDesc& desc) const;
		size_t GetCount() const { return m_Shaders.size(); }

		bool Save(const std::string& path, std::string* pError = nullptr) const;
		static std::optional<ShaderPack> Load(const std::string& path, std::string* pError = nullptr);

		// -------------------------------------------- What the program uses --------------------------------------------
		// Set these at startup, before the graphics device is created.
		static void StartRecording();
		static bool IsRecording();
		// From any thread. Does nothing unless recording.
		static void Record(const ShaderDesc& desc, std::vector<Stage> stages);
		static bool SaveRecorded(const std::string& path, std::string* pError = nullptr);

		// Null: shaders are compiled from their source.
		static void SetActive(std::optional<ShaderPack> pack);
		static const ShaderPack* GetActive();

	private:
		std::map<std::string, std::vector<Stage>> m_Shaders;
	};
}
