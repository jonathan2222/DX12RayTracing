#include "PreCompiled.h"
#include "HistoryWindow.h"

#include "../Editor.h"
#include "GUI/IconsFontAwesome6.h"

void RSE::HistoryWindow::Render()
{
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}

	Editor* pEditor = Editor::Get();
	const EditorHistory& history = pEditor->GetHistory();
	const std::vector<EditorHistory::Entry>& entries = history.GetEntries();
	const size_t current = history.GetCurrentIndex();

	ImGui::BeginDisabled(!history.CanUndo());
	if (ImGui::Button(ICON_FA_ROTATE_LEFT " Undo"))
		pEditor->Undo();
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Ctrl+Z");
	ImGui::SameLine();
	ImGui::BeginDisabled(!history.CanRedo());
	if (ImGui::Button(ICON_FA_ROTATE_RIGHT " Redo"))
		pEditor->Redo();
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Ctrl+Y or Ctrl+Shift+Z");
	ImGui::SameLine();
	ImGui::TextDisabled("%zu / %zu", current, entries.size() > 0 ? entries.size() - 1 : 0);
	ImGui::Separator();

	const bool scroll = current != m_SeenCurrent || entries.size() != m_SeenCount;
	m_SeenCurrent = current;
	m_SeenCount = entries.size();

	if (ImGui::BeginChild("Steps"))
	{
		const ImVec4 undoneColor = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
		for (size_t i = 0; i < entries.size(); ++i)
		{
			ImGui::PushID((int)i);
			if (i > current)
				ImGui::PushStyleColor(ImGuiCol_Text, undoneColor);
			const std::string label = std::to_string(i) + "  " + entries[i].label;
			if (ImGui::Selectable(label.c_str(), i == current) && i != current)
				pEditor->JumpToHistoryStep(i);
			if (i > current)
				ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip(i > current ? "Undone. Click to redo up to here." : i < current ? "Click to undo back to here." : "The editor is here.");
			if (scroll && i == current)
				ImGui::SetScrollHereY(1.f);
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	ImGui::End();
}
