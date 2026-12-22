#include "PreCompiled.h"
#include "Audio/SoundSystem.h"

#include "Scene/Camera.h"
#include "Scene/Level.h"
#include "Scene/Systems.h"

namespace RS
{
	namespace
	{
		// In a 2D level the listener is in the plane of the level, which has no depth. Sounds are as far behind it as they are
		// loud: one that passes the listener goes from left to right evenly.
		glm::vec3 GetSoundPosition(const Level& level, const glm::vec3& position, float minDistance)
		{
			return level.GetSettings().Is2D() ? glm::vec3(position.x, position.y, -std::max(minDistance, 0.01f)) : position;
		}
	}

	SoundSystem* SoundSystem::Find(const ECS::SystemContext& context)
	{
		return context.pLevel ? context.pLevel->GetSystems().Get<SoundSystem>() : nullptr;
	}

	SoundParams SoundSystem::MakeParams(const Level& level, ECS::Entity entity, const SoundComponent& component)
	{
		SoundParams params;
		params.volume = component.volume;
		params.pitch = component.pitch;
		params.loop = component.loop;
		params.group = component.group;
		params.lowPass = component.lowPass;
		params.is3D = component.is3D;
		if (component.is3D)
		{
			params.minDistance = component.minDistance;
			params.maxDistance = component.maxDistance;
			params.position = GetSoundPosition(level, glm::vec3(GetRenderMatrix(level.GetRegistry(), entity)[3]), component.minDistance);
		}
		return params;
	}

	SoundId SoundSystem::PlaySource(const Level& level, ECS::Entity entity)
	{
		const SoundComponent* pComponent = level.IsValid(entity) ? level.GetRegistry().TryGet<SoundComponent>(entity) : nullptr;
		if (!pComponent)
			return InvalidSoundId;
		Source& source = m_Sources[entity];
		if (pComponent->loop || source.file != pComponent->file || source.is3D != pComponent->is3D)
			StopSource(source);
		source.file = pComponent->file;
		source.is3D = pComponent->is3D;
		const SoundId sound = AudioSystem::Get()->Play(pComponent->file, MakeParams(level, entity, *pComponent));
		if (sound != InvalidSoundId)
			source.sounds.push_back(sound);
		return sound;
	}

	void SoundSystem::StopSource(Source& source)
	{
		for (SoundId sound : source.sounds)
			AudioSystem::Get()->Stop(sound);
		source.sounds.clear();
	}

	SoundId SoundSystem::Play(const ECS::SystemContext& context, ECS::Entity entity)
	{
		SoundSystem* pSystem = Find(context);
		return pSystem ? pSystem->PlaySource(*context.pLevel, entity) : InvalidSoundId;
	}

	void SoundSystem::Stop(const ECS::SystemContext& context, ECS::Entity entity)
	{
		if (SoundSystem* pSystem = Find(context))
		{
			if (const auto it = pSystem->m_Sources.find(entity); it != pSystem->m_Sources.end())
				pSystem->StopSource(it->second);
		}
	}

	bool SoundSystem::IsPlaying(const ECS::SystemContext& context, ECS::Entity entity)
	{
		const SoundSystem* pSystem = Find(context);
		if (!pSystem)
			return false;
		const auto it = pSystem->m_Sources.find(entity);
		return it != pSystem->m_Sources.end()
			&& std::any_of(it->second.sounds.begin(), it->second.sounds.end(), [](SoundId sound) { return AudioSystem::Get()->IsPlaying(sound); });
	}

	SoundId SoundSystem::PlayAt(const ECS::SystemContext& context, const std::string& file, const glm::vec3& position, SoundParams params)
	{
		params.is3D = true;
		params.position = context.pLevel ? GetSoundPosition(*context.pLevel, position, params.minDistance) : position;
		return AudioSystem::Get()->Play(file, params);
	}

	void SoundSystem::OnStart(const ECS::SystemContext& context)
	{
		m_Sources.clear();
		context.registry.Each<SoundComponent>([](ECS::Entity, SoundComponent& component) { AudioSystem::Get()->Preload(component.file); });
	}

	void SoundSystem::OnStop(const ECS::SystemContext&)
	{
		m_Sources.clear();
		AudioSystem::Get()->StopGameSounds();
	}

	void SoundSystem::Update(const ECS::SystemContext& context)
	{
		if (!context.isPlaying || !AudioSystem::Get()->IsInitialized())
			return;
		const Level& level = *context.pLevel;
		UpdateListener(level);

		std::erase_if(m_Sources, [&](auto& entry)
			{
				if (level.IsValid(entry.first) && level.GetRegistry().Has<SoundComponent>(entry.first))
					return false;
				StopSource(entry.second);
				return true;
			});
		context.registry.Each<SoundComponent>([&](ECS::Entity entity, SoundComponent& component)
			{
				Source& source = m_Sources[entity];
				std::erase_if(source.sounds, [](SoundId sound) { return !AudioSystem::Get()->IsPlaying(sound); });
				if (!source.isStarted)
				{
					source.isStarted = true;
					if (component.playOnStart && source.sounds.empty()) // A system may have started it.
						PlaySource(level, entity);
				}
				else if (!source.sounds.empty())
				{
					if (source.file != component.file || source.is3D != component.is3D) // Changed while it plays.
					{
						StopSource(source);
						PlaySource(level, entity);
						return;
					}
					const SoundParams params = MakeParams(level, entity, component);
					for (SoundId sound : source.sounds)
						AudioSystem::Get()->Set(sound, params);
				}
			});
	}

	void SoundSystem::UpdateListener(const Level& level)
	{
		ECS::Entity listener = ECS::NullEntity;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				const ListenerComponent* pListener = listener.IsNull() ? level.GetRegistry().TryGet<ListenerComponent>(entity) : nullptr;
				if (pListener && pListener->active)
					listener = entity;
			});
		if (listener.IsNull())
			listener = FindActiveCamera(level);
		if (listener.IsNull())
			return;
		const glm::mat4 world = GetRenderMatrix(level.GetRegistry(), listener);
		const glm::vec3 position(world[3]);
		const auto direction = [](const glm::vec3& v, const glm::vec3& fallback)
			{
				const float length = glm::length(v);
				return length > 0.f ? v / length : fallback;
			};
		const glm::vec3 up = direction(glm::vec3(world[1]), glm::vec3(0.f, 1.f, 0.f));
		if (level.GetSettings().Is2D())
			AudioSystem::Get()->SetListener(glm::vec3(position.x, position.y, 0.f), glm::vec3(0.f, 0.f, -1.f), direction(glm::vec3(up.x, up.y, 0.f), glm::vec3(0.f, 1.f, 0.f)));
		else
			AudioSystem::Get()->SetListener(position, direction(-glm::vec3(world[2]), glm::vec3(0.f, 0.f, -1.f)), up);
	}
}
