#pragma once

/*
	The profiler overlay: a MicroProfile-style ImGui UI drawn over the running viewport.

	PAUSE toggles the fullscreen overlay, Shift+PAUSE switches to the compact HUD (FPS, ms and a small frame graph).
	While the fullscreen overlay is open it owns all input (see Input::BeginExclusiveCapture) and it is drawn as a
	modal popup, so the Editor's and the game's ImGui windows get no input either.

	Keys inside the overlay: PAUSE close, Shift+PAUSE HUD, ESC close menu or overlay, Space freeze, Ctrl+R reset stats,
	Ctrl+F search timers, F frame the selection in the timeline. Mouse wheel zooms the timeline, dragging pans it.
*/

#include "Profiler/ProfilerCore.h"

#if RS_PROFILER_ENABLED

#include <functional>
#include <unordered_map>
#include <unordered_set>

struct ImDrawList;

namespace RS::Profiler
{
	// Settings that are saved in Config (Profiler/...).
	struct OverlaySettings
	{
		float opacity = 0.75f;			// Panel background alpha.
		float referenceMs = 1000.f / 60.f;
		bool showFps = false;			// Frame graph axis in FPS instead of ms.
		bool vividColors = false;
		int mode = 1;					// Overlay::Mode
		std::vector<std::string> pinnedTimers;		// "Group/Name" (GPU timers end with " [GPU]").
		std::vector<std::string> pinnedCounters;
		std::vector<std::string> disabledGroups;	// Hidden in the views.
		std::vector<std::string> threadOrder;		// Thread names, top to bottom.
		std::vector<std::string> hiddenThreads;
		std::unordered_map<std::string, float> thresholdsMs;	// Per timer "red above" values.
	};

	class Overlay
	{
	public:
		enum class Mode : int { Detailed = 0, Timers, Graphs, Counters, Count };
		enum class Visibility { Closed, Full, Hud };

		Visibility GetVisibility() const { return m_Visibility; }
		// The overlay must be drawn this frame (it is visible, or its popup must still be closed).
		bool NeedsDraw() const { return m_Visibility != Visibility::Closed || m_PopupOpen || !m_DeferredActions.empty(); }
		void SetVisibility(Visibility visibility);
		// PAUSE: Closed/Hud -> Full, Full -> Closed. Shift+PAUSE: -> Hud, Hud -> Closed.
		void OnToggleKey(bool shift);

		// Called inside an ImGuiRenderer::Draw callback.
		void Draw();

		OverlaySettings& GetSettings() { return m_Settings; }
		void OnFileLoaded();

	private:
		struct Selection
		{
			bool valid = false;
			uint64 firstFrame = 0;	// Frame indices (not ring positions).
			uint64 lastFrame = 0;
		};

		struct HoveredScope
		{
			bool valid = false;
			ScopeRecord scope;
			std::string where;		// Thread or queue name.
		};

		// Views
		void DrawHud();
		void DrawFull();
		void DrawMenuBar(const IProfilerDataSource& source);
		void DrawStatusLine(const IProfilerDataSource& source);
		void DrawFrameGraph(const IProfilerDataSource& source, float height);
		void DrawTimeline(const IProfilerDataSource& source);
		void DrawTimers(const IProfilerDataSource& source);
		void DrawGraphs(const IProfilerDataSource& source);
		void DrawCounters(const IProfilerDataSource& source);
		void DrawTimerTooltip(const IProfilerDataSource& source, TimerId timer, const ScopeRecord* pScope, const std::string& where);
		void DrawTimerContextMenu(const IProfilerDataSource& source, TimerId timer);
		void HandleKeys(const IProfilerDataSource& source);

		// Helpers
		const StatsDB& GetStatsForView(const IProfilerDataSource& source);
		void FrameSelection(const IProfilerDataSource& source);
		void SelectFrames(const IProfilerDataSource& source, uint64 first, uint64 last, bool frameView);
		std::vector<ThreadId> GetThreadOrder(const Meta& meta) const;
		bool IsGroupEnabled(const Meta& meta, TimerId timer) const;
		std::string GetTimerKey(const Meta& meta, TimerId timer) const;
		bool IsTimerPinned(const Meta& meta, TimerId timer) const;
		void TogglePinnedTimer(const Meta& meta, TimerId timer);
		double GetThresholdMs(const Meta& meta, TimerId timer) const;
		float Scale() const;

		Visibility m_Visibility = Visibility::Closed;
		OverlaySettings m_Settings;

		Selection m_Selection;
		TimerId m_HighlightTimer = InvalidTimerId;
		bool m_Follow = true;			// The timeline follows the newest frame.
		bool m_FollowCustomView = false;	// Zoomed or panned while following: keep this range relative to the newest frame.
		double m_FollowStartOffset = 0.0;	// View start relative to the newest frame's CPU begin, in ticks.
		double m_FollowRange = 0.0;		// View length in ticks.
		double m_ViewStart = 0.0;		// Timeline range in ticks.
		double m_ViewEnd = 0.0;
		bool m_Panning = false;
		float m_PanStartX = 0.f;
		double m_PanStartView = 0.0;
		std::unordered_set<std::string> m_CollapsedThreads;

		int m_HistoryScroll = 0;		// Frames hidden to the right of the frame graph.
		bool m_GraphDragging = false;
		uint64 m_GraphDragStart = 0;

		char m_Search[128] = {};
		bool m_FocusSearch = false;
		bool m_ShowOnlyActive = true;
		bool m_UseSelectionStats = false;
		std::unique_ptr<StatsDB> m_pSelectionStats;
		uint64 m_SelectionStatsKey[3] = {};

		bool m_GraphShowAvg = true;
		bool m_GraphShowEma = false;
		std::unordered_map<CounterId, uint64> m_CounterResetFrame;

		int m_CaptureFrames = 300;
		int m_SaveFrames = 0;
		char m_LoadPath[260] = {};
		float m_ThresholdEdit = 0.f;
		bool m_RequestClose = false;
		bool m_PopupOpen = false;
		int m_PopupsAboveLastFrame = 0;

		// Freeze, load and close replace the data source the overlay is drawing from. They run at the start of the next
		// Draw, before any source is fetched, so no reference to a destroyed source is used for the rest of the frame.
		std::vector<std::function<void()>> m_DeferredActions;
		void Defer(std::function<void()> action) { m_DeferredActions.push_back(std::move(action)); }
	};
}

#endif // RS_PROFILER_ENABLED
