#include "GAME_NAMEModule.h"
#include "Project/GameApp.h"

// Plays the start level of GAME_NAME.rsproject, or the one given with -level.
int main(int argc, char* argv[])
{
	return RS::RunGame(argc, argv, { .pModule = &GAME_NAME::GetModule(), .project = RS_DEFAULT_PROJECT, .engineRoot = RS_ENGINE_ROOT });
}
