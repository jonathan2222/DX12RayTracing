#include "PreCompiled.h"
#include "Audio/AudioSystem.h"

#include "Audio/Miniaudio.h"
#include "Core/Engine.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <thread>
#include <unordered_map>

namespace RS
{
	namespace
	{
		constexpr uint32 ChannelCount = 2;
		// Compressed music of about half a minute. Decoded, a song takes a hundred megabytes.
		constexpr uintmax_t MaxDecodedFileSize = 512 * 1024;
		constexpr uint32 FadeOutMilliseconds = 10;	// So a sound that is stopped does not click.
		// How much softer the ear that is turned away hears. With this what is in front is about as loud as what is beside.
		constexpr float Directionality = 0.7f;

		float Clean(float value, float min, float max, float fallback) { return std::isfinite(value) ? std::clamp(value, min, max) : fallback; }
	}

	const char* SoundGroupToString(SoundGroup group)
	{
		switch (group)
		{
		case SoundGroup::Effects:	return "Effects";
		case SoundGroup::Music:		return "Music";
		case SoundGroup::Interface:	return "Interface";
		default:					return "Unknown";
		}
	}

	// miniaudio keeps pointers to these, so they never move.
	struct AudioSystem::Voice
	{
		ma_sound	sound = {};
		ma_lpf_node	lowPass = {};
		bool		hasLowPass = false;	// 'lowPass' is initialized, but may be bypassed.
		bool		isInitialized = false;
		bool		isPreview = false;
		bool		isStopping = false;
		std::string	file;
		SoundParams	params;

		Voice() = default;
		Voice(const Voice&) = delete;
		Voice& operator=(const Voice&) = delete;
		~Voice()
		{
			if (isInitialized)
				ma_sound_uninit(&sound);
			if (hasLowPass)
				ma_lpf_node_uninit(&lowPass, nullptr);
		}
	};

	struct AudioSystem::File
	{
		std::string	path;
		bool		isStreamed = false;
		bool		isBroken = false;	// Missing, or not a sound. It was logged.
		bool		isLoaded = false;	// 'sound' is initialized. It is never played: it keeps the decoded file in memory.
		ma_sound	sound = {};

		File() = default;
		File(const File&) = delete;
		File& operator=(const File&) = delete;
		~File()
		{
			if (isLoaded)
				ma_sound_uninit(&sound);
		}
	};

	struct AudioSystem::State
	{
		ma_context		context = {};
		bool			hasContext = false;
		ma_engine		engine = {};
		ma_sound_group	game = {};								// Everything but the preview. Stopped while the game is paused.
		ma_sound_group	groups[(size_t)SoundGroup::Count] = {};	// Into 'game'.
		bool			isOffline = false;
		bool			isPaused = false;
		glm::vec3		listenerPosition = glm::vec3(0.f);
		SoundId			lastId = InvalidSoundId;
		SoundId			preview = InvalidSoundId;
		std::map<SoundId, std::unique_ptr<Voice>>			voices;	// Oldest first.
		std::unordered_map<std::string, std::unique_ptr<File>>	files;
	};

	AudioSystem::AudioSystem() = default;
	AudioSystem::~AudioSystem() = default;

	AudioSystem* AudioSystem::Get()
	{
		static AudioSystem s_Instance;
		return &s_Instance;
	}

	void AudioSystem::Init(const Desc& desc)
	{
		if (m_pState)
			return;
		m_pState = std::make_unique<State>();
		State& state = *m_pState;
		state.isOffline = desc.offline;

		const auto initEngine = [&](bool silent)
			{
				ma_engine_config config = ma_engine_config_init();
				config.channels = ChannelCount;
				config.gainSmoothTimeInMilliseconds = 10;
				config.defaultVolumeSmoothTimeInPCMFrames = 480;
				if (desc.offline)
				{
					config.noDevice = MA_TRUE;
					config.sampleRate = OfflineSampleRate;
				}
				else if (silent)
				{
					const ma_backend backend = ma_backend_null;
					if (ma_context_init(&backend, 1, nullptr, &state.context) != MA_SUCCESS)
						return false;
					state.hasContext = true;
					config.pContext = &state.context;
				}
				return ma_engine_init(&config, &state.engine) == MA_SUCCESS;
			};
		bool isInitialized = initEngine(desc.silent);
		if (!isInitialized && !desc.silent && !desc.offline)
		{
			RS_LOG_WARNING("There is no working sound output, so nothing is heard.");
			isInitialized = initEngine(true);
		}
		if (!isInitialized)
		{
			RS_LOG_ERROR("Failed to start the audio system. There is no sound.");
			if (state.hasContext)
				ma_context_uninit(&state.context);
			m_pState.reset();
			return;
		}

		ma_sound_group_init(&state.engine, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &state.game);
		for (size_t i = 0; i < (size_t)SoundGroup::Count; ++i)
		{
			ma_sound_group_init(&state.engine, MA_SOUND_FLAG_NO_SPATIALIZATION, &state.game, &state.groups[i]);
			ma_sound_group_set_volume(&state.groups[i], m_GroupVolumes[i]);
		}
		ApplyMasterVolume();
		RS_LOG_INFO("Started the audio system: {}, {} Hz.", GetDeviceName(), ma_engine_get_sample_rate(&state.engine));
	}

	void AudioSystem::Destroy()
	{
		if (!m_pState)
			return;
		State& state = *m_pState;
		state.voices.clear();
		state.files.clear();
		for (ma_sound_group& group : state.groups)
			ma_sound_group_uninit(&group);
		ma_sound_group_uninit(&state.game);
		ma_engine_uninit(&state.engine);
		if (state.hasContext)
			ma_context_uninit(&state.context);
		m_pState.reset();
		RS_LOG_INFO("Stopped the audio system.");
	}

	void AudioSystem::Update()
	{
		if (!m_pState)
			return;
		std::erase_if(m_pState->voices, [](const auto& entry)
			{
				const ma_sound& sound = entry.second->sound;
				return entry.second->isStopping ? !ma_sound_is_playing(&sound) : ma_sound_at_end(&sound) == MA_TRUE;
			});
	}

	std::string AudioSystem::FindFile(const std::string& file)
	{
		if (file.empty())
			return "";
		for (bool internal : { false, true })
		{
			const std::string path = Engine::GetDataFilePath(internal) + RS_AUDIO_PATH + file;
			std::error_code error;
			if (std::filesystem::is_regular_file(path, error))
				return path;
		}
		return "";
	}

	AudioSystem::File* AudioSystem::GetFile(const std::string& file)
	{
		std::unique_ptr<File>& pFile = m_pState->files[file];
		if (pFile)
			return pFile.get();
		pFile = std::make_unique<File>();
		pFile->path = FindFile(file);
		if (pFile->path.empty())
		{
			pFile->isBroken = true;
			RS_LOG_WARNING("There is no sound '{}' in the Audio folder.", file);
			return pFile.get();
		}
		std::error_code error;
		pFile->isStreamed = std::filesystem::file_size(pFile->path, error) > MaxDecodedFileSize;
		if (pFile->isStreamed)
			return pFile.get();

		const std::wstring path = std::filesystem::path(pFile->path).wstring();
		const ma_result result = ma_sound_init_from_file_w(&m_pState->engine, path.c_str(),
			MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT, nullptr, nullptr, &pFile->sound);
		pFile->isLoaded = result == MA_SUCCESS;
		pFile->isBroken = !pFile->isLoaded;
		if (pFile->isBroken)
			RS_LOG_WARNING("The sound '{}' cannot be played: {}.", file, ma_result_description(result));
		return pFile.get();
	}

	void AudioSystem::Preload(const std::string& file)
	{
		if (m_pState && !file.empty())
			GetFile(file);
	}

	// Where the sound goes: through its low pass if it has one, to its group.
	void AudioSystem::Connect(Voice& voice)
	{
		State& state = *m_pState;
		ma_node* pTarget = voice.isPreview ? ma_engine_get_endpoint(&state.engine) : &state.groups[(size_t)voice.params.group];
		if (voice.params.lowPass > 0.f)
		{
			const uint32 sampleRate = ma_engine_get_sample_rate(&state.engine);
			const double cutoff = Clean(voice.params.lowPass, 20.f, (float)sampleRate * 0.45f, 20.f);
			const ma_lpf_node_config config = ma_lpf_node_config_init(ChannelCount, sampleRate, cutoff, 2);
			if (voice.hasLowPass)
				ma_lpf_node_reinit(&config.lpf, &voice.lowPass);
			else
				voice.hasLowPass = ma_lpf_node_init(ma_engine_get_node_graph(&state.engine), &config, nullptr, &voice.lowPass) == MA_SUCCESS;
			if (voice.hasLowPass)
			{
				ma_node_attach_output_bus(&voice.lowPass, 0, pTarget, 0);
				pTarget = &voice.lowPass;
			}
		}
		ma_node_attach_output_bus(&voice.sound, 0, pTarget, 0);
	}

	namespace
	{
		void ApplyParams(ma_sound& sound, const SoundParams& params)
		{
			ma_sound_set_volume(&sound, Clean(params.volume, 0.f, 100.f, 0.f));
			ma_sound_set_pitch(&sound, Clean(params.pitch, 0.01f, 100.f, 1.f));
			ma_sound_set_looping(&sound, params.loop);
			if (params.is3D)
			{
				const float minDistance = Clean(params.minDistance, 0.f, 1e9f, 0.f);
				ma_sound_set_position(&sound, params.position.x, params.position.y, params.position.z);
				ma_sound_set_min_distance(&sound, minDistance);
				ma_sound_set_max_distance(&sound, std::max(Clean(params.maxDistance, 0.f, 1e9f, 0.f), minDistance + 0.001f));
			}
		}
	}

	// At the listener itself a sound has no side. Without this it would jump from one to the other when it passes.
	void AudioSystem::ApplyDirectionality(Voice& voice)
	{
		if (!voice.params.is3D)
			return;
		const float distance = glm::distance(voice.params.position, m_pState->listenerPosition);
		const float full = std::max(voice.params.minDistance, 0.01f);
		ma_sound_set_directional_attenuation_factor(&voice.sound, Directionality * Clean(distance / full, 0.f, 1.f, 1.f));
	}

	bool AudioSystem::InitVoice(Voice& voice)
	{
		const File* pFile = GetFile(voice.file);
		if (pFile->isBroken)
			return false;
		const std::wstring path = std::filesystem::path(pFile->path).wstring();
		ma_uint32 flags = MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT | (pFile->isStreamed ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE);
		if (!voice.params.is3D)
			flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
		const ma_result result = ma_sound_init_from_file_w(&m_pState->engine, path.c_str(), flags, nullptr, nullptr, &voice.sound);
		if (result != MA_SUCCESS)
		{
			m_pState->files[voice.file]->isBroken = true;
			RS_LOG_WARNING("The sound '{}' cannot be played: {}.", voice.file, ma_result_description(result));
			return false;
		}
		voice.isInitialized = true;
		if (voice.params.is3D)
		{
			ma_sound_set_attenuation_model(&voice.sound, ma_attenuation_model_linear);
			ma_sound_set_doppler_factor(&voice.sound, 0.f);
		}
		ApplyParams(voice.sound, voice.params);
		ApplyDirectionality(voice);
		Connect(voice);
		return ma_sound_start(&voice.sound) == MA_SUCCESS;
	}

	SoundId AudioSystem::Play(const std::string& file, const SoundParams& params)
	{
		if (!m_pState || file.empty())
			return InvalidSoundId;
		State& state = *m_pState;
		Update(); // Those that have ended make room.

		size_t count = 0, sameFileCount = 0;
		auto oldest = state.voices.end(), oldestOfFile = state.voices.end();
		for (auto it = state.voices.begin(); it != state.voices.end(); ++it)
		{
			const Voice& voice = *it->second;
			if (voice.isPreview)
				continue;
			const bool isSameFile = voice.file == file;
			++count;
			sameFileCount += isSameFile;
			if (voice.params.loop && !voice.isStopping)
				continue;
			if (oldest == state.voices.end())
				oldest = it;
			if (isSameFile && oldestOfFile == state.voices.end())
				oldestOfFile = it;
		}
		if (sameFileCount >= MaxSoundsPerFile || count >= MaxSounds)
		{
			const auto replaced = sameFileCount >= MaxSoundsPerFile ? oldestOfFile : oldest;
			if (replaced == state.voices.end())
				return InvalidSoundId; // They all loop.
			state.voices.erase(replaced);
		}

		auto pVoice = std::make_unique<Voice>();
		pVoice->file = file;
		pVoice->params = params;
		if (!InitVoice(*pVoice))
			return InvalidSoundId;
		const SoundId id = ++state.lastId;
		state.voices.emplace(id, std::move(pVoice));
		return id;
	}

	void AudioSystem::Stop(SoundId sound)
	{
		if (!m_pState)
			return;
		const auto it = m_pState->voices.find(sound);
		if (it == m_pState->voices.end() || it->second->isStopping)
			return;
		it->second->isStopping = true;
		ma_sound_stop_with_fade_in_milliseconds(&it->second->sound, FadeOutMilliseconds);
	}

	bool AudioSystem::IsPlaying(SoundId sound) const
	{
		if (!m_pState)
			return false;
		const auto it = m_pState->voices.find(sound);
		return it != m_pState->voices.end() && !it->second->isStopping && !ma_sound_at_end(&it->second->sound);
	}

	void AudioSystem::Set(SoundId sound, const SoundParams& params)
	{
		if (!m_pState)
			return;
		const auto it = m_pState->voices.find(sound);
		if (it == m_pState->voices.end() || it->second->isStopping || it->second->params == params)
			return;
		Voice& voice = *it->second;
		const bool reconnect = voice.params.group != params.group || voice.params.lowPass != params.lowPass;
		const bool is3D = voice.params.is3D;
		voice.params = params;
		voice.params.is3D = is3D;
		ApplyParams(voice.sound, voice.params);
		ApplyDirectionality(voice);
		if (reconnect)
			Connect(voice);
	}

	void AudioSystem::SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up)
	{
		if (!m_pState)
			return;
		ma_engine_listener_set_position(&m_pState->engine, 0, position.x, position.y, position.z);
		ma_engine_listener_set_direction(&m_pState->engine, 0, forward.x, forward.y, forward.z);
		ma_engine_listener_set_world_up(&m_pState->engine, 0, up.x, up.y, up.z);
		m_pState->listenerPosition = position;
		for (const auto& [id, pVoice] : m_pState->voices)
			ApplyDirectionality(*pVoice);
	}

	void AudioSystem::ApplyMasterVolume()
	{
		if (m_pState)
			ma_engine_set_volume(&m_pState->engine, m_IsMuted ? 0.f : m_MasterVolume);
	}

	void AudioSystem::SetMasterVolume(float volume)
	{
		m_MasterVolume = Clean(volume, 0.f, 100.f, 0.f);
		ApplyMasterVolume();
	}

	void AudioSystem::SetMuted(bool muted)
	{
		m_IsMuted = muted;
		ApplyMasterVolume();
	}

	void AudioSystem::SetGroupVolume(SoundGroup group, float volume)
	{
		m_GroupVolumes[(size_t)group] = Clean(volume, 0.f, 100.f, 0.f);
		if (m_pState)
			ma_sound_group_set_volume(&m_pState->groups[(size_t)group], m_GroupVolumes[(size_t)group]);
	}

	void AudioSystem::SetGamePaused(bool paused)
	{
		if (!m_pState || m_pState->isPaused == paused)
			return;
		m_pState->isPaused = paused;
		// The mixer does not read what goes into a stopped group, so every sound stays where it is.
		if (paused)
			ma_sound_group_stop(&m_pState->game);
		else
			ma_sound_group_start(&m_pState->game);
	}

	void AudioSystem::StopGameSounds()
	{
		if (m_pState)
			std::erase_if(m_pState->voices, [](const auto& entry) { return !entry.second->isPreview; });
	}

	void AudioSystem::ReleaseUnusedFiles()
	{
		if (!m_pState)
			return;
		Update();
		std::erase_if(m_pState->files, [&](const auto& entry)
			{
				return std::none_of(m_pState->voices.begin(), m_pState->voices.end(), [&](const auto& voice) { return voice.second->file == entry.first; });
			});
	}

	void AudioSystem::PlayPreview(const std::string& file)
	{
		StopPreview();
		if (!m_pState || file.empty())
			return;
		ReleaseUnusedFiles(); // The file may have been changed since it was played last.
		auto pVoice = std::make_unique<Voice>();
		pVoice->file = file;
		pVoice->isPreview = true;
		pVoice->params.volume = PreviewVolume;
		if (!InitVoice(*pVoice))
			return;
		m_pState->preview = ++m_pState->lastId;
		m_pState->voices.emplace(m_pState->preview, std::move(pVoice));
	}

	void AudioSystem::StopPreview()
	{
		if (m_pState)
			Stop(std::exchange(m_pState->preview, InvalidSoundId));
	}

	std::string AudioSystem::GetPreview() const
	{
		return m_pState && IsPlaying(m_pState->preview) ? m_pState->voices.at(m_pState->preview)->file : "";
	}

	std::vector<AudioSystem::PlayingSound> AudioSystem::GetPlayingSounds() const
	{
		std::vector<PlayingSound> sounds;
		if (!m_pState)
			return sounds;
		for (const auto& [id, pVoice] : m_pState->voices)
		{
			if (pVoice->isPreview || !IsPlaying(id))
				continue;
			float time = 0.f;
			ma_sound_get_cursor_in_seconds(&pVoice->sound, &time);
			sounds.push_back({ id, pVoice->file, pVoice->params, time });
		}
		return sounds;
	}

	size_t AudioSystem::GetLoadedFileCount() const
	{
		return m_pState ? (size_t)std::count_if(m_pState->files.begin(), m_pState->files.end(), [](const auto& entry) { return entry.second->isLoaded; }) : 0;
	}

	std::string AudioSystem::GetDeviceName() const
	{
		if (!m_pState)
			return "none";
		if (m_pState->isOffline)
			return "offline";
		if (m_pState->hasContext)
			return "silent";
		char name[MA_MAX_DEVICE_NAME_LENGTH + 1] = "unknown";
		ma_device_get_name(ma_engine_get_device(&m_pState->engine), ma_device_type_playback, name, sizeof(name), nullptr);
		return name;
	}

	std::vector<glm::vec2> AudioSystem::Render(uint32 frameCount)
	{
		std::vector<glm::vec2> samples(frameCount, glm::vec2(0.f));
		if (m_pState && m_pState->isOffline)
			ma_engine_read_pcm_frames(&m_pState->engine, samples.data(), frameCount, nullptr);
		return samples;
	}

	bool AudioSystem::WaitUntilLoaded() const
	{
		if (!m_pState)
			return true;
		const auto isLoading = [](const ma_sound& sound)
			{
				return sound.pResourceManagerDataSource && ma_resource_manager_data_source_result(sound.pResourceManagerDataSource) == MA_BUSY;
			};
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (std::any_of(m_pState->files.begin(), m_pState->files.end(), [&](const auto& entry) { return entry.second->isLoaded && isLoading(entry.second->sound); })
			|| std::any_of(m_pState->voices.begin(), m_pState->voices.end(), [&](const auto& entry) { return isLoading(entry.second->sound); }))
		{
			if (std::chrono::steady_clock::now() > end)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}
}
