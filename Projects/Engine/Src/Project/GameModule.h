#pragma once

namespace RS
{
	/*
		A game's code, as the editor and the game's executable see it. A game implements it in a static library
		("<Game>Module", see GameModuleProject in premake5-helper.lua) and passes it to RSE::RunEditor in its own editor
		executable, and to RS::RunGame (GameApp.h) in the game's. Projects/Games/Game1/Module is an example.
	*/
	class GameModule
	{
	public:
		virtual ~GameModule() = default;

		// Matches "module" in the project file (Project.h).
		virtual const char* GetName() const = 0;
		// Describes the game's components (ComponentReflection::Register). Called once, after the built-in ones.
		virtual void RegisterComponents() = 0;
		// Registers the game's systems (SystemRegistry::Register), which every level then gets. Called once, after
		// RegisterComponents.
		virtual void RegisterSystems() {}
	};
}
