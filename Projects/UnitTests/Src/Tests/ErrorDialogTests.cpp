#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Core/CorePlatform.h"
#include "Core/Process.h"

using namespace RS;

namespace
{
	struct Ended
	{
		std::optional<int>	exitCode; // Nothing: it had to be stopped, as behind a dialog.
		std::string			error;
		std::string			output;
	};

	// Runs one of the hidden tests below in a program of its own.
	Ended RunFailingTest(const std::string& name)
	{
		Ended result;
		result.exitCode = Process::Run({ CorePlatform::GetExecutablePath(), { name }, "", 60.f },
			[&](const std::string& line) { result.output += line + "\n"; }, nullptr, &result.error);
		return result;
	}

	// Flushed: what Catch2 writes can be lost when the program ends.
	void SayStarted()
	{
		std::puts("The failing test started");
		std::fflush(stdout);
	}

	bool Has(const Ended& ended, const std::string& text)
	{
		return ended.output.find(text) != std::string::npos;
	}
}

// Hidden: each ends the program. TestEnvironment.cpp turns the dialogs off.
TEST_CASE("Ends with a failed assert", "[.crash]")
{
	SayStarted();
	RS_ASSERT_ALWAYS("The assert of the test");
}

TEST_CASE("Ends with an abort", "[.crash]")
{
	SayStarted();
	abort();
}

TEST_CASE("Ends with an invalid parameter", "[.crash]")
{
	SayStarted();
	char text[4];
	strcpy_s(text, "Too long for it");
}

TEST_CASE("Ends with an access violation", "[.crash]")
{
	SayStarted();
	int* volatile pNothing = nullptr;
	*pNothing = 1;
}

#ifdef _DEBUG
TEST_CASE("Ends with an index out of range", "[.crash]")
{
	SayStarted();
	std::vector<int> values(2);
	volatile size_t index = 5;
	values[index] = 1;
}
#endif

TEST_CASE("A program that fails ends without a dialog", "[Core][ErrorDialogs]")
{
	std::vector<std::pair<std::string, std::string>> tests = // With what the log says.
	{
		{ "Ends with a failed assert", "The assert of the test" },
		{ "Ends with an abort", "" },
		{ "Ends with an invalid parameter", "Assertion failed: " },
		{ "Ends with an access violation", "" },
	};
#ifdef _DEBUG
	tests.push_back({ "Ends with an index out of range", "subscript out of range" });
#endif
	for (const auto& [name, text] : tests)
	{
		const Ended ended = RunFailingTest(name);
		INFO(name << ": " << ended.error << "\n" << ended.output);
		REQUIRE(ended.exitCode);
		CHECK(*ended.exitCode != 0);
		CHECK(Has(ended, "The failing test started"));
		CHECK(Has(ended, text));
	}
}
