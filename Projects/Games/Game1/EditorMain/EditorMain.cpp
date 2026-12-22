#include "EditorApp.h"
#include "Game1Module.h"

// The editor with Game1's components. Opens Game1.rsproject unless -project is given.
int main(int argc, char* argv[])
{
	return RSE::RunEditor(argc, argv, { .pModule = &Game1::GetModule(), .defaultProject = RS_DEFAULT_PROJECT });
}
