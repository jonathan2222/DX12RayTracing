#include "EditorApp.h"
#include "GAME_NAMEModule.h"

// The editor with GAME_NAME's components. Opens GAME_NAME.rsproject unless -project is given.
int main(int argc, char* argv[])
{
	return RSE::RunEditor(argc, argv, { .pModule = &GAME_NAME::GetModule(), .defaultProject = RS_DEFAULT_PROJECT });
}
