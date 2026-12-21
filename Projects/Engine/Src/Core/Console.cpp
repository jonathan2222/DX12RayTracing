#include "PreCompiled.h"
#include "Console.h"

#include "GUI/LogNotifier.h"
#include "Core/Remote/RemoteControl.h"

#include <imgui_internal.h>
#include <ctype.h>

RS::Console* RS::Console::Get()
{
	static std::unique_ptr<RS::Console> pConsole(new Console());
	return pConsole.get();
}

void RS::Console::Init()
{
	if (m_Initialized)
		return;
	m_Initialized = true;

	memset(m_InputBuf, 0, ARRAYSIZE(m_InputBuf));

	AddVar("Console.DisplayHeightRatio", m_DisplayHeightRatio, Flag::NONE, "Ratio of the console to the height of the window.");
	AddVar("Console.Opacity", m_Opacity, Flag::NONE, "Opacity of the console.");
	AddVar("Console.SearchPopupMaxDisplayCount", m_SearchPopupMaxDisplayCount, Flag::NONE, "Maximum number of items that fit into the popup display for search matches.");

	AddVar("Console.Info.CurrentCmdHistoryIndexOffset", m_CurrentCmdHistoryIndexOffset, Flag::ReadOnly, "The index offset in the executed commands history list.");

	AddFunction("Console.ListCommands", [this](FuncArgs args)->bool
		{
			if (!ValidateFuncArgs(args, { {"-d"} }, false))
				return false;

			{
				Line line;
				line.str = std::format("Commands:");
				line.color = ImVec4(0.0f, 1.0f, 1.0f, 1.0f);
				m_History.push_back(line);
			}

			std::vector<Variable> vars;
			for (auto& e : m_VariablesMap)
				vars.push_back(e.second);
			std::sort(vars.begin(), vars.end(),
				[](const Variable& a, const Variable& b)->bool
				{
					return a.name < b.name;
				}
			);

			bool hasDetail = args.Get("-d").has_value();
			for (Variable& v : vars)
			{
				std::string t = IsTypeVariable(v.type) ? "V" : "F";
				if (hasDetail) t = VarTypeToString(v.type);
				std::string commandType = std::format("[{}]", t);

				Line line;
				line.str = "  " + Utils::FillRight(commandType, ' ', hasDetail ? 14 : 4) + v.name;
				line.color = ImVec4(0.0f, 1.0f, 1.0f, 1.0f);
				m_History.push_back(line);
			}

			return true;
		},
		Flag::NONE, "List all commands.\nUse '-d' to display the variable type."
	);
	SetArgSuggestions("Console.ListCommands", { "-d" });

	AddFunction("Console.Clear", [this](FuncArgs args)->bool
		{
			if (!ValidateFuncArgs(args, { {"-c"} }, false))
				return false;

			m_History.clear();
			if (args.Get("-c"))
			{
				m_CommandHistory.clear();
				m_CurrentCmdHistoryIndexOffset = -1;
			}

			return true;
		},
		Flag::NONE, "Clear the console.\nUse '-c' to also clear the executed command history."
	);
	SetArgSuggestions("Console.Clear", { "-c" });

	AddFunction("Console.Help", [this](FuncArgs args)->bool
		{
			if (!ValidateFuncArgs(args, { {FuncArg::TypeFlag::Named} }, ValidateFuncArgsFlag::ArgCountMustMatch | ValidateFuncArgsFlag::TypeMatchOnly))
				return false;

			auto arg = args.Get(0);
			if (arg)
			{
				const std::string& name = arg.value().name;
				Variable* pVariable = GetVariable(name);
				if (!pVariable)
				{
					Print(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "Command '{}' not found!", name);
					return true; // The command line was right, so do not print the usage of Console.Help.
				}

				Print(ImVec4(0.0f, 1.0f, 1.0f, 1.0f), "{} [{}]:", pVariable->name, VarTypeToString(pVariable->type));
				std::vector<std::string> v = Utils::Split(pVariable->documentation, '\n');
				if (v.empty())
					Print(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "\tMissing documentation");
				for (std::string docsLine : v)
					Print(ImVec4(0.0f, 1.0f, 1.0f, 1.0f), "\t{}", docsLine);
			}

			return true;
		},
		{ FuncArg::TypeFlag::Bool, FuncArg::TypeFlag::Int, FuncArg::TypeFlag::Float, FuncArg::TypeFlag::Function },
		Flag::NONE, "Get the documentation from the passed command.\nExample:\n\tConsole.Help Console.Clear\n\tGives you the documentation of the Clear command."
	);

	RegisterRemoteCommands();
}

void RS::Console::Release()
{
}

bool RS::Console::RemoveVar(const std::string& name)
{
	std::lock_guard<std::mutex> lock(m_VariablesMutex);
	auto it = m_VariablesMap.find(ToKey(name));
	if (it == m_VariablesMap.end())
		return false;
	UpdateStateHash(it->second);
	const std::string registeredName = it->second.name;
	m_VariablesMap.erase(it);
	m_SearchableItems.erase(std::remove(m_SearchableItems.begin(), m_SearchableItems.end(), registeredName), m_SearchableItems.end());
	return true;
}

namespace
{
	const ImVec4 s_ColorWhite = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);

	// Byte offset of the character boundary closest to 'x' pixels into 'str'.
	int32 ColumnFromX(const std::string& str, float x)
	{
		if (x <= 0.f)
			return 0;
		float prevWidth = 0.f;
		for (int32 i = 0; i < (int32)str.size(); )
		{
			int32 next = i + 1;
			while (next < (int32)str.size() && ((unsigned char)str[next] & 0xC0) == 0x80) // Skip UTF-8 continuation bytes.
				next++;
			const float width = ImGui::CalcTextSize(str.c_str(), str.c_str() + next).x;
			if (x < (prevWidth + width) * 0.5f)
				return i;
			prevWidth = width;
			i = next;
		}
		return (int32)str.size();
	}

	float XFromColumn(const std::string& str, int32 col)
	{
		col = std::clamp(col, 0, (int32)str.size());
		return ImGui::CalcTextSize(str.c_str(), str.c_str() + col).x;
	}

	bool IsWordChar(char c)
	{
		return std::isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-' || ((unsigned char)c & 0x80);
	}
}

void RS::Console::Render()
{
	if (!m_Enabled || m_LastRenderedFrame == ImGui::GetFrameCount())
		return;
	m_LastRenderedFrame = ImGui::GetFrameCount();

	// Drawn inside a modal popup: clicking the modal puts it in front of the console, so move the console back on top.
	// Not while a menu or popup is open above the modal, it would end up behind the console.
	const bool keepInFront = GImGui->BeginPopupStack.Size > 0 && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);

	const ImGuiViewport* pViewport = ImGui::GetMainViewport();
	const ImVec2& vp_size = pViewport->Size;

	// Fixed size: the log scrolls inside it, the input line stays at the bottom.
	const float minHeight = ImGui::GetFrameHeightWithSpacing() * 3.f;
	const float height = std::max(vp_size.y * m_DisplayHeightRatio, minHeight);

	ImVec2 winPivot(0.f, 0.0f);
	ImGui::SetNextWindowPos(pViewport->Pos, ImGuiCond_Always, winPivot);
	ImGui::SetNextWindowSize(ImVec2(vp_size.x, height), ImGuiCond_Always);
	ImGui::SetNextWindowBgAlpha(m_Opacity);

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 2));
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse
		| ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	ImGui::Begin("_RS_Console", NULL, flags);
	if (keepInFront)
		ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());

	// Log: a scrolling region filling everything above the input line. Sticks to the bottom unless the user scrolled up.
	const float footerHeight = ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeight();
	if (ImGui::BeginChild("_RS_ConsoleHistory", ImVec2(0.f, -footerHeight), false, ImGuiWindowFlags_HorizontalScrollbar))
		RenderLog();
	ImGui::EndChild();

	RenderInput();

	ImGui::End();
	ImGui::PopStyleVar(); // ImGuiStyleVar_WindowPadding

	// Pupop search matches window.
	if (m_MatchedSearchList.empty() == false)
	{
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
		ImVec2 popupWinPos(pViewport->Pos.x, pViewport->Pos.y + height);
		ImGui::SetNextWindowPos(popupWinPos, ImGuiCond_Always, winPivot);
		if (ImGui::Begin("_SearchPopup", NULL, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing))
		{
			if (keepInFront)
				ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());

			// Seems to not do what I want. This will resize it depending on the contents of the window.
			ImGui::SetWindowSize(ImVec2(vp_size.x, 0.0f), ImGuiCond_Always);

			uint32 frameOffset = 0;
			if (m_CurrentMatchedVarIndex != UINT32_MAX)
			{
				if (m_CurrentMatchedVarIndex >= m_SearchPopupMaxDisplayCount)
					frameOffset = m_CurrentMatchedVarIndex - m_SearchPopupMaxDisplayCount + 1;
			}
			for (uint32 i = 0; i < m_SearchPopupMaxDisplayCount; ++i)
			{
				uint32 index = (uint32)(i + frameOffset);
				if (index < m_MatchedSearchList.size())
				{
					MatchedSearchItem& item = m_MatchedSearchList[index];
					std::vector<Line>& parts = item.parts;
					for (size_t j = 0; j < parts.size(); ++j)
					{
						Line line = parts[j];
						line.color.w = index == m_CurrentMatchedVarIndex ? 1.0f : 0.5f;
						ImGui::PushStyleColor(ImGuiCol_Text, line.color);
						ImGui::TextUnformatted(line.str.c_str(), line.str.c_str() + line.str.size());
						ImGui::PopStyleColor();
						if (j != parts.size() - 1)
							ImGui::SameLine(0, 0);
					}
				}
			}
		}
		ImGui::End(); // Always paired with Begin, also when it returns false.
		ImGui::PopStyleVar(2); // ImGuiStyleVar_WindowPadding, ImGuiStyleVar_WindowMinSize
	}
}

void RS::Console::RenderLog()
{
	ImGuiIO& io = ImGui::GetIO();
	ImGuiWindow* pWindow = ImGui::GetCurrentWindow();

	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 1)); // Tighten spacing
	const float lineStep = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y; // What the clipper steps by.
	const ImVec2 origin = ImGui::GetCursorScreenPos(); // Top left of line 0, scrolling included.
	const int32 lineCount = (int32)m_History.size();

	// Console.Clear can leave the selection past the end of the log.
	if (m_HasSelection && std::max(m_SelAnchor.line, m_SelEnd.line) >= lineCount)
		ClearLogSelection();

	auto HitTest = [&](const ImVec2& p) -> TextPos
		{
			const int32 line = (int32)std::floor((p.y - origin.y) / lineStep);
			if (line < 0)
				return { 0, 0 };
			if (line >= lineCount)
				return { lineCount - 1, (int32)m_History[lineCount - 1].str.size() };
			return { line, ColumnFromX(m_History[line].str, p.x - origin.x) };
		};

	// Mouse selection: drag to select, double-click selects a word, triple-click a line, Shift+click extends.
	const bool hovered = ImGui::IsWindowHovered() && pWindow->InnerRect.Contains(io.MousePos); // Not over the scrollbars.
	if (hovered)
		ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
	if (hovered && lineCount > 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		const TextPos pos = HitTest(io.MousePos);
		const int clicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
		const std::string& str = m_History[pos.line].str;
		if (clicks == 2)
		{
			int32 begin = std::min(pos.col, (int32)str.size());
			int32 end = begin;
			while (begin > 0 && IsWordChar(str[begin - 1]))
				begin--;
			while (end < (int32)str.size() && IsWordChar(str[end]))
				end++;
			m_SelAnchor = { pos.line, begin };
			m_SelEnd = { pos.line, end };
			m_Selecting = false;
		}
		else if (clicks >= 3)
		{
			m_SelAnchor = { pos.line, 0 };
			m_SelEnd = { pos.line, (int32)str.size() };
			m_Selecting = false;
		}
		else
		{
			if (!(io.KeyShift && m_HasSelection))
				m_SelAnchor = pos;
			m_SelEnd = pos;
			m_Selecting = true;
		}
		m_HasSelection = true;
		m_LogFocused = true;
	}
	if (m_Selecting)
	{
		if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			m_SelEnd = HitTest(io.MousePos);
			// Dragging above or below the log scrolls it.
			if (io.MousePos.y < pWindow->InnerRect.Min.y)
				ImGui::SetScrollY(ImGui::GetScrollY() - lineStep);
			else if (io.MousePos.y > pWindow->InnerRect.Max.y)
				ImGui::SetScrollY(ImGui::GetScrollY() + lineStep);
		}
		else
			m_Selecting = false;
	}
	// A click without a drag selects nothing, and gives the keyboard back to the input line.
	if (m_HasSelection && !m_Selecting && m_SelAnchor == m_SelEnd)
		ClearLogSelection();

	const TextPos selMin = std::min(m_SelAnchor, m_SelEnd);
	const TextPos selMax = std::max(m_SelAnchor, m_SelEnd);
	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	const ImU32 selectionColor = ImGui::GetColorU32(ImGuiCol_TextSelectedBg);
	const float lineBreakWidth = ImGui::CalcTextSize(" ").x;

	ImGuiListClipper clipper;
	clipper.Begin(lineCount, lineStep);
	while (clipper.Step())
	{
		for (int32 i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
		{
			const Line& line = m_History[i];
			if (m_HasSelection && i >= selMin.line && i <= selMax.line)
			{
				const ImVec2 rowPos = ImGui::GetCursorScreenPos();
				const float x0 = rowPos.x + (i == selMin.line ? XFromColumn(line.str, selMin.col) : 0.f);
				float x1 = rowPos.x + (i == selMax.line ? XFromColumn(line.str, selMax.col) : XFromColumn(line.str, (int32)line.str.size()));
				if (i != selMax.line)
					x1 += lineBreakWidth; // The selected line break.
				if (x1 > x0)
					pDrawList->AddRectFilled(ImVec2(x0, rowPos.y), ImVec2(x1, rowPos.y + lineStep), selectionColor);
			}
			ImGui::PushStyleColor(ImGuiCol_Text, line.color);
			ImGui::TextUnformatted(line.str.c_str(), line.str.c_str() + line.str.size());
			ImGui::PopStyleColor();
		}
	}

	ImGui::PopStyleVar(); // ImGuiStyleVar_ItemSpacing

	if (ImGui::BeginPopupContextWindow("_RS_ConsoleLogMenu"))
	{
		if (ImGui::MenuItem("Copy", "Ctrl+C", false, m_HasSelection))
			CopyLogSelection();
		if (ImGui::MenuItem("Select All", "Ctrl+A", false, lineCount > 0))
			SelectAllLog();
		ImGui::Separator();
		if (ImGui::MenuItem("Clear"))
		{
			m_History.clear();
			ClearLogSelection();
		}
		ImGui::EndPopup();
	}

	if (m_ScrollToBottom || (!m_Selecting && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()))
		ImGui::SetScrollHereY(1.0f);
	m_ScrollToBottom = false;

	// Keyboard while the log has a selection. Nothing else has the keyboard then (no item is active).
	if (m_LogFocused && !ImGui::IsAnyItemActive())
	{
		if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_Insert, false)))
			CopyLogSelection();
		else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A, false))
			SelectAllLog();
		else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			ClearLogSelection();
		else if (!io.KeyCtrl && !io.KeyAlt && io.InputQueueCharacters.Size > 0)
		{
			// Typing: the characters go to the input line, which gets the keyboard back.
			for (ImWchar c : io.InputQueueCharacters)
			{
				char utf8[5] = {};
				ImTextCharToUtf8(utf8, c);
				m_PendingInputChars += utf8;
			}
			ClearLogSelection();
		}
	}
}

void RS::Console::RenderInput()
{
	ImGuiInputTextFlags input_text_flags = ImGuiInputTextFlags_EscapeClearsAll | ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackHistory
		| ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackAlways;
	ImGui::PushItemWidth(-1); // Span full width.
	m_InputEditedByCallback = false;
	const bool edited = ImGui::InputText("##Input", m_InputBuf, IM_ARRAYSIZE(m_InputBuf), input_text_flags, Console::InputTextCallback, (void*)this);
	if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		ClearLogSelection(); // Clicked into the input line.
	if (edited || m_InputEditedByCallback)
	{
		const bool usedHistory = ImGui::IsKeyDown(ImGuiKey_DownArrow) || ImGui::IsKeyDown(ImGuiKey_UpArrow);
		if (!usedHistory)
		{
			Suggestions suggestions = FindSuggestions(m_InputBuf);
			m_CurrentWordStartPos = suggestions.wordStart;
			m_MatchedSearchList = std::move(suggestions.matches);

			m_CurrentMatchedVarIndex = UINT32_MAX;
			m_CurrentCmdHistoryIndexOffset = -1;
		}
	}
	ImGui::PopItemWidth();

	// Enter pressed on CMD. Enter also takes the keyboard from the input line, so the buffer can be changed here.
	bool isEnterPressed = ImGui::IsKeyPressed(ImGuiKey_Enter, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, true);
	// Enter deactivates the input line. Not only IsItemFocused: a popup that just opened (the profiler overlay) has the
	// navigation focus, also when the input line has the keyboard.
	const bool hadKeyboard = ImGui::IsItemFocused() || ImGui::IsItemActive() || ImGui::IsItemDeactivated();
	if (hadKeyboard && isEnterPressed)
	{
		// Apply the search match picked with the arrow keys. If none is picked the matches are only suggestions, and the
		// line runs as it was typed: an argument can look like the name of a command.
		if (m_CurrentMatchedVarIndex < m_MatchedSearchList.size())
		{
			MatchedSearchItem& item = m_MatchedSearchList[m_CurrentMatchedVarIndex];
			const std::string text = std::string(m_InputBuf, std::min<size_t>(m_CurrentWordStartPos, strlen(m_InputBuf))) + item.fullLine;
			strncpy_s(m_InputBuf, text.c_str(), _TRUNCATE);
			m_MatchedSearchList.clear();
			m_CurrentMatchedVarIndex = UINT32_MAX;
			m_CurrentCmdHistoryIndexOffset = -1;
		}
		else
		{
			std::string cmd = m_InputBuf;
			if (cmd.empty() == false)
				ExecuteCommand(cmd);
			m_ScrollToBottom = true;
			m_InputBuf[0] = '\0';
			m_MatchedSearchList.clear();
			m_CurrentMatchedVarIndex = UINT32_MAX;
			m_CurrentWordStartPos = 0;
			m_CurrentCmdHistoryIndexOffset = -1;
		}
		m_InputCursor = m_InputSelStart = m_InputSelEnd = (int32)strlen(m_InputBuf);
	}

	// Give the keyboard back to the input line unless something else uses it: the log selection, another widget,
	// a popup or menu (not the modal the console is drawn inside), or a mouse drag.
	const bool keepFocusElsewhere = m_LogFocused || ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left)
		|| ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
	if (!keepFocusElsewhere)
	{
		ImGui::SetKeyboardFocusHere(-1);
		m_RestoreInputCursor = true;
	}
}

void RS::Console::SelectAllLog()
{
	if (m_History.empty())
		return;
	m_SelAnchor = { 0, 0 };
	m_SelEnd = { (int32)m_History.size() - 1, (int32)m_History.back().str.size() };
	m_HasSelection = true;
	m_Selecting = false;
	m_LogFocused = true;
}

void RS::Console::ClearLogSelection()
{
	m_HasSelection = false;
	m_Selecting = false;
	m_LogFocused = false;
}

std::string RS::Console::GetLogSelectionText() const
{
	if (!m_HasSelection || m_History.empty())
		return {};
	const TextPos selMin = std::min(m_SelAnchor, m_SelEnd);
	const TextPos selMax = std::max(m_SelAnchor, m_SelEnd);
	std::string text;
	for (int32 i = selMin.line; i <= selMax.line && i < (int32)m_History.size(); ++i)
	{
		const std::string& str = m_History[i].str;
		const int32 begin = i == selMin.line ? std::clamp(selMin.col, 0, (int32)str.size()) : 0;
		const int32 end = i == selMax.line ? std::clamp(selMax.col, begin, (int32)str.size()) : (int32)str.size();
		text.append(str, begin, end - begin);
		if (i != selMax.line)
			text += '\n';
	}
	return text;
}

void RS::Console::CopyLogSelection() const
{
	const std::string text = GetLogSelectionText();
	if (!text.empty())
		ImGui::SetClipboardText(text.c_str());
}

void RS::Console::Print(const char* txt)
{
	Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), txt);
}

void RS::Console::Print(const ImVec4& color, const char* txt)
{
	// One history entry per line, so every entry is one row high (the history list clipper relies on that).
	std::string str = Utils::ReplaceAll(txt ? txt : "", "\t", "    "); // Allow tab character to be printed. (If not, ImGui will convert it to a completion call)
	size_t start = 0;
	while (true)
	{
		const size_t end = str.find('\n', start);
		Line line;
		line.str = str.substr(start, end == std::string::npos ? std::string::npos : end - start);
		if (!line.str.empty() && line.str.back() == '\r')
			line.str.pop_back();
		line.color = color;
		m_History.push_back(std::move(line));
		if (end == std::string::npos)
			break;
		start = end + 1;
	}
}

bool RS::Console::AddFunction(const std::string& name, Func func, Flags flags, const std::string& docs)
{
	Variable var;
	var.name = name;
	var.pVar = nullptr;
	var.type = Type::Function;
	var.func = func;
	var.flags = flags;
	var.documentation = docs;
	return AddVarInternal(name, var);
}

uint64 RS::Console::GetStateHash() const
{
	return m_StateHash;
}

bool RS::Console::AddFunction(const std::string& name, Func func, const std::vector<FuncArg::TypeFlags>& searchableTypes, Flags flags, const std::string& docs)
{
	Variable var;
	var.name = name;
	var.pVar = nullptr;
	var.type = Type::Function;
	var.func = func;
	var.flags = flags;
	var.searchableTypes = searchableTypes;
	var.documentation = docs;
	return AddVarInternal(name, var);
}

bool RS::Console::ValidateFuncArgs(FuncArgs args, FuncArgs validArgs, ValidateFuncArgsFlags flags)
{
	Console* pConsole = Console::Get();
	RS_ASSERT(pConsole);

	const bool argCountMustMatch = flags & ValidateFuncArgsFlag::ArgCountMustMatch;
	const bool typeMatchOnly = flags & ValidateFuncArgsFlag::TypeMatchOnly;

	bool failed = false;

	bool firstPrint = true;
	auto PrintStart = [&]()
	{
		if (firstPrint)
		{
			pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Invalid arguments:");
			firstPrint = false;
			failed = true;
		}
	};

	uint32 nonNamedArgCount = 0;
	for (uint32 i = 0; i < args.size(); ++i)
	{
		const FuncArg& arg = args[i];
		if (arg.name.empty() && arg.type == FuncArg::TypeFlag::NONE)
		{
			PrintStart();
			pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "\tEmpty arguments are not allowed!");
		}

		if (!arg.name.empty())
		{
			auto it = std::find_if(validArgs.begin(), validArgs.end(), [arg, typeMatchOnly](const FuncArg& arg2)->bool
				{
					return (arg.type & arg2.type) != 0 && (typeMatchOnly ? true : arg.name == arg2.name);
				}
			);
			if (it == validArgs.end())
			{
				PrintStart();
				pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "\t{} is not a valid named argument!", arg.name);
			}
		}
		else
			nonNamedArgCount++;
	}

	uint32 validNonNamedArgCount = 0;
	std::for_each(validArgs.begin(), validArgs.end(), [&](const FuncArg& arg)->void
		{
			if (arg.type != FuncArg::TypeFlag::NONE && (arg.type & FuncArg::TypeFlag::Named) == 0 && arg.name.empty())
				validNonNamedArgCount++;
		}
	);

	if ((!argCountMustMatch && nonNamedArgCount > validNonNamedArgCount) ||
		(argCountMustMatch && nonNamedArgCount != validNonNamedArgCount))
	{
		PrintStart();
		if (argCountMustMatch)
			pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "\tUnsupported number of unnamed arguments! Wanted {}, got {}", validNonNamedArgCount, nonNamedArgCount);
		else
			pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "\tToo many unnamed arguments! Wanted {}, got {}", validNonNamedArgCount, nonNamedArgCount);
	}

	if (argCountMustMatch && args.size() != validArgs.size())
	{
		const bool isMany = args.size() > validArgs.size();
		PrintStart();
		pConsole->Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "\tToo {} arguments! Wanted {}, got {}", isMany ? "many" : "few", validArgs.size(), args.size());
	}

	return !failed;
}

bool RS::Console::AddVarInternal(const std::string& name, const Variable& var)
{
	RS_ASSERT(!name.empty());
	RS_ASSERT(!var.name.empty());
	RS_ASSERT((var.type != Type::Function && var.pVar != nullptr) || (var.type == Type::Function && var.func));

	std::lock_guard<std::mutex> lock(m_VariablesMutex);
	const std::string key = ToKey(name);
	if (auto it = m_VariablesMap.find(key); it != m_VariablesMap.end())
	{
		// Names are not case sensitive, so 'a.b' and 'A.B' are the same command.
		LOG_ERROR("Trying to add a var ({}) that already exists ({})!", name.c_str(), it->second.name.c_str());
		return false;
	}

	m_VariablesMap[key] = var;

	m_SearchableItems.push_back(name);

	std::sort(m_SearchableItems.begin(), m_SearchableItems.end());

	UpdateStateHash(var);

	return true;
}

std::string RS::Console::ToKey(const std::string& name)
{
	return Utils::ToLower(name);
}

RS::Console::VariableMap::iterator RS::Console::FindVar(const std::string& name)
{
	return m_VariablesMap.find(ToKey(name));
}

RS::Console::Variable* RS::Console::GetVariable(const std::string& name)
{
	auto it = FindVar(name);
	if (it != m_VariablesMap.end())
		return &it->second;
	return nullptr;
}

std::vector<RS::Console::Variable> RS::Console::GetVariables() const
{
	std::vector<Variable> variables;
	variables.reserve(m_VariablesMap.size());
	for (auto e : m_VariablesMap)
		variables.push_back(e.second);
	return variables;
}

std::vector<RS::Console::Variable> RS::Console::GetVariables(const std::vector<Type>& includeList) const
{
	std::vector<Variable> variables;
	variables.reserve(m_VariablesMap.size());
	for (auto e : m_VariablesMap)
	{
		auto it = std::find(includeList.begin(), includeList.end(), e.second.type);
		if (it != includeList.end())
		{
			variables.push_back(e.second);
			continue;
		}
	}
	return variables;
}

int RS::Console::HandleInputText(ImGuiInputTextCallbackData* data)
{
	switch (data->EventFlag)
	{
	case ImGuiInputTextFlags_CallbackAlways: // Every frame while the input line has the keyboard.
		{
			if (m_RestoreInputCursor)
			{
				// Focusing the input line from code selects all of its text. Put the cursor back where it was instead.
				data->CursorPos = std::clamp(m_InputCursor, 0, data->BufTextLen);
				data->SelectionStart = std::clamp(m_InputSelStart, 0, data->BufTextLen);
				data->SelectionEnd = std::clamp(m_InputSelEnd, 0, data->BufTextLen);
				m_RestoreInputCursor = false;
			}
			if (!m_PendingInputChars.empty())
			{
				if (data->HasSelection())
				{
					const int32 selMin = std::min(data->SelectionStart, data->SelectionEnd);
					data->DeleteChars(selMin, std::abs(data->SelectionEnd - data->SelectionStart));
					data->CursorPos = selMin;
				}
				data->InsertChars(data->CursorPos, m_PendingInputChars.c_str());
				data->SelectionStart = data->SelectionEnd = data->CursorPos;
				m_PendingInputChars.clear();
				m_InputEditedByCallback = true;
			}
			m_InputCursor = data->CursorPos;
			m_InputSelStart = data->SelectionStart;
			m_InputSelEnd = data->SelectionEnd;
		}
		break;
	case ImGuiInputTextFlags_CallbackCharFilter:
		// The console toggle key types a character too.
		if (data->EventChar == 0xA7) // The section sign.
			return 1;
		break;
	case ImGuiInputTextFlags_CallbackCompletion: // Pressing Tab
		{
			if (m_MatchedSearchList.size() < 1)
				return 0;

			std::string str = PerformSearchCompletion();
			if (str.empty() == false)
			{
				data->DeleteChars(m_CurrentWordStartPos, data->BufTextLen - m_CurrentWordStartPos);
				data->InsertChars(m_CurrentWordStartPos, str.c_str());
			}
			m_CurrentCmdHistoryIndexOffset = -1;
		}
		break;
	case ImGuiInputTextFlags_CallbackHistory: // Up/Down arrows
		{
			if (m_MatchedSearchList.size() < 1)
			{
				if (data->EventKey == ImGuiKey_DownArrow)
					m_CurrentCmdHistoryIndexOffset = std::max(m_CurrentCmdHistoryIndexOffset - 1, 0);
				else
					m_CurrentCmdHistoryIndexOffset = std::min(m_CurrentCmdHistoryIndexOffset + 1, (int32)m_CommandHistory.size() - 1);

				// Note: This does not change the searchable item!
				if (m_CurrentCmdHistoryIndexOffset >= 0 && m_CurrentCmdHistoryIndexOffset < (int32)m_CommandHistory.size())
				{
					std::string& cmd = m_CommandHistory[m_CommandHistory.size() - m_CurrentCmdHistoryIndexOffset - 1];
					data->DeleteChars(m_CurrentWordStartPos, data->BufTextLen - m_CurrentWordStartPos);
					data->InsertChars(m_CurrentWordStartPos, cmd.c_str());
				}
			}
			else
			{
				if (data->EventKey == ImGuiKey_DownArrow)
					m_CurrentMatchedVarIndex = std::min(m_CurrentMatchedVarIndex + 1, (uint32)m_MatchedSearchList.size() - 1);
				else if (data->EventKey == ImGuiKey_UpArrow)
				{
					if (m_CurrentMatchedVarIndex == UINT32_MAX)
						m_CurrentMatchedVarIndex = (uint32)m_MatchedSearchList.size() - 1;
					else
						m_CurrentMatchedVarIndex = m_CurrentMatchedVarIndex > 0 ? m_CurrentMatchedVarIndex - 1 : 0;
				}

				// Note: This does not change the searchable item!
				RS_ASSERT(m_CurrentMatchedVarIndex < m_MatchedSearchList.size());
				MatchedSearchItem& item = m_MatchedSearchList[m_CurrentMatchedVarIndex];
				data->DeleteChars(m_CurrentWordStartPos, data->BufTextLen - m_CurrentWordStartPos);
				data->InsertChars(m_CurrentWordStartPos, item.fullLine.c_str());
			}
		}
		break;
	default:
		break;
	}
	return 0;
}

bool RS::Console::ExecuteCommand(const std::string& cmdLine)
{
	// Split on whitespace. Repeated spaces give no empty arguments.
	std::vector<std::string> tokens;
	for (std::string& token : Utils::Split(Utils::ReplaceAll(cmdLine, "\t", " "), ' '))
		if (!token.empty())
			tokens.push_back(std::move(token));
	if (tokens.empty())
	{
		RS_NOTIFY_ERROR("Trying to execute an empty command line!");
		RS_LOG_ERROR("[Console] Trying to execute an empty command line!");
		return false;
	}

	// Every command is logged, typed or remote.
	RS_LOG_INFO("[Console] > {}", cmdLine);

	const uint32 numArguments = (uint32)tokens.size() - 1;

	// Find command.
	auto it = FindVar(tokens[0]);
	if (it == m_VariablesMap.end())
	{
		RS_NOTIFY_WARNING("Command '{}' not found!", tokens[0]);
		RS_LOG_WARNING("[Console] Command '{}' not found!", tokens[0]);
		Print(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "Command '{}' not found!", tokens[0]);
		m_CommandHistory.push_back(cmdLine);
		return false;
	}

	Variable& var = it->second;
	const std::string& cmd = var.name; // As registered, whatever case was typed.
	if (var.type == Type::Function)
	{
		RS_NOTIFY_SUCCESS("Executing: {}", cmd);
		Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), cmdLine.c_str());

		FuncArgsInternal args;
		for (uint32 i = 1; i < tokens.size(); ++i)
		{
			FuncArg arg;
			bool isNamed = (tokens[i][0] == '-' && tokens[i].size() > 1 && std::isalpha(tokens[i][1])) ||
				(tokens[i][0] != '-' && std::isalpha(tokens[i][0]));
			if (isNamed)
			{
				arg.name = tokens[i];
				i++;
				if (i >= tokens.size())
				{
					arg.type |= FuncArg::TypeFlag::Named;
					auto argIt = FindVar(arg.name);
					if (argIt != m_VariablesMap.end())
						arg.type |= TypeToFuncArgType(argIt->second.type);
					args.push_back(arg);
					break;
				}
			}
			isNamed = (tokens[i][0] == '-' && tokens[i].size() > 1 && std::isalpha(tokens[i][1])) ||
				(tokens[i][0] != '-' && std::isalpha(tokens[i][0]));
			if (isNamed)
			{
				i--;
				arg.type |= FuncArg::TypeFlag::Named;
				auto argIt = FindVar(arg.name);
				if (argIt != m_VariablesMap.end())
					arg.type |= TypeToFuncArgType(argIt->second.type);
				args.push_back(arg);
				continue;
			}

			std::string value = tokens[i];
			Type type = StringToVarType(value);
			arg.type = FuncArg::TypeFlag::NONE;
			if (IsTypeInt(type) || IsTypeUInt(type))
			{
				type = Type::Int32;
				arg.type = FuncArg::TypeFlag::Int;
			}
			else if (IsTypeFloat(type))
			{
				type = Type::Float;
				arg.type = FuncArg::TypeFlag::Float;
			}
			else if (IsTypeBool(type))
			{
				type = Type::Bool;
				arg.type = FuncArg::TypeFlag::Bool;
			}
			if (!arg.name.empty())
			{
				arg.type |= FuncArg::TypeFlag::Named;
				auto argIt = FindVar(arg.name);
				if (argIt != m_VariablesMap.end())
					arg.type |= TypeToFuncArgType(argIt->second.type);
			}
			StringToVarValue(type, value, (void*)&arg.value);
			args.push_back(arg);
		}
		bool result = var.func(args);
		if (!result)
		{
			RS_LOG_ERROR("[Console] Command '{}' failed.", cmd);
			Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), var.documentation);
		}
		m_CommandHistory.push_back(cmdLine);
		return result;
	}
	else
	{
		if (numArguments == 0)
		{ // Reading
			RS_NOTIFY_SUCCESS("Executing: {}", cmd);
			std::string line = std::format("{} == {}", cmd, VarValueToString(var.type, var.pVar));
			Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), line.c_str());
			m_CommandHistory.push_back(cmdLine);
			return true;
		}
		else if (numArguments == 1 || (numArguments == 2 && tokens[1] == "="))
		{ // Writing
			if (var.flags & Flag::ReadOnly)
			{
				Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), cmdLine.c_str());
				RS_NOTIFY_ERROR("Trying to write to a variable that is read only!");
				RS_LOG_ERROR("[Console] Trying to write to a variable that is read only!");
				Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Trying to write to a variable that is read only!");
				m_CommandHistory.push_back(cmdLine);
				return false;
			}

			std::string value = tokens[numArguments];

			Type type = StringToVarType(value);
			if ((IsTypeInt(type) && IsTypeUInt(var.type)) ||
				(IsTypeUInt(type) && IsTypeInt(var.type)))
			{
				int typeBC = GetByteCountFromType(type);
				int vtypeBC = GetByteCountFromType(var.type);
				if (typeBC <= vtypeBC)
					type = var.type; // Change signed/unsigned.
				else
				{
					Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), cmdLine.c_str());
					std::string wantType = VarTypeToString(var.type);
					std::string gotType = VarTypeToString(type);
					RS_NOTIFY_ERROR("The given type is too large for the stored type. Wants {} but got {}", wantType, gotType);
					RS_LOG_ERROR("[Console] The given type is too large for the stored type. Wants {} but got {}", wantType, gotType);
					Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "The given type is too large for the stored type. Wants {} but got {}", wantType, gotType);
					m_CommandHistory.push_back(cmdLine);
					return false;
				}
			}

			// Convert integer type to bool
			if (IsTypeBool(var.type) && (IsTypeInt(type) || IsTypeUInt(type)))
			{
				RS_NOTIFY_SUCCESS("Executing: {}", cmd);
				if (IsTypeInt(type))
				{
					int64 valueI = 0;
					StringToVarValue(type, value, &valueI);
					*(bool*)var.pVar = valueI != 0;
				}
				else
				{
					uint64 valueUI = 0;
					StringToVarValue(type, value, &valueUI);
					*(bool*)var.pVar = valueUI != 0;
				}
				std::string line = std::format("{} = {}", cmd, value);
				Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), line.c_str());
				m_CommandHistory.push_back(cmdLine);
				return true;
			}
			// Convert integer type to float
			if (IsTypeFloat(var.type) && (IsTypeInt(type) || IsTypeUInt(type)))
			{
				RS_NOTIFY_SUCCESS("Executing: {}", cmd);
				if (IsTypeInt(type))
				{
					int64 valueI = 0;
					StringToVarValue(type, value, &valueI);
					*(float*)var.pVar = (float)valueI;
				}
				else
				{
					uint64 valueUI = 0;
					StringToVarValue(type, value, &valueUI);
					*(float*)var.pVar = (float)valueUI;
				}
				std::string line = std::format("{} = {}", cmd, value);
				Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), line.c_str());
				m_CommandHistory.push_back(cmdLine);
				return true;
			}
			else if (IsOfSameType(type, var.type))
			{
				RS_NOTIFY_SUCCESS("Executing: {}", cmd);
				StringToVarValue(var.type, value, var.pVar);
				std::string line = std::format("{} = {}", cmd, value);
				Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), line.c_str());
				m_CommandHistory.push_back(cmdLine);
				return true;
			}
			else
			{
				Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), cmdLine.c_str());
				std::string wantType = VarTypeToString(var.type);
				std::string gotType = VarTypeToString(type);
				RS_NOTIFY_ERROR("Type does not match! Variable wants {} but got {}", wantType, gotType);
				RS_LOG_ERROR("[Console] Type does not match! Variable wants {} but got {}", wantType, gotType);
				Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Type does not match! Variable wants {} but got {}", wantType, gotType);
				m_CommandHistory.push_back(cmdLine);
				return false;
			}
		}
		else
		{
			Print(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), cmdLine.c_str());
			RS_NOTIFY_ERROR("Writing {} arguments to a variable is not supported!", numArguments);
			RS_LOG_ERROR("[Console] Writing {} arguments to a variable is not supported!", numArguments);
			Print(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Writing {} arguments to a variable is not supported!", numArguments);
			m_CommandHistory.push_back(cmdLine);
			return false;
		}
	}
}

RS::Console::Suggestions RS::Console::FindSuggestions(const std::string& line)
{
	Suggestions result;
	const size_t lastSpace = line.find_last_of(" \t");
	result.wordStart = lastSpace == std::string::npos ? 0 : (uint32)(lastSpace + 1);
	const std::string word = line.substr(result.wordStart);

	// The command and the arguments before the word.
	std::vector<std::string> tokens;
	for (std::string& token : Utils::Split(Utils::ReplaceAll(line.substr(0, result.wordStart), "\t", " "), ' '))
		if (!token.empty())
			tokens.push_back(std::move(token));

	std::vector<std::string> candidates;
	bool candidatesAreCommands = true;
	if (tokens.empty())
	{
		if (word.empty())
			return result;
		candidates = m_SearchableItems;
	}
	else
	{
		auto it = FindVar(tokens[0]);
		if (it == m_VariablesMap.end())
			return result;
		const std::vector<std::string> args(tokens.begin() + 1, tokens.end());
		candidates = GetArgCandidates(it->second, args, candidatesAreCommands);
	}

	// Each part of a command name is searched by matching sequential chars and then combined. Arguments have no parts.
	std::vector<std::string> searchStrings;
	if (candidatesAreCommands)
	{
		searchStrings = Utils::Split(word, '.');
		if (!word.empty() && word.back() == '.') searchStrings.push_back("");
	}
	else if (!word.empty())
		searchStrings.push_back(word);

	for (const std::string& item : candidates)
	{
		// Nothing to suggest when the word is complete.
		if (Utils::ToLower(item) == Utils::ToLower(word))
		{
			result.matches.clear();
			return result;
		}

		Search(item, searchStrings, result.matches);
	}

	// Longest match first, then the earliest one. Otherwise the order of the candidates is kept.
	std::stable_sort(result.matches.begin(), result.matches.end(),
		[](const MatchedSearchItem& a, const MatchedSearchItem& b) -> bool
		{
			if (a.matchedCount != b.matchedCount)
				return a.matchedCount > b.matchedCount;
			return a.startIndex < b.startIndex;
		}
	);
	return result;
}

std::vector<std::string> RS::Console::GetArgCandidates(const Variable& var, const std::vector<std::string>& args, bool& outAreCommands)
{
	std::vector<std::string> candidates;
	outAreCommands = false;
	if (var.argSuggestions)
	{
		candidates = var.argSuggestions(args);
		// Arguments are separated by spaces, so a suggestion with a space could not be used.
		std::erase_if(candidates, [](const std::string& s) { return s.empty() || s.find_first_of(" \t") != std::string::npos; });
	}
	else if (!var.searchableTypes.empty())
	{
		outAreCommands = true;
		if (!args.empty())
			return candidates;
		for (const std::string& name : m_SearchableItems)
		{
			auto it = FindVar(name);
			if (it == m_VariablesMap.end())
				continue;
			const FuncArg::TypeFlags varType = TypeToFuncArgType(it->second.type);
			if (std::any_of(var.searchableTypes.begin(), var.searchableTypes.end(), [&](FuncArg::TypeFlags type) { return (type & varType) != 0; }))
				candidates.push_back(name);
		}
	}
	else if (IsTypeBool(var.type) && !(var.flags & Flag::ReadOnly))
	{
		// "name value" or "name = value"
		if (args.empty() || (args.size() == 1 && args[0] == "="))
			candidates = { "true", "false" };
	}
	return candidates;
}

std::vector<std::string> RS::Console::GetSuggestions(const std::string& line)
{
	std::vector<std::string> result;
	for (MatchedSearchItem& item : FindSuggestions(line).matches)
		result.push_back(std::move(item.fullLine));
	return result;
}

bool RS::Console::SetArgSuggestions(const std::string& name, ArgSuggestions suggestions)
{
	std::lock_guard<std::mutex> lock(m_VariablesMutex);
	auto it = FindVar(name);
	if (it == m_VariablesMap.end())
	{
		RS_LOG_ERROR("[Console] Cannot set argument suggestions, '{}' is not a command!", name);
		return false;
	}
	it->second.argSuggestions = std::move(suggestions);
	return true;
}

bool RS::Console::SetArgSuggestions(const std::string& name, const std::vector<std::string>& firstArgument)
{
	return SetArgSuggestions(name, [firstArgument](const std::vector<std::string>& args)
		{
			return args.empty() ? firstArgument : std::vector<std::string>();
		});
}

int RS::Console::GetByteCountFromType(Type type)
{
	int byteCount = 0;
	if (type == Type::Bool)
		return 1;
	if (IsTypeInt(type))
		byteCount = 1 << ((int)type - (int)Type::Int8);
	if (IsTypeUInt(type))
		byteCount = 1 << ((int)type - (int)Type::UInt8);
	if (IsTypeFloat(type))
		byteCount = 1 << ((int)type - (int)Type::Float);
	return byteCount;
}

std::string RS::Console::PerformSearchCompletion()
{
	// Restriction: Completion can only be done from start of the searchable.

	if (m_MatchedSearchList.size() < 1)
		return std::string(); // No matched searches, cannot complete.

	int32 maxMatchedCount = 0;
	std::vector<MatchedSearchItem> validMatches;
	for (uint32 i = 0; i < m_MatchedSearchList.size(); ++i)
	{
		MatchedSearchItem& item = m_MatchedSearchList[i];
		if (item.startIndex == 0)
		{
			maxMatchedCount = std::max(maxMatchedCount, item.matchedCount);
			validMatches.push_back(item);
		}
	}

	// Only the matches with the longest match are candidates for completion.
	std::erase_if(validMatches, [maxMatchedCount](const MatchedSearchItem& e)->bool { return e.matchedCount != maxMatchedCount; });

	// Get max match.
	for (int32 matchedCount = maxMatchedCount; matchedCount < 512; ++matchedCount)
	{
		// Test with one higher.
		bool foundCompleteTarget = false;
		std::string str;
		int32 currentCount = matchedCount + 1;
		for (uint32 i = 0; i < validMatches.size(); ++i)
		{
			MatchedSearchItem& item = validMatches[i];
			if (item.fullLine.size() < currentCount)
			{
				foundCompleteTarget = true;
				currentCount--;
				str = item.fullLine.substr(0, currentCount); // To be safe, we save it again.
				break;
			}
			else if (str.empty()) str = item.fullLine.substr(0, currentCount);
			else
			{
				if (str != item.fullLine.substr(0, currentCount))
				{
					foundCompleteTarget = true;
					currentCount--;
					str = item.fullLine.substr(0, currentCount); // To be safe, we save it again.
					break;
				}
			}
		}

		if (foundCompleteTarget)
		{
			// The matches are searched again when the completed text is in the input line.
			m_CurrentMatchedVarIndex = UINT32_MAX;
			return str;
		}
	}

	return std::string();
}

std::string RS::Console::VarTypeToString(Type type)
{
	// TODO: Make a static array instead.
	switch (type)
	{
	case RS::Console::Type::Bool:		return "Bool";
	case RS::Console::Type::Int8:		return "Int8";
	case RS::Console::Type::Int16:		return "Int16";
	case RS::Console::Type::Int32:		return "Int32";
	case RS::Console::Type::Int64:		return "Int64";
	case RS::Console::Type::UInt8:		return "UInt8";
	case RS::Console::Type::UInt16:		return "UInt16";
	case RS::Console::Type::UInt32:		return "UInt32";
	case RS::Console::Type::UInt64:		return "UInt64";
	case RS::Console::Type::Float:		return "Float";
	case RS::Console::Type::Double:		return "Double";
	case RS::Console::Type::Function:	return "Function";
	case RS::Console::Type::Unknown:
	default:
		return "Unknown value";
	}
}

std::string RS::Console::VarValueToString(Type type, void* value)
{
	switch (type)
	{
	case RS::Console::Type::Bool:		return *(bool*)value ? "true" : "false";
	case RS::Console::Type::Int8:		return std::to_string(*(int8*)value);
	case RS::Console::Type::Int16:		return std::to_string(*(int16*)value);
	case RS::Console::Type::Int32:		return std::to_string(*(int32*)value);
	case RS::Console::Type::Int64:		return std::to_string(*(int64*)value);
	case RS::Console::Type::UInt8:		return std::to_string(*(uint8*)value);
	case RS::Console::Type::UInt16:		return std::to_string(*(uint16*)value);
	case RS::Console::Type::UInt32:		return std::to_string(*(uint32*)value);
	case RS::Console::Type::UInt64:		return std::to_string(*(uint64*)value);
	case RS::Console::Type::Float:		return std::to_string(*(float*)value);
	case RS::Console::Type::Double:		return std::to_string(*(double*)value);
	case RS::Console::Type::Function:	return "void (func*)(void)";
	case RS::Console::Type::Unknown:
	default:
		return "Unknown value";
	}
}

RS::Console::Type RS::Console::StringToVarValue(Type type, const std::string& str, void* refValue, int _internal)
{
	try
	{
		switch (type)
		{
		case RS::Console::Type::Bool:		*(bool*)refValue = str != "false" && str != "0"; break;
		case RS::Console::Type::Int8:		*(int8*)refValue = (int8)std::stoi(str.c_str()); break;
		case RS::Console::Type::Int16:		*(int16*)refValue = (int16)std::stoi(str.c_str()); break;
		case RS::Console::Type::Int32:		*(int32*)refValue = (int32)std::stoi(str.c_str()); break;
		case RS::Console::Type::Int64:		*(int64*)refValue = (int64)std::stoll(str.c_str()); break;
		case RS::Console::Type::UInt8:		*(uint8*)refValue = (uint8)std::stoul(str.c_str()); break;
		case RS::Console::Type::UInt16:		*(uint16*)refValue = (uint16)std::stoul(str.c_str()); break;
		case RS::Console::Type::UInt32:		*(uint32*)refValue = (uint32)std::stoul(str.c_str()); break;
		case RS::Console::Type::UInt64:		*(uint64*)refValue = (uint64)std::stoull(str.c_str()); break;
		case RS::Console::Type::Float:		*(float*)refValue = (float)std::stof(str.c_str()); break;
		case RS::Console::Type::Double:		*(double*)refValue = (double)std::stod(str.c_str()); break;
		case RS::Console::Type::Function:
		case RS::Console::Type::Unknown:
		default:
			refValue = nullptr;
			break;
		}
	}
	catch (std::invalid_argument const&)
	{
		// Try to change from signed to unsigned
		if (IsTypeInt(type))
			return StringToVarValue((Type)((int32)type + (int32)TypeInfo::NumInts), str, refValue);

		if (IsTypeUInt(type))
			return StringToVarValue(Type::Float, str, refValue, 1);
		if (IsTypeFloat(type) && _internal != 1)
			return StringToVarValue(Type::Int8, str, refValue);

		refValue = nullptr;
		return Type::Unknown;
	}
	catch (std::out_of_range const&)
	{
		// Promote it to a higher value.
		if ((IsTypeInt(type) && type < Type::Int64) ||
			(IsTypeUInt(type) && type < Type::UInt64) || 
			(IsTypeFloat(type) && type < Type::Double))
		{
			return StringToVarValue((Type)((uint32)type+1), str, refValue);
		}
		// Was not able to promote, cannot identify the type.
		return Type::Unknown;
	}

	return type;
}

RS::Console::Type RS::Console::StringToVarType(const std::string& str)
{
	Type initialType = Type::Int32;
	if (str.find('.') != std::string::npos)
		initialType = Type::Float;
	if (Utils::ToLower(str) == "true" ||
		Utils::ToLower(str) == "false")
		initialType = Type::Bool;
	uint64 temp = 0;
	return StringToVarValue(initialType, str, (void*)&temp);
}

void RS::Console::UpdateStateHash(const Variable& var)
{
	m_StateHash = Utils::Hash(m_StateHash, m_VariablesMap.size());
	m_StateHash = Utils::Hash(m_StateHash, var.name);
	m_StateHash = Utils::Hash(m_StateHash, var.flags);
	m_StateHash = Utils::Hash(m_StateHash, var.type);
	m_StateHash = Utils::Hash(m_StateHash, (uint64*)var.pVar);

	m_StateHash = Utils::Hash(m_StateHash);
}

void RS::Console::Search(const std::string& item, const std::vector<std::string>& searchStrings, std::vector<MatchedSearchItem>& refIntermediateMatchedList)
{
	MatchedSearchItem matchedLine;
	std::optional<int32> combinedMatchedCount;
	std::optional<int32> combinedStartIndex;
	std::vector<int32> matchedParts;
	int lastLinePartMatchIndex = -1;
	for (int32 swIndex = 0; swIndex < searchStrings.size(); ++swIndex)
	{
		const std::string& searchWord = searchStrings[swIndex];

		// the searchWord need to mach exact to the line part if it is not the last search word in the list.
		std::string currentSearchString = Utils::ToLower(std::string(searchWord));
		std::string searchableLine = Utils::ToLower(item);

		if (searchStrings.size() > 1) // multiple search words
		{
			std::vector<std::string> searchableLinePartList = Utils::Split(searchableLine, '.');

			if (swIndex != searchStrings.size() - 1)
			{
				// Find first part match.
				if (lastLinePartMatchIndex == -1)
				{
					auto it = std::find(searchableLinePartList.begin(), searchableLinePartList.end(), currentSearchString);
					if (it != searchableLinePartList.end())
					{
						lastLinePartMatchIndex = (int32)(it - searchableLinePartList.begin());

						combinedMatchedCount = (int32)searchableLinePartList[lastLinePartMatchIndex].length();
						int32 startPos = 0;
						for (int32 linePartIndex = 0; linePartIndex < lastLinePartMatchIndex; ++linePartIndex)
							startPos += (linePartIndex == 0 ? 0 : 1) + (int32)searchableLinePartList[linePartIndex].length();
						combinedStartIndex = startPos;
					}
				}
				// All other parts need to match (in order) except the last search word.
				else
				{
					if (lastLinePartMatchIndex + 1 < searchableLinePartList.size())
					{
						if (searchWord == searchableLinePartList[lastLinePartMatchIndex + 1])
						{
							lastLinePartMatchIndex++;
							int32 count = (int32)searchableLinePartList[lastLinePartMatchIndex].length();
							combinedMatchedCount = combinedMatchedCount.value() + count + 1;
						}
						else
						{
							// Did not match consecutive parts, abort search.
							return;
						}
					}
				}

				if (lastLinePartMatchIndex == -1)
				{
					// No first full match, abort search.
					return;
				}
			}
			else // Last part
			{
				// Add the unmatched parts.
				if (combinedStartIndex.value() > 0)
				{
					Line line;
					line.str = item.substr(0, combinedStartIndex.value());
					line.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
					matchedLine.parts.push_back(line);
				}

				Line matchPart;
				matchPart.str = item.substr(combinedStartIndex.value(), combinedMatchedCount.value() + 1);
				matchPart.color = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);
				matchedLine.parts.push_back(matchPart);

				int baseIndex = combinedStartIndex.value() + combinedMatchedCount.value() + 1;
				int matchedCount = -1;

				if (lastLinePartMatchIndex + 1 < searchableLinePartList.size() && !searchWord.empty())
				{
					bool found = false;
					lastLinePartMatchIndex++;
					int startIndex = -1;
					if (SearchSinglePart(currentSearchString, searchableLinePartList[lastLinePartMatchIndex], matchedCount, startIndex))
					{
						if (startIndex == 0 && matchedCount == currentSearchString.size())
						{
							Line line;
							line.str = item.substr(baseIndex, matchedCount + 1);
							line.color = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);
							matchedLine.parts.push_back(line);

							baseIndex += matchedCount + 1;

							combinedMatchedCount = combinedMatchedCount.value() + matchedCount;
							found = true;
						}
					}

					if (!found)
					{
						// Did not find a match in the last line part, abort search.
						return;
					}
				}

				// Add last unmatched part
				if (matchedCount != searchableLinePartList[lastLinePartMatchIndex].length())
				{
					Line line;
					line.str = item.substr(baseIndex);
					line.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
					matchedLine.parts.push_back(line);
				}
			}
		}
		else // Single search word
		{
			int preIndex = 0;
			int matchedCount = -1;
			int startIndex = -1;
			if (SearchSinglePart(currentSearchString, searchableLine, matchedCount, startIndex))
			{
				if (matchedCount != currentSearchString.size())
					return;

				if (combinedMatchedCount.has_value())
				{
					combinedMatchedCount = combinedMatchedCount.value() + matchedCount;
					combinedStartIndex = std::min(combinedStartIndex.value(), startIndex);
				}
				else
				{
					combinedMatchedCount = matchedCount;
					combinedStartIndex = startIndex;
				}

				// Add unmatched part
				if (startIndex != 0 && startIndex != preIndex)
				{
					Line line;
					line.str = item.substr(preIndex, startIndex);
					line.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
					matchedLine.parts.push_back(line);
				}

				// Add matched part
				Line line;
				line.str = item.substr(startIndex, matchedCount);
				line.color = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);
				matchedLine.parts.push_back(line);

				preIndex = startIndex + matchedCount;
			}

			// Add last unmatched part
			if (preIndex != searchableLine.length())
			{
				Line line;
				line.str = item.substr(preIndex);
				line.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
				matchedLine.parts.push_back(line);
			}
		}
	}

	// Add all items when no search string is present.
	if (searchStrings.empty())
	{
		Line line;
		line.str = item;
		line.color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
		matchedLine.parts.push_back(line);
		combinedMatchedCount = 0;
		combinedStartIndex = 0;
	}

	if (combinedMatchedCount.has_value() && (combinedMatchedCount.value() > 0 || searchStrings.empty()))
	{
		matchedLine.fullLine = item;
		matchedLine.matchedCount = combinedMatchedCount.value();
		matchedLine.startIndex = combinedStartIndex.value();
		refIntermediateMatchedList.push_back(matchedLine);
	}
}

bool RS::Console::SearchSinglePart(const std::string& searchWord, const std::string& searchableLine, int& outMatchedCount, int& outStartIndex)
{
	outMatchedCount = -1;
	outStartIndex = -1;
	int currentMatchedCount = 0;
	int currentStartIndex = 0;

	int swIndex = 0;
	for (int i = 0; i < searchableLine.length(); ++i)
	{
		char c = searchableLine[i];
		if (swIndex < searchWord.size() && c == searchWord[swIndex])
		{
			if (swIndex == 0)
			{
				currentStartIndex = i;
				currentMatchedCount = 0;
			}
			currentMatchedCount++;
			swIndex++;
		}
		else
		{
			swIndex = 0;

			if (currentMatchedCount > outMatchedCount)
			{
				outMatchedCount = currentMatchedCount;
				outStartIndex = currentStartIndex;
			}
		}
	}

	if (currentMatchedCount > outMatchedCount)
	{
		outMatchedCount = currentMatchedCount;
		outStartIndex = currentStartIndex;
	}

	if (outMatchedCount == -1)
	{
		outMatchedCount = currentMatchedCount;
		outStartIndex = currentStartIndex;
	}

	return outMatchedCount > 0;
}

namespace
{
	// The console colors its lines by kind: red errors, yellow warnings.
	const char* LineLevel(const ImVec4& color)
	{
		if (color.x > 0.9f && color.y < 0.1f && color.z < 0.1f)
			return "error";
		if (color.x > 0.9f && color.y > 0.9f && color.z < 0.1f)
			return "warning";
		return "info";
	}
}

void RS::Console::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::RegisterCommand({ "console.execute",
		"Runs a command line in the engine console, exactly as if a user typed it into the in-game console and pressed Enter. "
		"Reads a variable ('Console.Opacity'), writes one ('Console.Opacity 0.5') or calls a function with its arguments "
		"('Console.Help profiler.stats', 'Console.ListCommands -d'). Names are not case sensitive. "
		"Answers with 'ok' (false if the command was not found or failed) and the lines the command printed to the console. "
		"console_list lists the commands and their documentation.",
		R"({"type":"object","properties":{"command":{"type":"string","description":"The command line, for example \"Console.Help profiler.stats\"."}},"required":["command"]})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			const std::string commandLine = params.at("command").get<std::string>();
			const size_t firstLine = m_History.size();
			const bool ok = ExecuteCommand(commandLine);

			nlohmann::json output = nlohmann::json::array();
			for (size_t i = std::min(firstLine, m_History.size()); i < m_History.size(); ++i) // Console.Clear empties the log.
				output.push_back({ {"text", m_History[i].str}, {"level", LineLevel(m_History[i].color)} });
			reply.Ok({ {"command", commandLine}, {"ok", ok}, {"output", std::move(output)} });
		});

	RemoteControl::RegisterCommand({ "console.list",
		"Lists the engine console commands a user can run: functions and variables, with their type, current value "
		"(variables), whether they are read only, and their documentation. Run them with console_execute.",
		R"({"type":"object","properties":{"filter":{"type":"string","description":"Only commands whose name contains this text (not case sensitive)."},)"
		R"("kind":{"type":"string","enum":["all","function","variable"],"description":"Default all."}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			const std::string filter = Utils::ToLower(params.value("filter", std::string()));
			const std::string kind = params.value("kind", std::string("all"));
			if (kind != "all" && kind != "function" && kind != "variable")
			{
				reply.Error("kind must be all, function or variable.");
				return;
			}

			std::vector<Variable> variables;
			{
				std::lock_guard<std::mutex> lock(m_VariablesMutex);
				for (const auto& [key, var] : m_VariablesMap)
				{
					const bool isFunction = var.type == Type::Function;
					if ((kind == "function" && !isFunction) || (kind == "variable" && isFunction))
						continue;
					if (!filter.empty() && key.find(filter) == std::string::npos)
						continue;
					variables.push_back(var);
				}
			}
			std::sort(variables.begin(), variables.end(), [](const Variable& a, const Variable& b) { return Utils::ToLower(a.name) < Utils::ToLower(b.name); });

			nlohmann::json commands = nlohmann::json::array();
			for (const Variable& var : variables)
			{
				nlohmann::json entry = {
					{"name", var.name},
					{"kind", var.type == Type::Function ? "function" : "variable"},
					{"type", VarTypeToString(var.type)},
					{"documentation", var.documentation},
				};
				if (var.type != Type::Function)
				{
					entry["value"] = VarValueToString(var.type, var.pVar);
					entry["readOnly"] = (var.flags & Flag::ReadOnly) != 0;
				}
				commands.push_back(std::move(entry));
			}
			reply.Ok({ {"count", commands.size()}, {"commands", std::move(commands)} });
		});
#endif
}
