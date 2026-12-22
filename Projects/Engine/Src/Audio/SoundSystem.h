#pragma once

#include "Audio/AudioSystem.h"
#include "ECS/System.h"
#include "Scene/Components.h"

#include <unordered_map>

namespace RS
{
	/*
		Plays the Sound components of a level (Scene/Components.h), and has them follow their entities. For systems:

			SoundSystem::Play(context, door);								// The Sound of an entity.
			SoundSystem::PlayAt(context, "SoundEffects/Hit.mp3", point);	// A sound of its own, at a place in the level.

		An entity that is destroyed takes its sounds with it. For the sound of its end, use PlayAt or AudioSystem::Play.
		When the level stops playing so do all sounds of the game. While it is paused they wait.
	*/
	class SoundSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Sound"; }
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Late; } // Where things are is known then.
		void OnStart(const ECS::SystemContext& context) override;
		void OnStop(const ECS::SystemContext& context) override;
		void Update(const ECS::SystemContext& context) override;

		// Plays the entity's Sound. One that loops starts over; any other is added to those of it that still play.
		static SoundId Play(const ECS::SystemContext& context, ECS::Entity entity);
		static void Stop(const ECS::SystemContext& context, ECS::Entity entity);
		static bool IsPlaying(const ECS::SystemContext& context, ECS::Entity entity);
		// 'params.is3D' and 'params.position' do not matter.
		static SoundId PlayAt(const ECS::SystemContext& context, const std::string& file, const glm::vec3& position, SoundParams params = {});

	private:
		struct Source
		{
			std::vector<SoundId> sounds;
			std::string file;		// Of 'sounds'.
			bool is3D = false;
			bool isStarted = false;	// "Play On Start" is done.
		};

		static SoundSystem* Find(const ECS::SystemContext& context);
		static SoundParams MakeParams(const Level& level, ECS::Entity entity, const SoundComponent& component);
		SoundId PlaySource(const Level& level, ECS::Entity entity);
		void StopSource(Source& source);
		void UpdateListener(const Level& level);

		std::unordered_map<ECS::Entity, Source> m_Sources;
	};
}
