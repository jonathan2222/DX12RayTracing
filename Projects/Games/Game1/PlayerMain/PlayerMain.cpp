#include "Game1Module.h"
#include "Project/GameApp.h"

// The game without the editor: plays the start level of Game1.rsproject, or the one given with -level.
int main(int argc, char* argv[])
{
	return RS::RunGame(argc, argv, { .pModule = &Game1::GetModule(), .project = RS_DEFAULT_PROJECT, .engineRoot = RS_ENGINE_ROOT });
}
