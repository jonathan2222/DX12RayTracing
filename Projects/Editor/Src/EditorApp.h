#pragma once

#include <string>

namespace RS
{
	class GameModule;
}

namespace RSE
{
	struct EditorAppDesc
	{
		RS::GameModule* pModule = nullptr;	// Null: only the engine's components.
		std::string defaultProject;			// Used without -project. Empty: no project.
	};

	// The whole editor application: call it from main() and return its result. Non-zero if the project could not be
	// opened.
	int RunEditor(int argc, char* argv[], const EditorAppDesc& desc);
}
