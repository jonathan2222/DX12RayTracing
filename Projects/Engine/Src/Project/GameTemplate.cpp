#include "PreCompiled.h"
#include "Project/GameTemplate.h"

#include "Project/PackagedGame.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace RS
{
	bool GameTemplate::CheckName(const std::string& engineRoot, const std::string& name, std::string* pError)
	{
		const auto fail = [&](const std::string& error)
			{
				if (pError)
					*pError = error;
				return false;
			};
		if (name.empty())
			return fail("The game needs a name.");
		if (name.size() > 40)
			return fail("The name is too long.");
		const auto isAllowed = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
		if (!std::all_of(name.begin(), name.end(), isAllowed) || (name[0] >= '0' && name[0] <= '9'))
			return fail("Use only the letters A-Z and digits, and start with a letter: the name is also used in the code. "
				"What players see can be changed in Project Settings.");

		// Namespaces that exist, what the template's code uses, and names of other projects of the solution.
		static const char* s_Reserved[] = { "rs", "rse", "std", "ecs", "glm", "engine", "editor", "editorlib", "sandbox", "unittests", "enginemcp", "glfw",
			"imgui", "joltphysics", "module", "main", "auto", "bool", "break", "case", "catch", "char", "class", "concept", "const", "continue", "default",
			"delete", "do", "double", "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int",
			"long", "mutable", "namespace", "new", "noexcept", "nullptr", "operator", "private", "protected", "public", "register", "requires", "return",
			"short", "signed", "sizeof", "static", "struct", "switch", "template", "this", "throw", "true", "try", "typedef", "typeid", "typename",
			"union", "unsigned", "using", "virtual", "void", "volatile", "while" };
		const std::string lower = Utils::ToLower(name);
		if (std::find(std::begin(s_Reserved), std::end(s_Reserved), lower) != std::end(s_Reserved) || PackagedGame::MakeFileName(name) != name)
			return fail("'" + name + "' is already used for something else. Choose another name.");

		std::error_code ec;
		if (std::filesystem::exists(engineRoot + GamesFolder + name, ec))
			return fail("There is already a game '" + name + "'.");
		return true;
	}

	bool GameTemplate::Create(const std::string& engineRoot, const std::string& name, std::string* pError)
	{
		if (!CheckName(engineRoot, name, pError))
			return false;
		const std::filesystem::path source(engineRoot + Folder);
		const std::filesystem::path target(engineRoot + GamesFolder + name);
		try
		{
			if (!std::filesystem::is_directory(source))
				throw std::runtime_error("The template '" + source.string() + "' does not exist.");
			for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(source))
			{
				if (!entry.is_regular_file())
					continue;
				const std::string relative = Utils::ReplaceAll(entry.path().lexically_relative(source).generic_string(), NameText, name);
				const std::filesystem::path path = target / relative;
				std::filesystem::create_directories(path.parent_path());
				std::ifstream input(entry.path(), std::ios::binary);
				std::string text(std::istreambuf_iterator<char>(input), {});
				// Not in pictures and other binary files.
				if (text.find('\0') == std::string::npos)
					text = Utils::ReplaceAll(text, NameText, name);
				std::ofstream output(path, std::ios::binary);
				output << text;
				output.close();
				if (!input || !output)
					throw std::runtime_error("Could not write '" + path.string() + "'.");
			}
			return true;
		}
		catch (const std::exception& e)
		{
			std::error_code ec;
			std::filesystem::remove_all(target, ec);
			if (pError)
				*pError = e.what();
			return false;
		}
	}
}
