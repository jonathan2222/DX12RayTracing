#pragma once

#include <memory>
#include <typeindex>
#include <unordered_map>

namespace RS
{
	/*
		What a game remembers outside its entities, such as the score. One value per type, made with its defaults the
		first time it is asked for. It is kept when another level is loaded, and cleared when play starts and stops
		(SceneManager::GetGameState).

			struct Score { int32 points = 0; };
			SceneManager::Get()->GetGameState().Get<Score>().points += 10;
	*/
	class GameState
	{
	public:
		// The reference is valid until Clear.
		template<typename T>
		T& Get()
		{
			std::shared_ptr<void>& pValue = m_Values[typeid(T)];
			if (!pValue)
				pValue = std::make_shared<T>();
			return *static_cast<T*>(pValue.get());
		}

		void Clear() { m_Values.clear(); }

	private:
		std::unordered_map<std::type_index, std::shared_ptr<void>> m_Values; // shared_ptr<void> knows how to delete its value.
	};
}
