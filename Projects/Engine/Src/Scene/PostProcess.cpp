#include "PreCompiled.h"
#include "Scene/PostProcess.h"

namespace RS
{
	namespace
	{
		std::vector<PostProcesses::Effect> s_Effects;
		uint32 s_Version = 0;
	}

	void PostProcesses::Register(const std::string& name, const std::string& shader, bool isInternal)
	{
		++s_Version;
		const auto it = std::find_if(s_Effects.begin(), s_Effects.end(), [&](const Effect& effect) { return effect.name == name; });
		if (it != s_Effects.end())
			*it = { name, shader, isInternal };
		else
			s_Effects.push_back({ name, shader, isInternal });
	}

	const std::vector<PostProcesses::Effect>& PostProcesses::GetAll()
	{
		return s_Effects;
	}

	void PostProcesses::Reset()
	{
		if (s_Effects.empty())
			return;
		++s_Version;
		s_Effects.clear();
	}

	uint32 PostProcesses::GetVersion()
	{
		return s_Version;
	}
}
