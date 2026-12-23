-- Game1's components and systems.
GameModuleProject("Game1")

-- The editor with them, which opens Game1.rsproject.
EditorExecutable("Game1Editor", { GetFiles("EditorMain/") }, { "Game1Module" }, "Projects/Games/Game1/Game1.rsproject")
	includedirs { "Module" }

-- The game without the editor. File > Build Game packages it.
GameExecutable("Game1", { GetFiles("PlayerMain/") }, { "Game1Module" }, "Projects/Games/Game1/Game1.rsproject")
	includedirs { "Module" }

project "*"
