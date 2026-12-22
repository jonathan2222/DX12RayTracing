#include "EditorApp.h"

// The editor without a game: only the engine's components, and the engine's assets unless -project is given.
int main(int argc, char* argv[])
{
	return RSE::RunEditor(argc, argv, {});
}
