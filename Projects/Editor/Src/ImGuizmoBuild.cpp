// ImGuizmo (the gizmo of the selected entity) is compiled into the editor through this file.
// Its debug _malloca macros do not build with _CRTDBG_MAP_ALLOC, and it is third-party code, so its warnings are off.
#undef _CRTDBG_MAP_ALLOC
#pragma warning(push, 0)
#include "ImGuizmo.cpp"
#pragma warning(pop)
