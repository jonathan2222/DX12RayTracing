#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Console.h"
#include "Core/Remote/RemoteControl.h"

using namespace RS;

namespace
{
	// Registers test commands and removes them again, so the tests do not depend on each other.
	struct ConsoleFixture
	{
		int32 value = 3;
		bool funcResult = true;
		uint32 funcCalls = 0;

		ConsoleFixture()
		{
			Console* pConsole = Console::Get();
			pConsole->Init(); // Registers the Console.* commands once.
			pConsole->AddVar("Test.Console.Value", value, Console::Flag::NONE, "A test variable.");
			pConsole->AddFunction("Test.Console.Func", [this](Console::FuncArgs)->bool
				{
					funcCalls++;
					return funcResult;
				},
				Console::Flag::NONE, "A test function.\nSecond line of its documentation.");
		}

		~ConsoleFixture()
		{
			Console::Get()->RemoveVar("Test.Console.Value");
			Console::Get()->RemoveVar("Test.Console.Func");
		}
	};
}

TEST_CASE("Console command names are not case sensitive", "[console]")
{
	ConsoleFixture fixture;
	Console* pConsole = Console::Get();

	CHECK(pConsole->GetVariable("test.console.value") != nullptr);
	CHECK(pConsole->GetVariable("TEST.CONSOLE.VALUE") != nullptr);
	CHECK(pConsole->GetVariable("Test.Console.Value")->name == "Test.Console.Value"); // Keeps the registered case.

	CHECK(pConsole->ExecuteCommand("test.console.value 7"));
	CHECK(fixture.value == 7);
	CHECK(pConsole->ExecuteCommand("TEST.CONSOLE.FUNC"));
	CHECK(fixture.funcCalls == 1);

	// The same name in another case is the same command.
	int32 other = 0;
	CHECK_FALSE(pConsole->AddVar("TEST.console.VALUE", other));
}

TEST_CASE("Console command lines", "[console]")
{
	ConsoleFixture fixture;
	Console* pConsole = Console::Get();

	CHECK(pConsole->ExecuteCommand("  Test.Console.Value    9  ")); // Extra spaces are no empty arguments.
	CHECK(fixture.value == 9);
	CHECK_FALSE(pConsole->ExecuteCommand("Test.Console.Missing"));
	CHECK_FALSE(pConsole->ExecuteCommand("   "));

	fixture.funcResult = false;
	CHECK_FALSE(pConsole->ExecuteCommand("Test.Console.Func"));
}

TEST_CASE("Console suggestions", "[console]")
{
	using Names = std::vector<std::string>;
	ConsoleFixture fixture;
	Console* pConsole = Console::Get();
	bool flag = false;
	bool readOnlyFlag = false;
	pConsole->AddVar("Test.Console.Flag", flag);
	pConsole->AddVar("Test.Console.ReadOnlyFlag", readOnlyFlag, Console::Flag::ReadOnly);

	SECTION("Command names")
	{
		CHECK(pConsole->GetSuggestions("").empty());
		CHECK(pConsole->GetSuggestions("test.console.fu") == Names{ "Test.Console.Func" });
		CHECK(pConsole->GetSuggestions("  test.console.fu") == Names{ "Test.Console.Func" });
		CHECK(pConsole->GetSuggestions("Test.Console.Func").empty()); // Complete.
	}
	SECTION("No suggestions for arguments of other commands")
	{
		CHECK(pConsole->GetSuggestions("Test.Console.Func ").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.Func test").empty()); // Not the names of commands.
		CHECK(pConsole->GetSuggestions("Test.Console.Missing test").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.Value ").empty());
	}
	SECTION("Fixed suggestions for the first argument")
	{
		CHECK_FALSE(pConsole->SetArgSuggestions("Test.Console.Missing", { "a" }));
		CHECK(pConsole->SetArgSuggestions("test.console.func", { "full", "hud", "close" }));
		CHECK(pConsole->GetSuggestions("Test.Console.Func").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.Func ") == Names{ "full", "hud", "close" }); // The order is kept.
		CHECK(pConsole->GetSuggestions("TEST.CONSOLE.FUNC   CL") == Names{ "close" });
		CHECK(pConsole->GetSuggestions("Test.Console.Func close").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.Func nope").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.Func full ").empty());
	}
	SECTION("Suggestions that depend on the arguments before")
	{
		pConsole->SetArgSuggestions("Test.Console.Func", [](const Names& args)
			{
				if (args.empty())
					return Names{ "Engine", "with space", "Dir/File.ext" };
				return args == Names{ "Engine" } ? Names{ "on", "off" } : Names();
			});
		CHECK(pConsole->GetSuggestions("Test.Console.Func ") == Names{ "Engine", "Dir/File.ext" });
		CHECK(pConsole->GetSuggestions("Test.Console.Func dir/file.e") == Names{ "Dir/File.ext" }); // Dots do not split.
		CHECK(pConsole->GetSuggestions("Test.Console.Func Engine ") == Names{ "on", "off" });
		CHECK(pConsole->GetSuggestions("Test.Console.Func Engine of") == Names{ "off" });
		CHECK(pConsole->GetSuggestions("Test.Console.Func Render ").empty());
	}
	SECTION("Bool variables")
	{
		CHECK(pConsole->GetSuggestions("Test.Console.Flag ") == Names{ "true", "false" });
		CHECK(pConsole->GetSuggestions("Test.Console.Flag = f") == Names{ "false" });
		CHECK(pConsole->GetSuggestions("Test.Console.Flag true ").empty());
		CHECK(pConsole->GetSuggestions("Test.Console.ReadOnlyFlag ").empty());
	}
	SECTION("Console.Help suggests commands")
	{
		CHECK(pConsole->GetSuggestions("Console.Help test.console.fu") == Names{ "Test.Console.Func" });
		CHECK(pConsole->GetSuggestions("Console.Help ").size() > 4);
		CHECK(pConsole->GetSuggestions("Console.Help Test.Console.Func ").empty()); // It takes one argument.
	}

	pConsole->RemoveVar("Test.Console.Flag");
	pConsole->RemoveVar("Test.Console.ReadOnlyFlag");
}

#if RS_REMOTE_CONTROL_ENABLED

using json = nlohmann::json;

namespace
{
	bool OutputContains(const json& result, const std::string& text, const char* pLevel = nullptr)
	{
		for (const json& line : result["output"])
			if (line["text"].get<std::string>().find(text) != std::string::npos && (!pLevel || line["level"] == pLevel))
				return true;
		return false;
	}
}

TEST_CASE("console.execute runs command lines like a user", "[console][remote]")
{
	ConsoleFixture fixture;

	SECTION("Console.Help prints the documentation of a command")
	{
		const json result = RemoteControl::ExecuteForTest("console.execute", { {"command", "Console.Help Test.Console.Func"} })["result"];
		CHECK(result["ok"] == true);
		CHECK(OutputContains(result, "A test function."));
		CHECK(OutputContains(result, "Second line of its documentation."));
		CHECK_FALSE(OutputContains(result, "Invalid arguments", "error"));
	}
	SECTION("Console.Help is not case sensitive")
	{
		const json result = RemoteControl::ExecuteForTest("console.execute", { {"command", "console.help test.console.value"} })["result"];
		CHECK(result["ok"] == true);
		CHECK(OutputContains(result, "A test variable."));
	}
	SECTION("Console.Help of a missing command")
	{
		const json result = RemoteControl::ExecuteForTest("console.execute", { {"command", "Console.Help Test.Console.Missing"} })["result"];
		CHECK(OutputContains(result, "not found", "warning"));
	}
	SECTION("Reading and writing a variable")
	{
		json result = RemoteControl::ExecuteForTest("console.execute", { {"command", "Test.Console.Value 11"} })["result"];
		CHECK(result["ok"] == true);
		CHECK(fixture.value == 11);
		result = RemoteControl::ExecuteForTest("console.execute", { {"command", "test.console.value"} })["result"];
		CHECK(OutputContains(result, "Test.Console.Value == 11"));
	}
	SECTION("A missing command")
	{
		const json result = RemoteControl::ExecuteForTest("console.execute", { {"command", "Test.Console.Missing"} })["result"];
		CHECK(result["ok"] == false);
		CHECK(OutputContains(result, "not found", "warning"));
	}
	SECTION("A missing parameter")
	{
		const json response = RemoteControl::ExecuteForTest("console.execute", json::object());
		CHECK(response.contains("error"));
	}
}

TEST_CASE("console.list lists the commands", "[console][remote]")
{
	ConsoleFixture fixture;

	const json result = RemoteControl::ExecuteForTest("console.list", { {"filter", "TEST.CONSOLE"} })["result"];
	REQUIRE(result["count"] == 2);
	const json& func = result["commands"][0];
	CHECK(func["name"] == "Test.Console.Func");
	CHECK(func["kind"] == "function");
	CHECK(func["documentation"].get<std::string>().find("A test function.") != std::string::npos);
	const json& var = result["commands"][1];
	CHECK(var["name"] == "Test.Console.Value");
	CHECK(var["kind"] == "variable");
	CHECK(var["value"] == "3");
	CHECK(var["readOnly"] == false);

	const json functions = RemoteControl::ExecuteForTest("console.list", { {"filter", "test.console"}, {"kind", "function"} })["result"];
	CHECK(functions["count"] == 1);
	CHECK(RemoteControl::ExecuteForTest("console.list", { {"kind", "nope"} }).contains("error"));
}

#endif
