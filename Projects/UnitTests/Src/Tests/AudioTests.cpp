#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Audio/AudioSystem.h"
#include "Audio/SoundSystem.h"
#include "Core/Engine.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <Windows.h>
#include <Psapi.h>
#include <process.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <thread>

#pragma comment(lib, "Psapi.lib")

/*
	Tests for the audio system (Audio/AudioSystem.h) and the Sound component (Audio/SoundSystem.h). They render to memory
	and look at the samples, so they need no sound output and are not heard.
*/

using namespace RS;
using Catch::Approx;
using nlohmann::json;

namespace
{
	constexpr uint32 Rate = AudioSystem::OfflineSampleRate;

	// The audio system without an output, and an asset folder of the test's own.
	class TestAudio
	{
	public:
		explicit TestAudio(AudioSystem::Desc desc = { .offline = true })
			: m_Previous(Engine::GetDataFilePath(false))
			, m_Path(std::filesystem::temp_directory_path() / ("RSAudioTests_" + std::to_string(_getpid())))
		{
			std::filesystem::remove_all(m_Path);
			std::filesystem::create_directories(m_Path / "Audio");
			Engine::SetDataFilePath(m_Path.generic_string() + "/");
			AudioSystem::Get()->Init(desc);
			AudioSystem::Get()->SetListener(glm::vec3(0.f), glm::vec3(0.f, 0.f, -1.f), glm::vec3(0.f, 1.f, 0.f));
		}
		~TestAudio()
		{
			AudioSystem* pAudio = AudioSystem::Get();
			pAudio->SetMasterVolume(1.f);
			pAudio->SetMuted(false);
			for (size_t i = 0; i < (size_t)SoundGroup::Count; ++i)
				pAudio->SetGroupVolume((SoundGroup)i, 1.f);
			pAudio->Destroy();
			Engine::SetDataFilePath(m_Previous);
			std::error_code error;
			std::filesystem::remove_all(m_Path, error);
		}

		std::filesystem::path GetPath(const std::string& name) const { return m_Path / "Audio" / name; }

		// 16 bit samples: a tone, or with frequency 0 the same value all the time.
		void WriteWav(const std::string& name, float seconds, float amplitude = 0.5f, float frequency = 0.f, uint32 rate = Rate, uint16 channels = 1) const
		{
			const uint32 count = (uint32)(seconds * (float)rate);
			std::vector<int16> samples;
			for (uint32 i = 0; i < count; ++i)
			{
				const double wave = frequency > 0.f ? std::sin(2.0 * std::numbers::pi * frequency * i / rate) : 1.0;
				samples.insert(samples.end(), channels, (int16)std::lround(wave * amplitude * 32767.0));
			}
			std::ofstream file(GetPath(name), std::ios::binary);
			const auto write = [&](auto value) { file.write((const char*)&value, sizeof(value)); };
			const uint32 size = (uint32)(samples.size() * sizeof(int16));
			file << "RIFF";
			write(uint32(36 + size));
			file << "WAVEfmt ";
			write(uint32(16)); write(uint16(1)); write(channels); write(rate); write(uint32(rate * channels * 2)); write(uint16(channels * 2)); write(uint16(16));
			file << "data";
			write(size);
			file.write((const char*)samples.data(), size);
		}

	private:
		std::string m_Previous;
		std::filesystem::path m_Path;
	};

	// The loudest left and right samples of the next 'seconds'.
	glm::vec2 Listen(float seconds)
	{
		REQUIRE(AudioSystem::Get()->WaitUntilLoaded());
		glm::vec2 peak(0.f);
		for (const glm::vec2& sample : AudioSystem::Get()->Render((uint32)(seconds * (float)Rate)))
			peak = glm::max(peak, glm::abs(sample));
		AudioSystem::Get()->Update();
		return peak;
	}

	// The same after a volume or a place was changed: that takes a moment, so it does not click.
	glm::vec2 ListenSettled()
	{
		Listen(0.15f);
		return Listen(0.01f);
	}
}

TEST_CASE("Sounds play as loud and as long as they should", "[Audio]")
{
	TestAudio audio;
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Mono.wav", 0.5f);
	audio.WriteWav("Stereo.wav", 0.5f, 0.5f, 0.f, 44100, 2);
	audio.WriteWav("Slow.wav", 0.5f, 0.5f, 0.f, 22050);

	for (const char* pFile : { "Mono.wav", "Stereo.wav", "Slow.wav" })
	{
		CAPTURE(pFile);
		const SoundId sound = pAudio->Play(pFile, { .volume = 0.5f });
		REQUIRE(sound != InvalidSoundId);
		CHECK(pAudio->IsPlaying(sound));
		// From the first sample on it is not louder. Where the rate is converted the sudden start of this wave swings a bit.
		const float startPeak = Listen(0.05f).x;
		CHECK(startPeak == Approx(0.25f).margin(std::string(pFile) == "Mono.wav" ? 0.01 : 0.05));
		const glm::vec2 peak = Listen(0.35f);
		CHECK(peak.x == Approx(0.25f).margin(0.01));
		CHECK(peak.y == Approx(0.25f).margin(0.01));
		CHECK(pAudio->IsPlaying(sound));
		Listen(0.15f);
		CHECK_FALSE(pAudio->IsPlaying(sound));
		CHECK(pAudio->GetPlayingSounds().empty());
		CHECK(Listen(0.05f).x == 0.f);
		pAudio->Stop(sound); // Harmless.
		pAudio->Set(sound, {});
	}

	// Twice the pitch, half as long. Two at once add up.
	SoundId sound = pAudio->Play("Mono.wav", { .pitch = 2.f });
	const SoundId other = pAudio->Play("Mono.wav", { .volume = 0.2f });
	CHECK(Listen(0.2f).x == Approx(0.6f).margin(0.01));
	Listen(0.1f);
	CHECK_FALSE(pAudio->IsPlaying(sound));
	CHECK(pAudio->IsPlaying(other));
	pAudio->StopGameSounds();

	// One that loops does not end, and stops softly.
	sound = pAudio->Play("Mono.wav", { .loop = true });
	Listen(1.6f);
	REQUIRE(pAudio->GetPlayingSounds().size() == 1);
	CHECK(pAudio->GetPlayingSounds()[0].time == Approx(0.1f).margin(0.02));
	pAudio->Stop(sound);
	CHECK_FALSE(pAudio->IsPlaying(sound));
	const std::vector<glm::vec2> end = pAudio->Render(Rate / 50);
	float largestStep = std::abs(end.front().x - 0.5f);
	for (size_t i = 1; i < end.size(); ++i)
		largestStep = std::max(largestStep, std::abs(end[i].x - end[i - 1].x));
	CHECK(largestStep < 0.02f);
	CHECK(end.back().x == 0.f);
	pAudio->Update();
	CHECK(pAudio->GetPlayingSounds().empty());
}

TEST_CASE("Volume groups, mute, low pass and pause", "[Audio]")
{
	TestAudio audio;
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Steady.wav", 2.f);
	audio.WriteWav("High.wav", 2.f, 0.5f, 10000.f);
	const SoundId music = pAudio->Play("Steady.wav", { .loop = true, .group = SoundGroup::Music });
	CHECK(ListenSettled().x == Approx(0.5f).margin(0.01));
	pAudio->SetGroupVolume(SoundGroup::Effects, 0.f);
	CHECK(ListenSettled().x == Approx(0.5f).margin(0.01));
	pAudio->SetGroupVolume(SoundGroup::Music, 0.5f);
	CHECK(ListenSettled().x == Approx(0.25f).margin(0.01));
	pAudio->SetMasterVolume(0.5f);
	CHECK(ListenSettled().x == Approx(0.125f).margin(0.01));
	pAudio->SetMuted(true);
	CHECK(ListenSettled().x == 0.f);
	pAudio->SetMuted(false);
	pAudio->SetMasterVolume(1.f);
	pAudio->Set(music, { .volume = 0.5f, .loop = true, .group = SoundGroup::Effects }); // Moved to a group that is silent.
	CHECK(ListenSettled().x == 0.f);
	pAudio->SetGroupVolume(SoundGroup::Effects, 1.f);
	CHECK(ListenSettled().x == Approx(0.25f).margin(0.01));
	pAudio->SetGroupVolume(SoundGroup::Effects, std::numeric_limits<float>::quiet_NaN());
	CHECK(ListenSettled().x == 0.f);
	pAudio->SetGroupVolume(SoundGroup::Effects, 1.f);

	// Paused, all wait where they are, also one that starts then. A preview is heard.
	const float time = pAudio->GetPlayingSounds()[0].time;
	pAudio->SetGamePaused(true);
	const SoundId late = pAudio->Play("Steady.wav", { .volume = 0.1f });
	CHECK(Listen(3.f).x == 0.f);
	CHECK(pAudio->IsPlaying(music));
	CHECK(pAudio->IsPlaying(late));
	CHECK(pAudio->GetPlayingSounds()[0].time == time);
	pAudio->PlayPreview("Steady.wav");
	CHECK(pAudio->GetPreview() == "Steady.wav");
	CHECK(ListenSettled().x == Approx(0.5f * AudioSystem::PreviewVolume).margin(0.01));
	pAudio->StopPreview();
	CHECK(pAudio->GetPreview().empty());
	CHECK(ListenSettled().x == 0.f);
	pAudio->SetGamePaused(false);
	CHECK(ListenSettled().x == Approx(0.3f).margin(0.01));
	pAudio->StopGameSounds();

	// A low pass takes the high tone away, and nothing of a low one. It can be changed and taken off while it plays.
	SoundParams params{ .loop = true, .lowPass = 1000.f };
	const SoundId high = pAudio->Play("High.wav", params);
	const SoundId low = pAudio->Play("Steady.wav", { .volume = 0.1f, .loop = true, .lowPass = 1000.f });
	CHECK(ListenSettled().x < 0.1f);
	pAudio->Stop(low);
	params.lowPass = 0.f;
	pAudio->Set(high, params);
	CHECK(ListenSettled().x == Approx(0.5f).margin(0.02));
	params.lowPass = 500.f;
	pAudio->Set(high, params);
	CHECK(ListenSettled().x < 0.05f);
}

TEST_CASE("3D sounds have a side and fade with the distance", "[Audio]")
{
	TestAudio audio;
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Steady.wav", 5.f);
	SoundParams params{ .loop = true, .is3D = true, .position = glm::vec3(0.f, 0.f, -1.f), .minDistance = 2.f, .maxDistance = 12.f };
	const SoundId sound = pAudio->Play("Steady.wav", params);
	const auto at = [&](const glm::vec3& position)
		{
			params.position = position;
			pAudio->Set(sound, params);
			return ListenSettled();
		};
	const glm::vec2 front = at({ 0.f, 0.f, -2.f });
	CHECK(front.x == Approx(front.y).margin(0.01));
	CHECK(front.x > 0.3f);
	CHECK(at({ 0.f, 0.f, -7.f }).x == Approx(front.x * 0.5f).margin(0.01)); // Halfway.
	// At the listener it is as in the file, and passing it is no jump.
	const glm::vec2 here = at({ 0.f, 0.f, 0.f });
	CHECK(here.x == Approx(0.5f).margin(0.01));
	CHECK(glm::distance(at({ 0.05f, 0.f, 0.f }), here) < 0.03f);
	CHECK(glm::distance(at({ -0.05f, 0.f, 0.f }), here) < 0.03f);
	CHECK(at({ 0.f, 0.f, -12.f }).x < 0.001f);
	CHECK(at({ 0.f, 0.f, -500.f }).x < 0.001f);

	const glm::vec2 right = at({ 2.f, 0.f, 0.f });
	CHECK(right.y > right.x * 2.f);
	const glm::vec2 left = at({ -2.f, 0.f, 0.f });
	CHECK(left.x > left.y * 2.f);
	pAudio->SetListener(glm::vec3(0.f), glm::vec3(0.f, 0.f, 1.f), glm::vec3(0.f, 1.f, 0.f)); // Turned around.
	const glm::vec2 turned = ListenSettled();
	CHECK(turned.y > turned.x * 2.f);
}

TEST_CASE("Rapidly repeated sounds are limited and leave nothing behind", "[Audio]")
{
	TestAudio audio;
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Hit.wav", 0.3f, 0.1f, 440.f, 44100, 2);
	audio.WriteWav("Loop.wav", 0.3f, 0.1f, 440.f);
	pAudio->Preload("Hit.wav");
	REQUIRE(pAudio->WaitUntilLoaded());

	const auto getMemory = []()
		{
			PROCESS_MEMORY_COUNTERS_EX counters{};
			GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&counters, sizeof(counters));
			return (int64)counters.PrivateUsage;
		};
	const auto repeat = [&](int count)
		{
			double slowest = 0.0;
			for (int i = 0; i < count; ++i)
			{
				const auto start = std::chrono::steady_clock::now();
				REQUIRE(pAudio->Play("Hit.wav", { .lowPass = i % 2 ? 2000.f : 0.f }) != InvalidSoundId);
				slowest = std::max(slowest, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
				pAudio->Render(Rate / 240);
			}
			return slowest;
		};
	repeat(1000);
	const int64 before = getMemory();
	const double slowest = repeat(10000);
	CHECK(getMemory() - before < 4 * 1024 * 1024);
	CAPTURE(slowest);
	CHECK(slowest < 100.0); // Another program may take the processor for a while.
	CHECK(pAudio->GetPlayingSounds().size() == AudioSystem::MaxSoundsPerFile);
	CHECK(pAudio->GetLoadedFileCount() == 1);

	// Those that loop are not replaced: then there is no room. Of all files together there are 64.
	for (size_t i = 0; i < AudioSystem::MaxSoundsPerFile; ++i)
		CHECK(pAudio->Play("Loop.wav", { .loop = true }) != InvalidSoundId);
	CHECK(pAudio->Play("Loop.wav") == InvalidSoundId);
	for (int i = 0; i < 10; ++i)
	{
		const std::string name = "Other" + std::to_string(i) + ".wav";
		audio.WriteWav(name, 1.f, 0.01f);
		for (int j = 0; j < 7; ++j)
			CHECK(pAudio->Play(name) != InvalidSoundId);
	}
	CHECK(pAudio->GetPlayingSounds().size() == AudioSystem::MaxSounds);
	CHECK(pAudio->GetPlayingSounds()[0].file == "Loop.wav"); // The effects before it were replaced.

	pAudio->StopGameSounds();
	pAudio->ReleaseUnusedFiles();
	CHECK(pAudio->GetLoadedFileCount() == 0);
}

TEST_CASE("Sound files: missing, broken, changed and streamed", "[Audio]")
{
	// Without an audio system nothing happens.
	CHECK_FALSE(AudioSystem::Get()->IsInitialized());
	CHECK(AudioSystem::Get()->Play("Any.wav") == InvalidSoundId);
	AudioSystem::Get()->PlayPreview("Any.wav");
	AudioSystem::Get()->SetGamePaused(true);
	AudioSystem::Get()->Update();
	CHECK(AudioSystem::Get()->GetPlayingSounds().empty());

	Test::ErrorLogCounter errors;
	{
		TestAudio audio;
		AudioSystem* pAudio = AudioSystem::Get();
		std::ofstream(audio.GetPath("Text.mp3")) << "This is not a sound.";
		std::ofstream(audio.GetPath("Empty.wav"));
		for (const char* pFile : { "", "Missing.mp3", "Text.mp3", "Empty.wav", "../Audio" })
		{
			CAPTURE(pFile);
			CHECK(pAudio->Play(pFile) == InvalidSoundId);
			CHECK(pAudio->Play(pFile) == InvalidSoundId);
			pAudio->PlayPreview(pFile);
			CHECK(pAudio->GetPreview().empty());
		}

		// A changed file is used after its old content was forgotten.
		audio.WriteWav("Changed.wav", 0.1f, 0.5f);
		pAudio->Play("Changed.wav");
		CHECK(Listen(0.2f).x == Approx(0.5f).margin(0.01));
		audio.WriteWav("Changed.wav", 0.1f, 0.25f);
		pAudio->ReleaseUnusedFiles();
		pAudio->Play("Changed.wav");
		CHECK(Listen(0.2f).x == Approx(0.25f).margin(0.01));
	}
	{
		// A song is read while it plays: starting it does not wait for all of it, and it is not kept in memory.
		TestAudio audio;
		AudioSystem* pAudio = AudioSystem::Get();
		std::filesystem::copy_file(RS_TEST_ENGINE_ASSETS_PATH "../Projects/Games/Game1/Assets/Audio/Music/MedievalMusic.mp3", audio.GetPath("Song.mp3"));
		std::filesystem::copy_file(RS_TEST_ENGINE_ASSETS_PATH "../Projects/Games/Game1/Assets/Audio/SoundEffects/ButtonOn.mp3", audio.GetPath("Click.mp3"));
		const auto start = std::chrono::steady_clock::now();
		const SoundId song = pAudio->Play("Song.mp3", { .loop = true });
		CHECK(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < 0.5);
		REQUIRE(song != InvalidSoundId);
		CHECK(pAudio->GetLoadedFileCount() == 0);
		float peak = 0.f;
		for (int i = 0; i < 50; ++i) // Not faster than it can be read.
		{
			peak = std::max(peak, Listen(0.1f).x);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		CHECK(peak > 0.01f);
		CHECK(pAudio->IsPlaying(song));
		pAudio->Stop(song);
		Listen(0.1f);
		// It has not ended while it is not loaded, also when it does not loop.
		const SoundId once = pAudio->Play("Song.mp3");
		pAudio->PlayPreview("Song.mp3");
		for (int i = 0; i < 20; ++i)
		{
			pAudio->Render(Rate / 60);
			pAudio->Update();
			CHECK(pAudio->IsPlaying(once));
			CHECK(pAudio->GetPreview() == "Song.mp3");
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		pAudio->StopPreview();
		pAudio->Stop(once);
		Listen(0.1f);
		pAudio->Play("Click.mp3");
		CHECK(Listen(0.2f).x > 0.01f);
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Without an output sounds still take their time", "[Audio]")
{
	TestAudio audio({ .silent = true });
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Short.wav", 0.2f);
	const auto start = std::chrono::steady_clock::now();
	const auto getSeconds = [&]() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
	const SoundId sound = pAudio->Play("Short.wav");
	REQUIRE(sound != InvalidSoundId);
	while (pAudio->IsPlaying(sound) && getSeconds() < 10.0)
	{
		pAudio->Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	CHECK(getSeconds() > 0.1);
	CHECK(getSeconds() < 10.0);

	// The mixer has a thread of its own now. A streamed song that does not loop keeps playing from its first moment on.
	std::filesystem::copy_file(RS_TEST_ENGINE_ASSETS_PATH "../Projects/Games/Game1/Assets/Audio/Music/MedievalMusic.mp3", audio.GetPath("Song.mp3"));
	for (int i = 0; i < 20; ++i)
	{
		CAPTURE(i);
		pAudio->PlayPreview("Song.mp3");
		bool isPlaying = true;
		for (int frame = 0; frame < 15; ++frame)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			pAudio->Update();
			isPlaying &= pAudio->GetPreview() == "Song.mp3";
		}
		CHECK(isPlaying);
	}
}

namespace
{
	// What the test's system does in the next update.
	std::function<void(const ECS::SystemContext&)> s_Action;

	class ActionSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Action"; }
		void Update(const ECS::SystemContext& context) override
		{
			if (auto action = std::exchange(s_Action, nullptr))
				action(context);
		}
	};
}

TEST_CASE("The Sound component plays with the level", "[Audio][Scene]")
{
	TestAudio audio;
	AudioSystem* pAudio = AudioSystem::Get();
	audio.WriteWav("Music.wav", 1.f, 0.5f);
	audio.WriteWav("Hit.wav", 0.1f, 0.25f);
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	Level* pLevel = &pScenes->NewLevel("Sounds");
	const LayerId layer = pLevel->GetLayers().front().id;
	const auto add = [&](const char* pName, const SoundComponent& sound)
		{
			const ECS::Entity entity = pLevel->CreateEntity(pName, layer);
			pLevel->GetRegistry().Add<SoundComponent>(entity) = sound;
			return entity;
		};
	add("Music", { .file = "Music.wav", .loop = true, .group = SoundGroup::Music });
	add("Hit", { .file = "Hit.wav", .playOnStart = false });
	const auto update = [&]() { pScenes->Update(0.f); REQUIRE(pAudio->WaitUntilLoaded()); };
	const auto act = [&](std::function<void(const ECS::SystemContext&)> action)
		{
			s_Action = std::move(action);
			update();
			CHECK_FALSE(s_Action);
		};

	SECTION("Play, pause, stop")
	{
		update();
		CHECK(pAudio->GetPlayingSounds().empty()); // It is edited.
		pLevel->GetSystems().Add<ActionSystem>();
		pScenes->StartPlaying();
		CHECK(pAudio->GetLoadedFileCount() == 2);
		update();
		REQUIRE(pAudio->GetPlayingSounds().size() == 1);
		CHECK(ListenSettled().x == Approx(0.5f).margin(0.01));

		// The effect plays when the game says so, twice at once if need be. The music starts over.
		const ECS::Entity music = pLevel->FindEntity("Music"), hit = pLevel->FindEntity("Hit");
		act([&](const ECS::SystemContext& context)
			{
				CHECK_FALSE(SoundSystem::IsPlaying(context, hit));
				CHECK(SoundSystem::Play(context, hit) != InvalidSoundId);
				CHECK(SoundSystem::Play(context, hit) != InvalidSoundId);
				CHECK(SoundSystem::IsPlaying(context, hit));
				CHECK(SoundSystem::Play(context, music) != InvalidSoundId);
				CHECK(SoundSystem::Play(context, ECS::NullEntity) == InvalidSoundId);
			});
		CHECK(pAudio->GetPlayingSounds().size() == 3);
		Listen(0.03f); // The old music fades out.
		CHECK(Listen(0.02f).x == Approx(1.f).margin(0.02));
		Listen(0.1f);
		update();
		CHECK(pAudio->GetPlayingSounds().size() == 1);

		// Changed in Properties while it plays.
		SoundComponent& component = pLevel->GetRegistry().Get<SoundComponent>(music);
		component.volume = 0.5f;
		update();
		CHECK(ListenSettled().x == Approx(0.25f).margin(0.01));
		component.file = "Hit.wav";
		update();
		CHECK(ListenSettled().x == Approx(0.125f).margin(0.01));

		pScenes->SetPaused(true);
		update();
		CHECK(Listen(0.1f).x == 0.f);
		CHECK(pScenes->Step(1.f / 60.f));
		CHECK(Listen(0.1f).x == 0.f);
		pScenes->SetPaused(false);
		CHECK(ListenSettled().x == Approx(0.125f).margin(0.01));

		// One that is made while playing starts, and is gone with its entity.
		act([&](const ECS::SystemContext& context)
			{
				LevelCommands& commands = context.pLevel->GetCommands();
				const ECS::Entity made = commands.CreateEntity("Made", layer);
				commands.Add(made, SoundComponent{ .file = "Music.wav", .loop = true });
			});
		update();
		CHECK(pAudio->GetPlayingSounds().size() == 2);
		pLevel->DestroyEntity(pLevel->FindEntity("Made"));
		update();
		CHECK(pAudio->GetPlayingSounds().size() == 1);

		pAudio->Play("Music.wav"); // Also what has no entity stops.
		pScenes->SetPaused(true);
		pScenes->StopPlaying();
		CHECK(pAudio->GetPlayingSounds().empty());
		CHECK(pAudio->GetLoadedFileCount() == 0);
		pAudio->Play("Music.wav"); // And nothing is paused any more.
		CHECK(ListenSettled().x == Approx(0.5f).margin(0.01));
		pLevel = pScenes->GetActiveLevel();
		update();
		CHECK(pAudio->GetPlayingSounds().size() == 1);
	}

	SECTION("A new level stops the sounds of the old one")
	{
		pScenes->StartPlaying();
		update();
		pScenes->RequestLevel(""); // The same one again.
		update();
		update();
		CHECK(pAudio->GetPlayingSounds().size() == 1);
		CHECK(pAudio->GetPlayingSounds()[0].time == 0.f);
		pScenes->NewLevel("Other");
		update();
		CHECK(pAudio->GetPlayingSounds().empty());
	}

	SECTION("3D")
	{
		pLevel->DestroyEntity(pLevel->FindEntity("Music"));
		const bool is2D = GENERATE(false, true);
		CAPTURE(is2D);
		pLevel->GetSettings().dimension = is2D ? LevelDimension::TwoD : LevelDimension::ThreeD;
		add("Source", { .file = "Music.wav", .loop = true, .is3D = true, .minDistance = 2.f, .maxDistance = 12.f });
		const ECS::Entity camera = pLevel->CreateEntity("Camera", layer);
		pLevel->GetRegistry().Add<CameraComponent>(camera);
		pLevel->GetSystems().Add<ActionSystem>();
		pScenes->StartPlaying();
		const auto move = [&](const char* pName, const glm::vec3& position)
			{
				pLevel->GetRegistry().Get<TransformComponent>(pLevel->FindEntity(pName)).position = position;
				update();
				return ListenSettled();
			};
		const glm::vec2 right = move("Source", { 4.f, 0.f, 0.f });
		CHECK(right.x < right.y * 0.6f);
		CHECK(move("Source", { 13.f, 0.f, 0.f }).y < 0.001f);
		const glm::vec2 left = move("Camera", { 17.f, 0.f, 0.f });
		CHECK(left.y < left.x * 0.6f);
		// Depth matters in 3D only.
		CHECK((move("Camera", { 13.f, 0.f, 100.f }).x > 0.2f) == is2D);
		// A listener is used instead of the camera.
		const ECS::Entity listener = pLevel->CreateEntity("Listener", layer);
		pLevel->GetRegistry().Add<ListenerComponent>(listener);
		CHECK(move("Listener", { 13.f, 50.f, 0.f }).x < 0.001f);
		CHECK(move("Listener", { 13.f, 0.f, 1.f }).x > 0.2f);

		act([&](const ECS::SystemContext& context) { CHECK(SoundSystem::PlayAt(context, "Hit.wav", glm::vec3(300.f, 0.f, 0.f)) != InvalidSoundId); });
		REQUIRE(pAudio->GetPlayingSounds().size() == 2);
		CHECK(pAudio->GetPlayingSounds()[1].params.position.x == 300.f);
	}

	SECTION("In level files")
	{
		pLevel->GetRegistry().Add<ListenerComponent>(pLevel->FindEntity("Hit")).active = false;
		pLevel->GetRegistry().Get<SoundComponent>(pLevel->FindEntity("Music")).lowPass = 5000.f;
		const json document = LevelSerializer::ToJson(*pLevel);
		const LevelLoadResult result = LevelSerializer::FromJson(document);
		REQUIRE(result.pLevel);
		CHECK(result.warnings.empty());
		CHECK(LevelSerializer::ToJson(*result.pLevel) == document);
		const SoundComponent& loaded = result.pLevel->GetRegistry().Get<SoundComponent>(result.pLevel->FindEntity("Music"));
		CHECK(loaded.group == SoundGroup::Music);
		CHECK(loaded.lowPass == 5000.f);
	}

#if RS_REMOTE_CONTROL_ENABLED
	SECTION("Remote commands")
	{
		const auto run = [](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params, 100, []() {}); };
		pScenes->StartPlaying();
		update();
		json state = run("audio.state", json::object())["result"];
		CHECK(state["device"] == "offline");
		REQUIRE(state["sounds"].size() == 1);
		CHECK(state["sounds"][0]["file"] == "Music.wav");
		CHECK(state["sounds"][0]["group"] == "Music");
		state = run("audio.set_volumes", { {"volumes", { {"Music", 0.5f}, {"Master", 0.5f} }} })["result"];
		CHECK(state["volumes"] == json{ {"Master", 0.5f}, {"Effects", 1.f}, {"Music", 0.5f}, {"Interface", 1.f} });
		CHECK(ListenSettled().x == Approx(0.125f).margin(0.01));
		CHECK(run("audio.set_volumes", { {"volumes", { {"Master", 1.f}, {"Voices", 1.f} }} }).contains("error"));
		CHECK(pAudio->GetMasterVolume() == 0.5f); // Nothing of it was used.
		CHECK(run("audio.set_volumes", { {"muted", true} })["result"]["muted"] == true);
	}
#endif
	pScenes->Release();
}
