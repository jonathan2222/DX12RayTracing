#include "PreCompiled.h"
#include "EditorHistory.h"

#include "Editor.h"
#include "Assets/AssetReferences.h"
#include "Core/Console.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"

#include <imgui_internal.h>
#include <filesystem>

namespace
{
	const float s_LevelCheckInterval = 0.25f;	// Seconds between level checks without user input.
	const float s_WheelSettleTime = 0.35f;		// Mouse wheel steps closer than this are one step.
	const int32 s_JoinFrames = 3;				// Changes without input this soon after a step join it.
	const int32 s_StartupFrames = 60;			// The editor settles (windows open, the canvas frames the level).
	const size_t s_MaxLabelParts = 3;

	// The entities of a level document in draw order, flattened.
	struct FlatEntity
	{
		const nlohmann::json* pEntity = nullptr;
		RS::EntityId id = RS::InvalidEntityId;
		size_t layer = 0;
		RS::EntityId parent = RS::InvalidEntityId;
		std::string name;
	};

	void Flatten(const nlohmann::json& entities, size_t layer, RS::EntityId parent, std::vector<FlatEntity>& out)
	{
		if (!entities.is_array())
			return;
		for (const nlohmann::json& entity : entities)
		{
			const RS::EntityId id = entity.value("id", RS::InvalidEntityId);
			out.push_back({ &entity, id, layer, parent, entity.value("name", std::string()) });
			if (const auto it = entity.find("children"); it != entity.end())
				Flatten(*it, layer, id, out);
		}
	}

	std::vector<FlatEntity> FlattenLevel(const nlohmann::json& level)
	{
		std::vector<FlatEntity> out;
		if (const auto layers = level.find("layers"); layers != level.end() && layers->is_array())
		{
			for (size_t i = 0; i < layers->size(); ++i)
				if (const auto it = (*layers)[i].find("entities"); it != (*layers)[i].end())
					Flatten(*it, i, RS::InvalidEntityId, out);
		}
		return out;
	}

	const nlohmann::json& Member(const nlohmann::json& object, const char* pKey)
	{
		static const nlohmann::json s_Null;
		if (!object.is_object())
			return s_Null;
		const auto it = object.find(pKey);
		return it != object.end() ? *it : s_Null;
	}

	std::string Quote(const std::string& name) { return "'" + name + "'"; }

	// "Move 'Cube'", "Add Sprite to 'Cube'", "Change 'Cube' Sprite.Color", ... for one entity whose components changed.
	std::string DescribeComponents(const std::string& entity, const nlohmann::json& before, const nlohmann::json& after)
	{
		if (!before.is_object() || !after.is_object())
			return "Edit " + Quote(entity);
		for (const auto& [name, value] : after.items())
			if (!before.contains(name))
				return "Add " + name + " to " + Quote(entity);
		for (const auto& [name, value] : before.items())
			if (!after.contains(name))
				return "Remove " + name + " from " + Quote(entity);
		for (const auto& [name, value] : after.items())
		{
			const nlohmann::json& old = before[name];
			if (old == value)
				continue;
			std::vector<std::string> fields;
			if (value.is_object())
				for (const auto& [field, fieldValue] : value.items())
					if (Member(old, field.c_str()) != fieldValue)
						fields.push_back(field);
			if (name == "Transform" && fields.size() == 1)
			{
				if (fields[0] == "Position") return "Move " + Quote(entity);
				if (fields[0] == "Rotation") return "Rotate " + Quote(entity);
				if (fields[0] == "Scale") return "Scale " + Quote(entity);
			}
			if (fields.size() == 1)
				return "Change " + Quote(entity) + " " + name + "." + fields[0];
			return "Change " + Quote(entity) + " " + name;
		}
		return "Edit " + Quote(entity);
	}
}

void RSE::EditorHistory::Reset()
{
	m_Entries.clear();
	m_Current = 0;
	m_Entries.push_back({ Capture(true), "Start" });
	m_SeenLevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();
	// While the editor starts up, what changes on its own belongs to the first step.
	m_FramesSinceStep = -s_StartupFrames;
	m_PendingInput = false;
	m_LevelCheckTimer = s_LevelCheckInterval;
}

void RSE::EditorHistory::Update(bool userInput)
{
	const ImGuiIO& io = ImGui::GetIO();
	if (io.MouseWheel != 0.f || io.MouseWheelH != 0.f)
		m_TimeSinceWheel = 0.f;
	else
		m_TimeSinceWheel += io.DeltaTime;

	m_PendingInput |= userInput || DetectUserInput();
	if (m_Entries.empty() || IsBusy())
		return;

	const bool input = m_PendingInput;
	m_PendingInput = false;
	m_FramesSinceStep = std::min(m_FramesSinceStep + 1, 1000000);
	m_LevelCheckTimer -= io.DeltaTime;
	const bool levelReplaced = RS::SceneManager::Get()->GetLevelGeneration() != m_SeenLevelGeneration;
	// What selects something often made it too, such as pasting: that is one step.
	const uint64 selectionVersion = Editor::Get()->GetSelection().version;
	const bool selectionChanged = selectionVersion != m_SeenSelectionVersion;
	m_SeenSelectionVersion = selectionVersion;
	CheckForChanges(input, input || levelReplaced || selectionChanged || m_LevelCheckTimer <= 0.f, true);
}

void RSE::EditorHistory::Commit()
{
	if (!m_Entries.empty())
		CheckForChanges(true, true, false);
}

void RSE::EditorHistory::CheckForChanges(bool userInput, bool checkLevel, bool allowJoin)
{
	if (checkLevel)
	{
		m_LevelCheckTimer = s_LevelCheckInterval;
		m_SeenLevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();
	}

	State live = Capture(checkLevel);
	State& current = m_Entries[m_Current].state;
	// Console variables the program changes by itself are not the user's.
	if (!userInput)
		current.consoleVariables = live.consoleVariables;
	if (IsSameState(live, current))
		return;

	// Something that followed a step on its own (the canvas framing a level that was just opened) is part of it.
	if (allowJoin && !userInput && m_FramesSinceStep <= s_JoinFrames && m_Current + 1 == m_Entries.size())
	{
		current = std::move(live);
		return;
	}
	std::string label = Describe(current, live);
	Push(std::move(live), std::move(label));
}

void RSE::EditorHistory::AdoptLiveState()
{
	if (m_Entries.empty())
		return;
	m_SeenLevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();
	m_Entries[m_Current].state = Capture(true);
}

void RSE::EditorHistory::RenameAssets(const RS::AssetRenames& renames)
{
	std::vector<std::string> oldNames;
	for (const auto& [from, to] : renames.GetAll())
		oldNames.push_back(RS::Utils::ToLower(RS::Assets::GetLabel(from)));
	const auto renameLevel = [&](std::string& text, const std::string& path)
		{
			// Most levels do not name it: searching is much faster than reading them.
			const std::string lower = RS::Utils::ToLower(text);
			if (std::none_of(oldNames.begin(), oldNames.end(), [&](const std::string& name) { return lower.find(name) != std::string::npos; }))
				return;
			nlohmann::json document = nlohmann::json::parse(text, nullptr, false);
			const RS::AssetKind kind = RS::Prefabs::IsPrefabFile(path) ? RS::AssetKind::Prefab : RS::AssetKind::Level;
			if (!document.is_discarded() && RS::AssetReferences::Rename(document, { kind, path }, renames))
				text = document.dump();
		};

	// Steps share their levels.
	std::map<const LevelState*, std::shared_ptr<const LevelState>> levels;
	for (Entry& entry : m_Entries)
	{
		if (entry.state.pLevel)
		{
			std::shared_ptr<const LevelState>& pRenamed = levels[entry.state.pLevel.get()];
			if (!pRenamed)
			{
				auto pLevel = std::make_shared<LevelState>(*entry.state.pLevel);
				renameLevel(pLevel->document, pLevel->path);
				renameLevel(pLevel->savedState, pLevel->path);
				pLevel->path = renames.FindPath(pLevel->path).value_or(pLevel->path);
				pRenamed = std::move(pLevel);
			}
		}
		for (const EditorWindow* pWindow : Editor::Get()->m_EditorWindows)
		{
			if (nlohmann::json& states = entry.state.windows["state"]; states.contains(pWindow->GetName()))
				pWindow->RenameInHistoryState(states[pWindow->GetName()], renames);
		}
	}
	for (Entry& entry : m_Entries)
	{
		if (entry.state.pLevel)
			entry.state.pLevel = levels[entry.state.pLevel.get()];
	}
}

void RSE::EditorHistory::BeginPlay()
{
	Commit();
}

void RSE::EditorHistory::EndPlay(bool restoreViews)
{
	if (m_Entries.empty())
		return;

	// The level is the one from before play, restored: keep the selection and the windows' views of it.
	Editor* pEditor = Editor::Get();
	pEditor->m_LevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();
	const State& before = m_Entries[m_Current].state;
	ApplySelection(before.selection);
	const nlohmann::json& savedStates = Member(before.windows, "state");
	nlohmann::json projectStates = nlohmann::json::object();
	for (EditorWindow* pWindow : pEditor->m_EditorWindows)
	{
		if (!pWindow->IsHistoryStateOfLevel())
			projectStates[pWindow->GetName()] = Member(savedStates, pWindow->GetName().c_str());
		const nlohmann::json state = restoreViews && pWindow->IsHistoryStateOfLevel() ? Member(savedStates, pWindow->GetName().c_str()) : pWindow->GetHistoryState();
		if (!state.is_null())
			pWindow->SetHistoryState(state);
	}

	AdoptLiveState();
	// What was changed in the project is a step of its own, so that it can be undone.
	nlohmann::json& currentStates = m_Entries[m_Current].state.windows["state"];
	for (const auto& [name, state] : projectStates.items())
	{
		if (!state.is_null() && currentStates.contains(name))
			currentStates[name] = state;
	}
	Commit();
	m_PendingInput = false;
	m_FramesSinceStep = s_JoinFrames + 1;
	m_LevelCheckTimer = s_LevelCheckInterval;
}

bool RSE::EditorHistory::CanUndo() const
{
	return m_Current > 0 && !RS::SceneManager::Get()->IsPlaying();
}

bool RSE::EditorHistory::CanRedo() const
{
	return m_Current + 1 < m_Entries.size() && !RS::SceneManager::Get()->IsPlaying();
}

void RSE::EditorHistory::Push(State state, std::string label)
{
	// A new step drops the steps that were undone.
	m_Entries.resize(m_Current + 1);
	m_Entries.push_back({ std::move(state), std::move(label) });
	if (m_Entries.size() > MaxEntries)
		m_Entries.erase(m_Entries.begin(), m_Entries.begin() + (m_Entries.size() - MaxEntries));
	m_Current = m_Entries.size() - 1;
	m_FramesSinceStep = 0;
}

// Undo, redo and jumps first make a step of what changed since the last one, so that it can be redone.
bool RSE::EditorHistory::Undo()
{
	if (IsBusy() || m_Entries.empty())
		return false;
	Commit();
	return m_Current > 0 && GoTo(m_Current - 1);
}

bool RSE::EditorHistory::Redo()
{
	if (IsBusy() || m_Entries.empty())
		return false;
	Commit();
	return GoTo(m_Current + 1);
}

bool RSE::EditorHistory::JumpTo(size_t index)
{
	if (IsBusy() || m_Entries.empty())
		return false;
	Commit();
	return GoTo(index);
}

bool RSE::EditorHistory::GoTo(size_t index)
{
	if (index >= m_Entries.size() || index == m_Current)
		return false;

	const State target = m_Entries[index].state;
	Apply(target);
	m_Current = index;
	m_SeenLevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();

	// The step now describes the editor exactly as it is, so the next check finds nothing new.
	m_Entries[m_Current].state = Capture(true);
	m_FramesSinceStep = s_JoinFrames + 1;
	m_LevelCheckTimer = s_LevelCheckInterval;
	return true;
}

bool RSE::EditorHistory::IsBusy() const
{
	if (ImGui::IsAnyMouseDown() || m_TimeSinceWheel < s_WheelSettleTime)
		return true;
	if (Editor::Get()->m_PendingLevelChange || RS::SceneManager::Get()->IsPlaying())
		return true;

	// A widget being dragged or typed in. The console's input line keeps the keyboard whenever the console is open,
	// so it does not count.
	const ImGuiContext& g = *GImGui;
	if (g.ActiveId != 0)
	{
		const ImGuiWindow* pWindow = g.ActiveIdWindow ? g.ActiveIdWindow->RootWindow : nullptr;
		if (!pWindow || std::strcmp(pWindow->Name, "_RS_Console") != 0)
			return true;
	}
	return false;
}

bool RSE::EditorHistory::DetectUserInput()
{
	const ImGuiIO& io = ImGui::GetIO();
	if (io.MouseWheel != 0.f || io.MouseWheelH != 0.f)
		return true;
	for (int button = 0; button < ImGuiMouseButton_COUNT; ++button)
		if (ImGui::IsMouseClicked(button) || ImGui::IsMouseReleased(button))
			return true;
	for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
		if (ImGui::IsKeyPressed((ImGuiKey)key, false) || ImGui::IsKeyReleased((ImGuiKey)key))
			return true;
	return false;
}

bool RSE::EditorHistory::IsSameState(const State& a, const State& b)
{
	const bool sameLevel = a.pLevel == b.pLevel || (a.pLevel && b.pLevel && *a.pLevel == *b.pLevel);
	return sameLevel && a.selection == b.selection && a.windows == b.windows && a.consoleVariables == b.consoleVariables;
}

RSE::EditorHistory::State RSE::EditorHistory::Capture(bool withLevel)
{
	Editor* pEditor = Editor::Get();
	RS::SceneManager* pScene = RS::SceneManager::Get();
	RS::Level* pLevel = pEditor->GetLevel();
	const State* pCurrent = m_Entries.empty() ? nullptr : &m_Entries[m_Current].state;
	State state;

	// The level, shared with the current step when it is the same.
	if (withLevel || !pCurrent)
	{
		if (pLevel)
		{
			auto pLevelState = std::make_shared<LevelState>();
			pLevelState->document = RS::LevelSerializer::ToJson(*pLevel).dump();
			pLevelState->path = pScene->GetActiveLevelPath();
			pLevelState->savedState = pScene->GetSavedState();
			pEditor->m_HasUnsavedChanges = pLevelState->document != pLevelState->savedState;
			if (pCurrent && pCurrent->pLevel && *pCurrent->pLevel == *pLevelState)
				state.pLevel = pCurrent->pLevel;
			else
				state.pLevel = std::move(pLevelState);
		}
	}
	else
		state.pLevel = pCurrent->pLevel;

	const EditorSelection& selection = pEditor->m_Selection;
	state.selection.kind = (int32)selection.kind;
	if (pLevel && selection.kind == EditorSelection::Kind::Entity)
	{
		for (const RS::ECS::Entity entity : selection.entities)
			state.selection.entities.push_back(pLevel->GetId(entity));
	}
	else if (pLevel && selection.kind == EditorSelection::Kind::Layer)
		state.selection.layerIndex = pLevel->GetLayerIndex(selection.layer);

	// Windows: which are open, and their own state.
	nlohmann::json open = nlohmann::json::object();
	nlohmann::json windowStates = nlohmann::json::object();
	for (EditorWindow* pWindow : pEditor->m_EditorWindows)
	{
		open[pWindow->GetName()] = pWindow->GetEnable();
		nlohmann::json windowState = pWindow->GetHistoryState();
		if (!windowState.is_null())
			windowStates[pWindow->GetName()] = std::move(windowState);
	}
	RS::Console* pConsole = RS::Console::Get();
	open["Console"] = pConsole && pConsole->IsEnabled();
	open[Editor::m_sImGuiDemoWindowName] = pEditor->m_ShowImGuiDemoWindow;
	open[Editor::m_sToastDemoWindowName] = pEditor->m_ShowToastDemoWindow;
	state.windows = { {"open", std::move(open)}, {"state", std::move(windowStates)} };

	// Console variables, with the level (they change rarely and reading them all takes a little while).
	if ((withLevel || !pCurrent) && pConsole)
	{
		for (const RS::Console::Variable& variable : pConsole->GetVariables(RS::Console::s_VariableTypes))
		{
			if ((variable.flags & RS::Console::Flag::ReadOnly) || !variable.pVar)
				continue;
			state.consoleVariables[variable.name] = RS::Console::VarValueToString(variable.type, variable.pVar);
		}
	}
	else if (pCurrent)
		state.consoleVariables = pCurrent->consoleVariables;
	return state;
}

void RSE::EditorHistory::Apply(const State& target)
{
	Editor* pEditor = Editor::Get();
	RS::SceneManager* pScene = RS::SceneManager::Get();
	const State& current = m_Entries[m_Current].state;

	// The level first: the selection and the windows refer to it.
	if (target.pLevel && !(current.pLevel && *current.pLevel == *target.pLevel))
	{
		const nlohmann::json document = nlohmann::json::parse(target.pLevel->document, nullptr, false);
		if (document.is_discarded() || !pScene->RestoreLevel(document, target.pLevel->path, target.pLevel->savedState))
			RS_LOG_ERROR("Undo: could not restore the level.");
		// The level is the same one, restored: keep the selection (set below) and the windows' views of it.
		pEditor->m_LevelGeneration = pScene->GetLevelGeneration();
	}

	ApplySelection(target.selection);

	// Windows.
	const nlohmann::json& open = Member(target.windows, "open");
	const nlohmann::json& windowStates = Member(target.windows, "state");
	for (EditorWindow* pWindow : pEditor->m_EditorWindows)
	{
		const nlohmann::json& enabled = Member(open, pWindow->GetName().c_str());
		if (enabled.is_boolean())
		{
			pWindow->GetEnable() = enabled.get<bool>();
			pEditor->m_PersistentData["Windows"][pWindow->GetName()]["Active"] = enabled.get<bool>();
		}
		const nlohmann::json& windowState = Member(windowStates, pWindow->GetName().c_str());
		if (!windowState.is_null())
			pWindow->SetHistoryState(windowState);
	}
	RS::Console* pConsole = RS::Console::Get();
	if (const nlohmann::json& console = Member(open, "Console"); pConsole && console.is_boolean() && console.get<bool>() != pConsole->IsEnabled())
	{
		if (console.get<bool>())
			pConsole->Enable();
		else
			pConsole->Disable();
	}
	if (const nlohmann::json& demo = Member(open, Editor::m_sImGuiDemoWindowName.c_str()); demo.is_boolean())
		pEditor->m_ShowImGuiDemoWindow = demo.get<bool>();
	if (const nlohmann::json& toast = Member(open, Editor::m_sToastDemoWindowName.c_str()); toast.is_boolean())
		pEditor->m_ShowToastDemoWindow = toast.get<bool>();

	// Console variables.
	if (pConsole)
	{
		for (const auto& [name, value] : target.consoleVariables)
		{
			RS::Console::Variable* pVariable = pConsole->GetVariable(name);
			if (pVariable && pVariable->pVar && RS::Console::VarValueToString(pVariable->type, pVariable->pVar) != value)
				RS::Console::StringToVarValue(pVariable->type, value, pVariable->pVar);
		}
	}
}

void RSE::EditorHistory::ApplySelection(const SelectionState& target)
{
	RS::Level* pLevel = Editor::Get()->GetLevel();
	EditorSelection& selection = Editor::Get()->m_Selection;
	switch ((EditorSelection::Kind)target.kind)
	{
	case EditorSelection::Kind::Entity:
	{
		std::vector<RS::ECS::Entity> found;
		for (const RS::EntityId id : target.entities)
			found.push_back(pLevel ? pLevel->Resolve(RS::EntityRef{ id }) : RS::ECS::NullEntity);
		selection.SelectEntities(found);
		break;
	}
	case EditorSelection::Kind::Layer:
		if (pLevel && target.layerIndex >= 0 && target.layerIndex < (int32)pLevel->GetLayers().size())
			selection.SelectLayer(pLevel->GetLayers()[target.layerIndex].id);
		else
			selection.Clear();
		break;
	case EditorSelection::Kind::Level:
		selection.SelectLevel();
		break;
	default:
		selection.Clear();
		break;
	}
}

std::string RSE::EditorHistory::Describe(const State& before, const State& after) const
{
	std::vector<std::string> parts;
	if (before.pLevel && after.pLevel && !(*before.pLevel == *after.pLevel))
		parts.push_back(DescribeLevel(*before.pLevel, *after.pLevel));
	else if (!before.pLevel != !after.pLevel)
		parts.push_back("Change level");

	if (!(before.selection == after.selection))
		parts.push_back(DescribeSelection());

	const nlohmann::json& openBefore = Member(before.windows, "open");
	const nlohmann::json& openAfter = Member(after.windows, "open");
	if (openAfter.is_object())
	{
		for (const auto& [name, value] : openAfter.items())
		{
			if (Member(openBefore, name.c_str()) != value)
				parts.push_back((value.is_boolean() && value.get<bool>() ? "Open " : "Close ") + name);
		}
	}

	const nlohmann::json& statesBefore = Member(before.windows, "state");
	const nlohmann::json& statesAfter = Member(after.windows, "state");
	for (EditorWindow* pWindow : Editor::Get()->m_EditorWindows)
	{
		const nlohmann::json& stateBefore = Member(statesBefore, pWindow->GetName().c_str());
		const nlohmann::json& stateAfter = Member(statesAfter, pWindow->GetName().c_str());
		if (stateBefore != stateAfter)
			parts.push_back(pWindow->DescribeHistoryChange(stateBefore, stateAfter));
	}

	for (const auto& [name, value] : after.consoleVariables)
	{
		const auto it = before.consoleVariables.find(name);
		if (it == before.consoleVariables.end() || it->second != value)
			parts.push_back("Set " + name + " to " + value);
	}

	if (parts.empty())
		return "Change";
	std::string label;
	for (size_t i = 0; i < parts.size() && i < s_MaxLabelParts; ++i)
		label += (i == 0 ? "" : ", ") + parts[i];
	if (parts.size() > s_MaxLabelParts)
		label += ", ...";
	return label;
}

std::string RSE::EditorHistory::DescribeLevel(const LevelState& before, const LevelState& after)
{
	if (before.path != after.path)
	{
		if (after.path.empty())
			return "New level";
		return (RS::Prefabs::IsPrefabFile(after.path) ? "Open prefab " : "Open level ") + Quote(RS::LevelSerializer::GetLevelNameFromPath(after.path));
	}

	nlohmann::json a = nlohmann::json::parse(before.document, nullptr, false);
	nlohmann::json b = nlohmann::json::parse(after.document, nullptr, false);
	if (a.is_discarded() || b.is_discarded())
		return "Edit level";
	// Compare prefab instances as the entities they are.
	try
	{
		const bool wasDifferent = a != b;
		RS::Prefabs::ExpandAll(a);
		RS::Prefabs::ExpandAll(b);
		if (wasDifferent && a == b)
			return "Apply to prefab"; // What was an override is in the prefab now.
	}
	catch (const std::exception&)
	{
		return "Edit level";
	}

	if (Member(a, "name") != Member(b, "name"))
		return "Rename level to " + Quote(Member(b, "name").is_string() ? Member(b, "name").get<std::string>() : "");
	if (Member(a, "settings") != Member(b, "settings"))
		return "Change level settings";

	// Layers.
	const nlohmann::json& layersA = Member(a, "layers");
	const nlohmann::json& layersB = Member(b, "layers");
	if (layersA.is_array() && layersB.is_array())
	{
		const auto layerName = [](const nlohmann::json& layer) { return Quote(layer.value("name", std::string())); };
		if (layersA.size() != layersB.size())
		{
			const bool added = layersB.size() > layersA.size();
			const nlohmann::json& more = added ? layersB : layersA;
			const nlohmann::json& fewer = added ? layersA : layersB;
			size_t i = 0;
			while (i < fewer.size() && Member(fewer[i], "name") == Member(more[i], "name"))
				++i;
			return (added ? "Add layer " : "Delete layer ") + layerName(more[std::min(i, more.size() - 1)]);
		}
		for (size_t i = 0; i < layersA.size(); ++i)
		{
			const nlohmann::json& la = layersA[i];
			const nlohmann::json& lb = layersB[i];
			if (Member(la, "name") != Member(lb, "name"))
			{
				// Same names in another order: the layers were reordered.
				bool reordered = false;
				for (const nlohmann::json& other : layersA)
					reordered |= Member(other, "name") == Member(lb, "name");
				return reordered ? "Move layer " + layerName(lb) : "Rename layer " + layerName(la) + " to " + layerName(lb);
			}
			if (Member(la, "visible") != Member(lb, "visible"))
				return (lb.value("visible", true) ? "Show layer " : "Hide layer ") + layerName(lb);
			if (Member(la, "locked") != Member(lb, "locked"))
				return (lb.value("locked", false) ? "Lock layer " : "Unlock layer ") + layerName(lb);
		}
	}

	// Entities.
	const std::vector<FlatEntity> ea = FlattenLevel(a);
	const std::vector<FlatEntity> eb = FlattenLevel(b);
	std::unordered_map<RS::EntityId, const FlatEntity*> oldEntities, newEntities;
	for (const FlatEntity& entity : ea)
		oldEntities[entity.id] = &entity;
	for (const FlatEntity& entity : eb)
		newEntities[entity.id] = &entity;

	// The first of 'entities' that is not in 'others', and how many there are.
	const auto findNew = [](const std::vector<FlatEntity>& entities, const std::unordered_map<RS::EntityId, const FlatEntity*>& others)
		{
			std::pair<const FlatEntity*, size_t> result{ nullptr, 0 };
			for (const FlatEntity& entity : entities)
			{
				if (others.contains(entity.id))
					continue;
				if (result.second++ == 0)
					result.first = &entity;
			}
			return result;
		};
	const auto [pAdded, addedCount] = findNew(eb, oldEntities);
	const auto [pDeleted, deletedCount] = findNew(ea, newEntities);
	if (pAdded && pDeleted)
		return "Edit level";
	if (pAdded || pDeleted)
	{
		const size_t count = pAdded ? addedCount : deletedCount;
		return (pAdded ? "Add " : "Delete ") + Quote((pAdded ? pAdded : pDeleted)->name) + (count == 1 ? "" : " (" + std::to_string(count) + " entities)");
	}

	// What happened to the first of those that changed, and how many did.
	std::string change;
	size_t changedCount = 0;
	for (const FlatEntity& entity : eb)
	{
		const FlatEntity& old = *oldEntities.at(entity.id);
		const nlohmann::json& componentsA = Member(*old.pEntity, "components");
		const nlohmann::json& componentsB = Member(*entity.pEntity, "components");
		const bool isMoved = old.parent != entity.parent || (entity.parent == RS::InvalidEntityId && old.layer != entity.layer);
		if (old.name == entity.name && componentsA == componentsB && !isMoved)
			continue;
		if (changedCount++ > 0)
			continue;
		if (old.name != entity.name)
			change = "Rename " + Quote(old.name) + " to " + Quote(entity.name);
		else if (componentsA != componentsB)
			change = DescribeComponents(entity.name, componentsA, componentsB);
		else
			change = "Move " + Quote(entity.name) + " in the hierarchy";
	}
	if (changedCount > 0)
		return change + (changedCount == 1 ? "" : " (" + std::to_string(changedCount) + " entities)");
	// The same entities in another order: one moved up, or down past the one that is now in its place.
	for (size_t i = 0; i < eb.size(); ++i)
	{
		if (ea[i].id != eb[i].id)
			return "Move " + Quote(i + 1 < ea.size() && ea[i + 1].id == eb[i].id ? ea[i].name : eb[i].name) + " in the hierarchy";
	}
	for (size_t i = 0; i < std::min(ea.size(), eb.size()); ++i)
	{
		if (ea[i].pEntity->contains("prefab") != eb[i].pEntity->contains("prefab"))
			return (eb[i].pEntity->contains("prefab") ? "Create prefab from " : "Unpack ") + Quote(eb[i].name);
	}
	return "Edit level";
}

std::string RSE::EditorHistory::DescribeSelection() const
{
	Editor* pEditor = Editor::Get();
	const EditorSelection& selection = pEditor->m_Selection;
	RS::Level* pLevel = pEditor->GetLevel();
	switch (selection.kind)
	{
	case EditorSelection::Kind::Entity:
		if (selection.HasSeveral())
			return "Select " + std::to_string(selection.entities.size()) + " entities";
		return pLevel && pLevel->IsValid(selection.entity) ? "Select " + Quote(pLevel->GetEntityName(selection.entity)) : "Select";
	case EditorSelection::Kind::Layer:
	{
		const RS::Layer* pLayer = pLevel ? pLevel->GetLayer(selection.layer) : nullptr;
		return pLayer ? "Select layer " + Quote(pLayer->name) : "Select layer";
	}
	case EditorSelection::Kind::Level:
		return "Select level settings";
	default:
		return "Clear selection";
	}
}
