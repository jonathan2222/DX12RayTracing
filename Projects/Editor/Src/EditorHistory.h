#pragma once

#include "Assets/AssetReferences.h"
#include "Scene/EntityRef.h"

#include <nlohmann/json.hpp>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace RSE
{
	/*
		The undo history of the editor: Ctrl+Z goes back one step, Ctrl+Y (or Ctrl+Shift+Z) forward again. The History
		window lists the steps and jumps to any of them.

		A step is a snapshot of everything the user can change in the editor:
		- the level: its content (LevelSerializer JSON) and the file it belongs to, so a new or opened level is a step
		  too, and undoing it brings back the previous level with its unsaved changes;
		- the selection;
		- which windows are open (the editor windows, the console and the demo windows);
		- each window's own state (EditorWindow::GetHistoryState): the canvas camera, grid and gizmo, the hierarchy's
		  filter, the input actions;
		- the console variables that are not read only.

		What is outside the editor is not undone: saving writes the file, and undoing after a save makes the level
		differ from its file again (save again to write the older state).

		While a level is playing no steps are taken, and undo and redo do nothing. BeginPlay and EndPlay make sure that the
		history goes on after play as if the game had never run.

		Steps are found by comparing, not recorded by the code that changes things, so every change is caught: from a
		window, a shortcut, the console or a remote command. A step is taken once the user is done with an interaction:
		no mouse button held, no widget being dragged or typed in, and no mouse wheel turned for a moment. A whole camera
		drag, a gizmo drag or typing a name is one step. Changes that follow on their own a frame or two after a step
		(the canvas framing a level that was just opened) join that step. Console variables that change with no user
		input (the program sets them) are not steps.

		The level is serialized to compare it, so it is checked only after user input, after a level change, and a few
		times a second otherwise. That check also tells the editor whether the level has unsaved changes.
	*/
	class EditorHistory
	{
	public:
		// The level of a step. Steps that did not change the level share it.
		struct LevelState
		{
			std::string document;		// LevelSerializer::ToJson, dumped.
			std::string path;			// Its file; empty if never saved.
			std::string savedState;		// What counts as saved (SceneManager::GetSavedState) when it was taken.

			bool operator==(const LevelState& other) const { return document == other.document && path == other.path; }
		};

		// Entities by their stable id and layers by position, since restoring a level gives them new handles.
		struct SelectionState
		{
			int32 kind = 0;				// EditorSelection::Kind.
			std::vector<RS::EntityId> entities;
			int32 layerIndex = -1;

			bool operator==(const SelectionState&) const = default;
		};

		struct State
		{
			std::shared_ptr<const LevelState> pLevel;
			SelectionState selection;
			nlohmann::json windows;		// {"open": {name: bool}, "state": {name: EditorWindow::GetHistoryState()}}
			std::map<std::string, std::string> consoleVariables;	// Name -> value, as the console prints it.
		};

		struct Entry
		{
			State state;
			std::string label;			// What the step did, for the History window.
		};

		static constexpr size_t MaxEntries = 1000;

		// Forgets every step: the editor as it is now becomes the first.
		void Reset();
		// Once per frame, after the windows and the deferred actions: takes a step if something changed and the user is
		// done. 'userInput': something happened this frame that ImGui does not see as input (deferred actions ran).
		void Update(bool userInput);
		// Takes a step now if something changed, even in the middle of an interaction.
		void Commit();
		// Makes the current step match the editor without taking a step: after saving (which can rename the level).
		void AdoptLiveState();
		// Asset files were renamed: every step names them by their new names.
		void RenameAssets(const RS::AssetRenames& renames);

		// Right before play starts: takes a step of what is not in one yet.
		void BeginPlay();
		// Right after play stopped and the level was restored: restores the selection. What else the user changed in the
		// editor while playing (the camera, open windows) becomes part of the current step, except that the windows show
		// the level as before play when 'restoreViews' is set. Changes to the project (the input actions) become a step.
		void EndPlay(bool restoreViews);

		// Undo and redo do nothing while the user is in the middle of an interaction (IsBusy) or at either end.
		bool Undo();
		bool Redo();
		// Goes to step 'index' (0 is the oldest), undoing or redoing every step in between.
		bool JumpTo(size_t index);
		bool CanUndo() const;
		bool CanRedo() const;
		// A mouse button is held, a widget is being dragged or typed in, the wheel turned a moment ago, the editor asks
		// about unsaved changes, or a level is playing.
		bool IsBusy() const;

		const std::vector<Entry>& GetEntries() const { return m_Entries; }
		size_t GetCurrentIndex() const { return m_Current; }

	private:
		void CheckForChanges(bool userInput, bool checkLevel, bool allowJoin);
		bool GoTo(size_t index);
		State Capture(bool withLevel);
		void Apply(const State& target);
		void ApplySelection(const SelectionState& target);
		void Push(State state, std::string label);
		static bool IsSameState(const State& a, const State& b);

		std::string Describe(const State& before, const State& after) const;
		static std::string DescribeLevel(const LevelState& before, const LevelState& after);
		std::string DescribeSelection() const;
		static bool DetectUserInput();

	private:
		std::vector<Entry>	m_Entries;
		size_t				m_Current = 0;
		int32				m_FramesSinceStep = 0;		// Frames (not busy) since the last step; follow-up changes join it.
		bool				m_PendingInput = false;		// Input while busy, counted when the interaction ends.
		float				m_TimeSinceWheel = 1.f;
		float				m_LevelCheckTimer = 0.f;
		uint64				m_SeenLevelGeneration = 0;
		uint64				m_SeenSelectionVersion = 0;
	};
}
