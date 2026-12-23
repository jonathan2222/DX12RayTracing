#pragma once

#include "EditorWindow.h"
#include "Project/BuildJob.h"

#include <string>
#include <vector>

namespace RSE
{
	// Builds the game (Project/GameBuilder.h), and shows what the build, or that of a new game, is doing.
	class BuildWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Build Game";

		BuildWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// The folder for the game: the user's own, or else GameBuilder's default. Empty without a project.
		static std::string GetOutputFolder();

	protected:
		virtual void Render() override;

	private:
		void DrawBuild(const RS::BuildJob::Status& status);
		void DrawStatus(const RS::BuildJob::Status& status);
		void DrawLog(const RS::BuildJob::Status& status);

		std::vector<RS::BuildJob::Line>	m_Lines;		// Those shown.
		size_t							m_SeenLines = 0;
		std::string						m_SeenTitle;
		bool							m_OnlyProblems = false;
	};
}
