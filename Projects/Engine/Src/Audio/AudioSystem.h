#pragma once

#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	// What is turned up or down together.
	enum class SoundGroup : uint8
	{
		Effects,
		Music,
		Interface,
		Count
	};
	const char* SoundGroupToString(SoundGroup group);

	// A sound that plays. It is harmless to use one that has ended.
	using SoundId = uint64;
	inline constexpr SoundId InvalidSoundId = 0;

	struct SoundParams
	{
		float		volume = 1.f;			// 1: as in the file.
		float		pitch = 1.f;			// 2: twice as fast, and an octave higher.
		bool		loop = false;
		SoundGroup	group = SoundGroup::Effects;
		float		lowPass = 0.f;			// Hz. What is higher is made softer, which sounds muffled. 0: off.
		// With a place in the level: it comes from the left or the right, and fades with the distance to the listener.
		bool		is3D = false;
		glm::vec3	position = glm::vec3(0.f);
		float		minDistance = 1.f;		// Full volume up to here,
		float		maxDistance = 50.f;		// and silent from here on.

		bool operator==(const SoundParams&) const = default;
	};

	/*
		Plays sound files (mp3, wav and flac, mono or stereo) from the Audio folder of the application, or the engine's.

			AudioSystem::Get()->Play("SoundEffects/Door.mp3", { .volume = 0.5f });

		In a level, use the Sound component and SoundSystem (Audio/SoundSystem.h) instead: those know where things are.

		Everything is mixed into one output on a thread of its own. Files are loaded in the background: small ones once, decoded,
		for all that play them; large ones are read while they play. A sound whose file is not ready starts when it is.

		At most MaxSounds play at once, and MaxSoundsPerFile of the same file. One more replaces the oldest that does not loop.

		For the main thread. Before Init, as in tools without sound, everything does nothing.
	*/
	class AudioSystem
	{
	public:
		static constexpr size_t MaxSounds = 64;
		static constexpr size_t MaxSoundsPerFile = 8;

		struct Desc
		{
			bool silent = false;	// Plays in real time, but is not heard.
			bool offline = false;	// Plays only in Render, for tests.
		};

		static AudioSystem* Get();

		void Init(const Desc& desc);
		void Destroy();
		bool IsInitialized() const { return m_pState != nullptr; }
		// Once per frame: forgets the sounds that have ended.
		void Update();

		// ------------------------------------------------- Sounds -------------------------------------------------
		// InvalidSoundId if it cannot be played. A file that is missing or broken is logged once.
		SoundId Play(const std::string& file, const SoundParams& params = {});
		void Stop(SoundId sound);
		bool IsPlaying(SoundId sound) const;	// Also while the game is paused.
		// Changes a sound that plays. All but 'is3D' can change.
		void Set(SoundId sound, const SoundParams& params);
		// Starts loading a file, so its first sound is not late.
		void Preload(const std::string& file);
		// Where 3D sounds are heard from.
		void SetListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up);

		// ------------------------------------------------- Volumes -------------------------------------------------
		void SetMasterVolume(float volume);
		float GetMasterVolume() const { return m_MasterVolume; }
		void SetGroupVolume(SoundGroup group, float volume);
		float GetGroupVolume(SoundGroup group) const { return m_GroupVolumes[(size_t)group]; }
		// Silences everything, and keeps the volumes.
		void SetMuted(bool muted);
		bool IsMuted() const { return m_IsMuted; }

		// --------------------------------------------- The game as a whole ---------------------------------------------
		// SceneManager calls these. A paused sound goes on where it was.
		void SetGamePaused(bool paused);
		void StopGameSounds();
		// Forgets the files that nothing plays. They are read again the next time.
		void ReleaseUnusedFiles();

		// Plays a file for the editor, one at a time. It is not part of the game: it ignores the group volumes and the pause.
		// Music files are mastered loud, so it is turned down.
		static constexpr float PreviewVolume = 0.2f;
		void PlayPreview(const std::string& file);
		void StopPreview();
		// The file of the preview that plays. Empty if there is none.
		std::string GetPreview() const;

		// ------------------------------------------------- Tools -------------------------------------------------
		struct PlayingSound
		{
			SoundId		id = InvalidSoundId;
			std::string	file;
			SoundParams	params;
			float		time = 0.f;	// Seconds into the file.
		};
		std::vector<PlayingSound> GetPlayingSounds() const;	// Without the preview.
		size_t GetLoadedFileCount() const;
		std::string GetDeviceName() const;
		// The path of a file in the Audio folder of the application, else the engine's. Empty if neither has it.
		static std::string FindFile(const std::string& file);

		// Only with Desc::offline: what is heard next, as left and right samples at 48 kHz.
		static constexpr uint32 OfflineSampleRate = 48000;
		std::vector<glm::vec2> Render(uint32 frameCount);
		// Waits until every file is loaded. False if that takes longer than some seconds.
		bool WaitUntilLoaded() const;

	private:
		struct Voice;
		struct File;
		struct State;

		AudioSystem();
		~AudioSystem();

		File* GetFile(const std::string& file);
		bool InitVoice(Voice& voice);
		void Connect(Voice& voice);
		void ApplyDirectionality(Voice& voice);
		void ApplyMasterVolume();

		std::unique_ptr<State>	m_pState;
		float					m_MasterVolume = 1.f;
		float					m_GroupVolumes[(size_t)SoundGroup::Count] = { 1.f, 1.f, 1.f };
		bool					m_IsMuted = false;
	};
}
