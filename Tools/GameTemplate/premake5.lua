-- The game's components and systems.
GameModuleProject("GAME_NAME")

-- The editor with them, which opens GAME_NAME.rsproject.
EditorExecutable("GAME_NAMEEditor", { GetFiles("EditorMain/") }, { "GAME_NAMEModule" }, "Projects/Games/GAME_NAME/GAME_NAME.rsproject")
	includedirs { "Module" }

-- The game without the editor. File > Build Game packages it.
GameExecutable("GAME_NAMEPlayer", { GetFiles("PlayerMain/") }, { "GAME_NAMEModule" }, "Projects/Games/GAME_NAME/GAME_NAME.rsproject")
	includedirs { "Module" }

project "*"
