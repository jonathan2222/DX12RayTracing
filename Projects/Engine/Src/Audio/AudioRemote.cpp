#include "PreCompiled.h"
#include "Audio/AudioRemote.h"

#include "Audio/AudioSystem.h"
#include "Core/Remote/RemoteControl.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS::AudioRemote
{
#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		using json = nlohmann::json;

		json GetState()
		{
			const AudioSystem& audio = *AudioSystem::Get();
			json volumes{ {"Master", audio.GetMasterVolume()} };
			for (size_t i = 0; i < (size_t)SoundGroup::Count; ++i)
				volumes[SoundGroupToString((SoundGroup)i)] = audio.GetGroupVolume((SoundGroup)i);
			json sounds = json::array();
			for (const AudioSystem::PlayingSound& sound : audio.GetPlayingSounds())
			{
				json entry{ {"file", sound.file}, {"group", SoundGroupToString(sound.params.group)}, {"volume", sound.params.volume},
					{"pitch", sound.params.pitch}, {"loop", sound.params.loop}, {"time", sound.time} };
				if (sound.params.is3D)
					entry["position"] = json{ sound.params.position.x, sound.params.position.y, sound.params.position.z };
				sounds.push_back(std::move(entry));
			}
			return json{ {"device", audio.GetDeviceName()}, {"volumes", std::move(volumes)}, {"muted", audio.IsMuted()},
				{"loadedFiles", audio.GetLoadedFileCount()}, {"sounds", std::move(sounds)} };
		}

		json SetVolumes(const json& params)
		{
			AudioSystem& audio = *AudioSystem::Get();
			const json volumes = params.value("volumes", json::object());
			std::vector<std::pair<int, float>> changes; // -1: the master volume.
			for (const auto& [name, value] : volumes.items())
			{
				int group = name == "Master" ? -1 : 0;
				while (group >= 0 && group < (int)SoundGroup::Count && name != SoundGroupToString((SoundGroup)group))
					++group;
				if (group == (int)SoundGroup::Count)
					throw std::runtime_error("There is no volume '" + name + "'.");
				if (!value.is_number() || value.get<float>() < 0.f)
					throw std::runtime_error("The volume '" + name + "' must be a number from 0.");
				changes.emplace_back(group, value.get<float>());
			}
			if (params.contains("muted"))
				audio.SetMuted(params["muted"].get<bool>());
			for (const auto& [group, volume] : changes)
				group < 0 ? audio.SetMasterVolume(volume) : audio.SetGroupVolume((SoundGroup)group, volume);
			return GetState();
		}
	}
#endif

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "audio.state",
			"The sound output, the volumes, and the sounds that play now with how far they are ('time', in seconds).",
			R"({"type":"object","properties":{}})" },
			[](const json&, RemoteControl::Reply reply) { reply.Ok(GetState()); });
		RemoteControl::RegisterCommand({ "audio.set_volumes",
			"Sets volumes until the application ends (1: as in the files), or silences everything with 'muted'. The answer is the state, as from audio.state.",
			R"({"type":"object","properties":{"volumes":{"type":"object","description":"Any of Master, Effects, Music and Interface, for example {\"Music\": 0.5}."},)"
			R"("muted":{"type":"boolean"}}})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(SetVolumes(params)); });
#endif
	}

	void UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::UnregisterCommand("audio.state");
		RemoteControl::UnregisterCommand("audio.set_volumes");
#endif
	}
}
