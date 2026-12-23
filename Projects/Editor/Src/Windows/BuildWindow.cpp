#include "PreCompiled.h"
#include "BuildWindow.h"

#include "../Editor.h"
#include "Core/CorePlatform.h"
#include "EditorWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "Project/GameBuilder.h"
#include "Project/Project.h"

#include <filesystem>

using namespace RS;

namespace
{
	constexpr const char* FolderKey = "Folder";

	ImVec4 GetColor(BuildJob::LineType type)
	{
		switch (type)
		{
		case BuildJob::LineType::Error:		return ImVec4(1.f, 0.45f, 0.4f, 1.f);
		case BuildJob::LineType::Warning:	return ImVec4(1.f, 0.8f, 0.4f, 1.f);
		case BuildJob::LineType::Step:		return ImVec4(0.55f, 0.8f, 1.f, 1.f);
		default:							return ImGui::GetStyleColorVec4(ImGuiCol_Text);
		}
	}

	std::string GetTime(float seconds)
	{
		const int whole = (int)seconds;
		return std::format("{}:{:02}", whole / 60, whole % 60);
	}
}

std::string RSE::BuildWindow::GetOutputFolder()
{
	const std::string folder = Editor::Get()->GetWindowData(Name).Fetch(FolderKey, "");
	if (!folder.empty())
		return folder;
	return Project::GetActive() ? GameBuilder::GetDefaultOutputFolder(*Project::GetActive()) : "";
}

void RSE::BuildWindow::Render()
{
	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 46.f, ImGui::GetFontSize() * 26.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}
	const BuildJob::Status status = Editor::Get()->GetBuildJob().GetStatus();
	DrawBuild(status);
	ImGui::Separator();
	DrawStatus(status);
	DrawLog(status);
	ImGui::End();
}

void RSE::BuildWindow::DrawBuild(const BuildJob::Status& status)
{
	Editor* pEditor = Editor::Get();
	const Project* pProject = Project::GetActive();
	std::string reason;
	const bool canBuild = pProject && GameBuilder::CanBuild(*pProject, &reason);
	if (!pProject)
		reason = "No project is open: this editor was started without one.";

	const bool isRunning = status.state == BuildJob::State::Running;
	ImGui::BeginDisabled(isRunning || !pProject);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Folder");
	ImGui::SameLine();
	std::string folder = pEditor->GetWindowData(Name).Fetch(FolderKey, "");
	const std::string hint = pProject ? GameBuilder::GetDefaultOutputFolder(*pProject) : "";
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (Widgets::InputString("##Folder", folder, 0, hint.c_str()))
		pEditor->GetWindowData(Name)[FolderKey] = folder;
	ImGui::SetItemTooltip("Where the game goes. What an earlier build made there is replaced. Empty: %s", hint.c_str());
	ImGui::EndDisabled();

	if (isRunning)
	{
		if (ImGui::Button(ICON_FA_STOP " Cancel"))
			pEditor->GetBuildJob().Cancel();
		return;
	}
	ImGui::BeginDisabled(!canBuild);
	if (ImGui::Button(ICON_FA_BOX_ARCHIVE " Build"))
		pEditor->RequestBuild();
	ImGui::EndDisabled();
	if (canBuild)
		ImGui::SetItemTooltip("Make a folder with the game that runs on other PCs, from the files of the project. The first build takes some minutes.");
	else
		ImGui::TextWrapped("%s", reason.c_str());
}

void RSE::BuildWindow::DrawStatus(const BuildJob::Status& status)
{
	using State = BuildJob::State;
	if (status.state == State::None)
	{
		ImGui::TextDisabled("Nothing was built yet.");
		return;
	}
	const std::string time = " (" + GetTime(status.seconds) + ")";
	switch (status.state)
	{
	case State::Running:
		ImGui::TextColored(GetColor(BuildJob::LineType::Step), ICON_FA_HOURGLASS_HALF " %s: %s%s", status.title.c_str(), status.step.c_str(), time.c_str());
		break;
	case State::Succeeded:
		ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.f), ICON_FA_CHECK " %s%s", status.step.c_str(), time.c_str());
		break;
	case State::Cancelled:
		ImGui::TextDisabled("%s was cancelled.", status.title.c_str());
		break;
	default:
		ImGui::PushStyleColor(ImGuiCol_Text, GetColor(BuildJob::LineType::Error));
		ImGui::TextWrapped(ICON_FA_XMARK " %s failed at \"%s\". %s", status.title.c_str(), status.step.c_str(), status.error.c_str());
		ImGui::PopStyleColor();
		break;
	}
	if (status.state == State::Succeeded && !status.result.empty())
	{
		const bool isEditor = Editor::Get()->IsBuildOfEditor();
		if (ImGui::Button(isEditor ? ICON_FA_ARROW_UP_RIGHT_FROM_SQUARE " Open Its Editor" : ICON_FA_PLAY " Run"))
		{
			std::string error;
			if (!Process::Start({ status.result, {}, std::filesystem::path(status.result).parent_path().string() }, &error))
				RS_LOG_ERROR("{}", error);
		}
		ImGui::SetItemTooltip(isEditor ? "The new game has an editor of its own, with its code. This one stays open." : "Start the built game.");
		ImGui::SameLine();
		if (ImGui::Button(ICON_FA_FOLDER_OPEN " Show in Explorer"))
			CorePlatform::ShowInExplorer(status.result);
	}
}

void RSE::BuildWindow::DrawLog(const BuildJob::Status& status)
{
	using LineType = BuildJob::LineType;
	const BuildJob& job = Editor::Get()->GetBuildJob();
	bool isChanged = false;
	// Another job, or a line that was not there before.
	if (status.lineCount < m_SeenLines || status.title != m_SeenTitle)
	{
		m_Lines.clear();
		m_SeenLines = 0;
		m_SeenTitle = status.title;
	}
	const auto isShown = [&](const BuildJob::Line& line) { return !m_OnlyProblems || line.type == LineType::Warning || line.type == LineType::Error; };
	if (status.lineCount > m_SeenLines)
	{
		for (BuildJob::Line& line : job.GetLines(m_SeenLines))
		{
			++m_SeenLines;
			if (isShown(line))
				m_Lines.push_back(std::move(line));
		}
		isChanged = true;
	}

	ImGui::BeginDisabled(status.lineCount == 0);
	if (ImGui::Checkbox("Only warnings and errors", &m_OnlyProblems))
		m_SeenTitle.clear(); // Read all again.
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_COPY " Copy"))
	{
		std::string text;
		for (const BuildJob::Line& line : m_Lines)
			text += line.text + '\n';
		ImGui::SetClipboardText(text.c_str());
	}
	ImGui::EndDisabled();
	if (status.warningCount > 0)
	{
		ImGui::SameLine();
		ImGui::TextColored(GetColor(LineType::Warning), "%zu %s", status.warningCount, status.warningCount == 1 ? "warning" : "warnings");
	}

	if (ImGui::BeginChild("Log", ImVec2(0.f, 0.f), true, ImGuiWindowFlags_HorizontalScrollbar))
	{
		ImGuiListClipper clipper;
		clipper.Begin((int)m_Lines.size());
		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, GetColor(m_Lines[(size_t)i].type));
				ImGui::TextUnformatted(m_Lines[(size_t)i].text.c_str());
				ImGui::PopStyleColor();
			}
		}
		// Follow it, unless the user looks at something further up.
		if (isChanged && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - ImGui::GetTextLineHeight())
			ImGui::SetScrollHereY(1.f);
	}
	ImGui::EndChild();
}
