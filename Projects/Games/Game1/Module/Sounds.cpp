#include "PreCompiled.h"
#include "Sounds.h"

#include "Audio/AudioSystem.h"
#include "Audio/Filters/LowpassFilter.h"
#include "Audio/Sound.h"
#include "Core/Engine.h"

#include <filesystem>

namespace Game1::Sounds
{
	namespace
	{
		RS::Sound* Load(const std::string& file, float volume)
		{
			if (!RS::AudioSystem::Get()->IsInitialized())
				return nullptr;
			const std::string path = RS::Engine::GetDataFilePath(false) + RS_AUDIO_PATH + file;
			if (!std::filesystem::exists(path)) // CreateSound asserts.
			{
				RS_LOG_ERROR("The sound '{}' does not exist.", path);
				return nullptr;
			}
			RS::Sound* pSound = RS::AudioSystem::Get()->CreateSound(path);
			if (pSound)
				pSound->SetVolume(volume);
			return pSound;
		}
	}

	RS::Sound* GetMusic()
	{
		static RS::Sound* s_pSound = []()
			{
				RS::Sound* pSound = Load("Music/MedievalMusic.mp3", 0.018f);
				if (pSound)
				{
					pSound->SetLoop(true);
					pSound->AddFilter(new RS::LowpassFilter());
				}
				return pSound;
			}();
		return s_pSound;
	}

	RS::Sound* GetAttack()
	{
		static RS::Sound* s_pSound = Load("SoundEffects/ButtonOn.mp3", 0.015f);
		return s_pSound;
	}
}
