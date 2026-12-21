#include "PreCompiled.h"
#include "Profiler/ProfilerOverlay.h"
#include "Core/Console.h"

#if RS_PROFILER_ENABLED

#include "Profiler/ProfilerDraw.h"
#include "Profiler/ProfilerTimers.h"
#include "Profiler/ProfilerCapture.h"
#include "Render/ImGuiRenderer.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <filesystem>
#include <cmath>
#include <cfloat>
#include <cctype>

namespace RS::Profiler
{
	namespace
	{
		constexpr const char* PopupName = "##RSProfiler";
		constexpr const char* TimerContextName = "##RSProfilerTimerContext";
		constexpr const char* ThreadContextName = "##RSProfilerThreadContext";

		TimerId s_ContextTimer = InvalidTimerId;
		std::string s_ContextThread;

		bool ContainsNoCase(const std::string& text, const char* pPattern)
		{
			if (!pPattern || !pPattern[0])
				return true;
			auto it = std::search(text.begin(), text.end(), pPattern, pPattern + strlen(pPattern),
				[](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
			return it != text.end();
		}

		bool Contains(const std::vector<std::string>& list, const std::string& value)
		{
			return std::find(list.begin(), list.end(), value) != list.end();
		}

		void Toggle(std::vector<std::string>& list, const std::string& value)
		{
			auto it = std::find(list.begin(), list.end(), value);
			if (it != list.end())
				list.erase(it);
			else
				list.push_back(value);
		}

		double ToMs(const Meta& meta, double ticks) { return meta.TicksToMs(ticks); }

		// Compares names with the digit runs as numbers: "Worker 2" < "Worker 10".
		bool NaturalLess(const std::string& a, const std::string& b)
		{
			size_t i = 0, j = 0;
			while (i < a.size() && j < b.size())
			{
				if (std::isdigit((unsigned char)a[i]) && std::isdigit((unsigned char)b[j]))
				{
					size_t ei = i, ej = j;
					while (ei < a.size() && std::isdigit((unsigned char)a[ei])) ++ei;
					while (ej < b.size() && std::isdigit((unsigned char)b[ej])) ++ej;
					const unsigned long long na = std::stoull(a.substr(i, std::min<size_t>(ei - i, 18)));
					const unsigned long long nb = std::stoull(b.substr(j, std::min<size_t>(ej - j, 18)));
					if (na != nb)
						return na < nb;
					i = ei;
					j = ej;
				}
				else
				{
					if (a[i] != b[j])
						return (unsigned char)a[i] < (unsigned char)b[j];
					++i;
					++j;
				}
			}
			return a.size() - i < b.size() - j;
		}

		// All threads (hidden included) in the user's order.
		std::vector<ThreadId> GetAllThreadsOrdered(const Meta& meta, const OverlaySettings& settings)
		{
			std::vector<ThreadId> order;
			std::vector<bool> used(meta.threads.size(), false);
			for (const std::string& name : settings.threadOrder)
				for (size_t t = 0; t < meta.threads.size(); ++t)
					if (!used[t] && meta.threads[t].name == name)
					{
						order.push_back((ThreadId)t);
						used[t] = true;
						break;
					}
			// The rest: Main first, then by name with numbers compared as numbers (Worker 2 before Worker 10).
			std::vector<ThreadId> rest;
			for (size_t t = 0; t < meta.threads.size(); ++t)
				if (!used[t])
					rest.push_back((ThreadId)t);
			std::stable_sort(rest.begin(), rest.end(), [&](ThreadId x, ThreadId y)
				{
					const std::string& a = meta.threads[x].name;
					const std::string& b = meta.threads[y].name;
					if ((a == "Main") != (b == "Main"))
						return a == "Main";
					return NaturalLess(a, b);
				});
			order.insert(order.end(), rest.begin(), rest.end());
			return order;
		}

		void MoveThread(const Meta& meta, OverlaySettings& settings, const std::string& name, int direction)
		{
			std::vector<ThreadId> order = GetAllThreadsOrdered(meta, settings);
			std::vector<std::string> names;
			for (ThreadId t : order)
				names.push_back(meta.threads[t].name);
			auto it = std::find(names.begin(), names.end(), name);
			if (it == names.end())
				return;
			const ptrdiff_t index = it - names.begin();
			const ptrdiff_t other = index + direction;
			if (other < 0 || other >= (ptrdiff_t)names.size())
				return;
			std::swap(names[index], names[other]);
			settings.threadOrder = names;
		}

		// Frame range [a, b] (source indices) of a selection. False if no frame of it is in the source.
		bool GetSourceRange(const IProfilerDataSource& source, uint64 firstFrame, uint64 lastFrame, size_t& a, size_t& b)
		{
			const size_t count = source.GetFrameCount();
			if (count == 0)
				return false;
			const uint64 oldest = source.GetFrame(0).frameIndex;
			const uint64 newest = source.GetFrame(count - 1).frameIndex;
			if (lastFrame < oldest || firstFrame > newest)
				return false;
			firstFrame = std::max(firstFrame, oldest);
			lastFrame = std::min(lastFrame, newest);
			a = source.FindFrameIndex(firstFrame);
			b = source.FindFrameIndex(lastFrame);
			if (a == SIZE_MAX)
				a = source.FindFrameAt(0);
			if (b == SIZE_MAX)
				b = count - 1;
			return a <= b;
		}

		CounterId FindCounter(const Meta& meta, const std::string& name)
		{
			for (size_t i = 0; i < meta.counters.size(); ++i)
				if (meta.counters[i].name == name)
					return (CounterId)i;
			return (CounterId)0xFFFF;
		}

		double NewestCounterValue(const IProfilerDataSource& source, CounterId counter)
		{
			for (size_t i = source.GetFrameCount(); i-- > 0;)
			{
				const double v = source.GetFrame(i).GetCounter(counter);
				if (!std::isnan(v))
					return v;
			}
			return std::nan("");
		}

		void CloseStalePopup(ImGuiID id)
		{
			ImGuiContext& g = *GImGui;
			for (int i = 0; i < g.OpenPopupStack.Size; ++i)
				if (g.OpenPopupStack[i].PopupId == id)
				{
					ImGui::ClosePopupToLevel(i, false);
					return;
				}
		}
	}

	// ====================================================== Visibility ======================================================
	void Overlay::SetVisibility(Visibility visibility)
	{
		if (m_Visibility == visibility)
			return;
		m_Visibility = visibility;
		m_RequestClose = false;
		m_Panning = false;
		m_GraphDragging = false;
	}

	void Overlay::OnToggleKey(bool shift)
	{
		if (shift)
			SetVisibility(m_Visibility == Visibility::Hud ? Visibility::Closed : Visibility::Hud);
		else
			SetVisibility(m_Visibility == Visibility::Full ? Visibility::Closed : Visibility::Full);
	}

	void Overlay::OnFileLoaded()
	{
		m_Selection = {};
		m_HighlightTimer = InvalidTimerId;
		m_Follow = true;
		m_FollowCustomView = false;
		m_HistoryScroll = 0;
		m_pSelectionStats.reset();
		m_UseSelectionStats = false;
		m_CounterResetFrame.clear();
	}

	float Overlay::Scale() const
	{
		const float scale = ImGuiRenderer::Get()->IsInitialized() ? ImGuiRenderer::Get()->GetGuiScale() : 1.f;
		return scale > 0.f ? scale : 1.f;
	}

	// ======================================================== Helpers ========================================================
	std::string Overlay::GetTimerKey(const Meta& meta, TimerId timer) const
	{
		if (timer >= meta.timers.size())
			return {};
		const TimerInfo& info = meta.timers[timer];
		return info.group + "/" + info.name + (info.type == TimerType::GPU ? " [GPU]" : "");
	}

	bool Overlay::IsGroupEnabled(const Meta& meta, TimerId timer) const
	{
		if (timer >= meta.timers.size())
			return false;
		return !Contains(m_Settings.disabledGroups, meta.timers[timer].group);
	}

	bool Overlay::IsTimerPinned(const Meta& meta, TimerId timer) const
	{
		return Contains(m_Settings.pinnedTimers, GetTimerKey(meta, timer));
	}

	void Overlay::TogglePinnedTimer(const Meta& meta, TimerId timer)
	{
		Toggle(m_Settings.pinnedTimers, GetTimerKey(meta, timer));
	}

	double Overlay::GetThresholdMs(const Meta& meta, TimerId timer) const
	{
		auto it = m_Settings.thresholdsMs.find(GetTimerKey(meta, timer));
		if (it != m_Settings.thresholdsMs.end() && it->second > 0.f)
			return it->second;
		if (timer == meta.frameCpuTimer || timer == meta.frameGpuTimer)
			return m_Settings.referenceMs;
		return -1.0;
	}

	std::vector<ThreadId> Overlay::GetThreadOrder(const Meta& meta) const
	{
		std::vector<ThreadId> order = GetAllThreadsOrdered(meta, m_Settings);
		std::erase_if(order, [&](ThreadId t) { return Contains(m_Settings.hiddenThreads, meta.threads[t].name); });
		return order;
	}

	const StatsDB& Overlay::GetStatsForView(const IProfilerDataSource& source)
	{
		size_t a = 0, b = 0;
		if (!m_UseSelectionStats || !m_Selection.valid || !GetSourceRange(source, m_Selection.firstFrame, m_Selection.lastFrame, a, b))
			return source.GetStats();

		uint64 gpuFrames = 0;
		for (size_t i = a; i <= b; ++i)
			gpuFrames += source.GetFrame(i).gpu.valid ? 1 : 0;
		const uint64 key[3] = { source.GetFrame(a).frameIndex, source.GetFrame(b).frameIndex,
			((uint64)(uintptr_t)&source) ^ (gpuFrames << 48) ^ ((uint64)source.GetMeta().timers.size() << 32) };
		if (!m_pSelectionStats || memcmp(key, m_SelectionStatsKey, sizeof(key)) != 0)
		{
			const Meta& meta = source.GetMeta();
			m_pSelectionStats = std::make_unique<StatsDB>();
			m_pSelectionStats->Configure((uint32)(b - a + 1), Core::GetEmaAlpha());
			for (size_t i = a; i <= b; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				m_pSelectionStats->AddFrame(TimerType::CPU, frame.samples, meta);
				if (frame.gpu.valid)
					m_pSelectionStats->AddFrame(TimerType::GPU, frame.samples, meta);
			}
			memcpy(m_SelectionStatsKey, key, sizeof(key));
		}
		return *m_pSelectionStats;
	}

	void Overlay::SelectFrames(const IProfilerDataSource& source, uint64 first, uint64 last, bool frameView)
	{
		if (first > last)
			std::swap(first, last);
		m_Selection = { true, first, last };
		if (frameView)
			FrameSelection(source);
	}

	void Overlay::FrameSelection(const IProfilerDataSource& source)
	{
		const size_t count = source.GetFrameCount();
		if (count == 0)
			return;
		size_t a = count - 1, b = count - 1;
		if (!m_Selection.valid || !GetSourceRange(source, m_Selection.firstFrame, m_Selection.lastFrame, a, b))
			m_Selection = { true, source.GetFrame(b).frameIndex, source.GetFrame(b).frameIndex };

		double start = (double)source.GetFrame(a).cpuBegin;
		double end = (double)source.GetFrame(b).cpuEnd;
		if (source.GetFrame(b).gpu.valid)
			end = std::max(end, (double)source.GetFrame(b).gpu.end);
		const double margin = (end - start) * 0.02;
		m_ViewStart = start - margin;
		m_ViewEnd = end + margin;
		m_Follow = false;
	}

	// ========================================================== Draw ==========================================================
	void Overlay::Draw()
	{
		RS_PROFILE_SCOPE_G("Profiler", "Overlay", 0x8C6BB1);

		if (!m_DeferredActions.empty())
		{
			std::vector<std::function<void()>> actions = std::move(m_DeferredActions);
			m_DeferredActions.clear();
			for (const std::function<void()>& action : actions)
				action();
		}

		if (m_Visibility != Visibility::Full && m_PopupOpen)
		{
			CloseStalePopup(ImGui::GetID(PopupName));
			m_PopupOpen = false;
		}

		if (m_Visibility == Visibility::Hud)
			DrawHud();
		else if (m_Visibility == Visibility::Full)
			DrawFull();
	}

	void Overlay::DrawHud()
	{
		const IProfilerDataSource& source = Core::GetLiveSource();
		const Meta& meta = source.GetMeta();
		const StatsDB& stats = source.GetStats();
		const float scale = Scale();

		const double cpuMs = ToMs(meta, stats.Get(meta.frameCpuTimer).avg);
		const double gpuMs = ToMs(meta, stats.Get(meta.frameGpuTimer).avg);
		const double fps = cpuMs > 0.0 ? 1000.0 / cpuMs : 0.0;
		const std::string text = Core::IsGpuEnabled()
			? std::format("{:.0f} FPS  CPU {:.2f} ms  GPU {:.2f} ms", fps, cpuMs, gpuMs)
			: std::format("{:.0f} FPS  CPU {:.2f} ms", fps, cpuMs);

		ImGuiViewport* pViewport = ImGui::GetMainViewport();
		ImDrawList* pDrawList = ImGui::GetForegroundDrawList(pViewport);
		const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
		const float pad = 6.f * scale;
		const float width = std::max(textSize.x, 220.f * scale) + pad * 2.f;
		const float graphHeight = 40.f * scale;
		const ImVec2 min(pViewport->Pos.x + pViewport->Size.x - width - 10.f * scale, pViewport->Pos.y + 10.f * scale);
		const ImVec2 max(min.x + width, min.y + textSize.y + graphHeight + pad * 3.f);
		pDrawList->AddRectFilled(min, max, IM_COL32(10, 10, 12, (int)(255 * m_Settings.opacity)), 4.f * scale);
		pDrawList->AddText(ImVec2(min.x + pad, min.y + pad), Draw::FrameTimeColor(cpuMs, m_Settings.referenceMs), text.c_str());

		const ImVec2 gMin(min.x + pad, min.y + textSize.y + pad * 2.f);
		const ImVec2 gMax(max.x - pad, max.y - pad);
		const float barWidth = 2.f * scale;
		const int bars = (int)((gMax.x - gMin.x) / barWidth);
		const size_t count = source.GetFrameCount();
		const double maxMs = m_Settings.referenceMs * 2.0;
		for (int i = 0; i < bars && (size_t)i < count; ++i)
		{
			const FrameRecord& frame = source.GetFrame(count - 1 - i);
			const double ms = ToMs(meta, frame.GetCpuTicks());
			const float h = (float)std::min(1.0, ms / maxMs) * (gMax.y - gMin.y);
			const float x = gMax.x - (i + 1) * barWidth;
			pDrawList->AddRectFilled(ImVec2(x, gMax.y - h), ImVec2(x + barWidth - 1.f, gMax.y), Draw::FrameTimeColor(ms, m_Settings.referenceMs, 0.9f));
		}
		const float refY = gMax.y - (float)(m_Settings.referenceMs / maxMs) * (gMax.y - gMin.y);
		pDrawList->AddLine(ImVec2(gMin.x, refY), ImVec2(gMax.x, refY), IM_COL32(255, 255, 255, 70));
	}

	void Overlay::DrawFull()
	{
		ImGuiViewport* pViewport = ImGui::GetMainViewport();
		ImGui::SetNextWindowPos(pViewport->Pos);
		ImGui::SetNextWindowSize(pViewport->Size);
		ImGui::SetNextWindowViewport(pViewport->ID);

		if (!ImGui::IsPopupOpen(PopupName))
			ImGui::OpenPopup(PopupName);

		ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0.05f, 0.05f, 0.06f, m_Settings.opacity));
		ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.f, 0.f, 0.f, 0.f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
			ImGuiWindowFlags_NoDocking;
		const bool open = ImGui::BeginPopupModal(PopupName, nullptr, flags);
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(3);
		m_PopupOpen = open;
		if (!open)
			return;

		const IProfilerDataSource& source = Core::GetViewSource();
		HandleKeys(source);
		DrawMenuBar(source);
		DrawStatusLine(source);
		DrawFrameGraph(source, 100.f * Scale());
		ImGui::Separator();

		switch ((Mode)m_Settings.mode)
		{
		case Mode::Detailed:	DrawTimeline(source); break;
		case Mode::Timers:		DrawTimers(source); break;
		case Mode::Graphs:		DrawGraphs(source); break;
		case Mode::Counters:	DrawCounters(source); break;
		default:				m_Settings.mode = (int)Mode::Timers; break;
		}

		// Context menus are opened by ID from child windows, so they are submitted here.
		if (ImGui::BeginPopupEx(ImHashStr(TimerContextName), ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings))
		{
			DrawTimerContextMenu(source, s_ContextTimer);
			ImGui::EndPopup();
		}
		if (ImGui::BeginPopupEx(ImHashStr(ThreadContextName), ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings))
		{
			const Meta& meta = source.GetMeta();
			ImGui::TextDisabled("%s", s_ContextThread.c_str());
			ImGui::Separator();
			if (ImGui::MenuItem("Move up"))
				MoveThread(meta, m_Settings, s_ContextThread, -1);
			if (ImGui::MenuItem("Move down"))
				MoveThread(meta, m_Settings, s_ContextThread, 1);
			if (ImGui::MenuItem("Hide"))
				Toggle(m_Settings.hiddenThreads, s_ContextThread);
			const bool collapsed = m_CollapsedThreads.contains(s_ContextThread);
			if (ImGui::MenuItem(collapsed ? "Expand" : "Collapse"))
			{
				if (collapsed)
					m_CollapsedThreads.erase(s_ContextThread);
				else
					m_CollapsedThreads.insert(s_ContextThread);
			}
			ImGui::EndPopup();
		}

		if (m_RequestClose)
		{
			ImGui::CloseCurrentPopup();
			m_PopupOpen = false;
			SetVisibility(Visibility::Closed);
		}
		else
		{
			// Windows outside the modal get no input, so the console is drawn inside it. Last, because a console command
			// can replace the data source (profiler.load).
			Console::Get()->Render();
		}
		ImGui::EndPopup();
	}

	void Overlay::HandleKeys(const IProfilerDataSource& source)
	{
		ImGuiContext& g = *GImGui;
		const ImGuiIO& io = ImGui::GetIO();
		const int ourLevel = g.BeginPopupStack.Size;	// Our modal is the innermost begun popup.
		const int popupsAbove = std::max(0, g.OpenPopupStack.Size - ourLevel);
		const bool popupsAboveLastFrame = m_PopupsAboveLastFrame > 0;
		m_PopupsAboveLastFrame = popupsAbove;

		const bool typing = io.WantTextInput || ImGui::IsAnyItemActive();
		const bool consoleOpen = Console::Get()->IsEnabled(); // It has the keyboard, also while its log is focused.
		if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !typing)
		{
			// ESC closes an open menu or popup first. It never reaches the application (the input is captured).
			if (popupsAbove > 0)
				ImGui::ClosePopupToLevel(ourLevel, true);
			else if (!popupsAboveLastFrame && !consoleOpen)
				m_RequestClose = true;
		}
		if (typing || consoleOpen)
			return;

		if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && !Core::IsViewingFile())
			Defer([] { SetFrozen(!IsFrozen()); });
		if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false))
		{
			ResetStats();
			m_pSelectionStats.reset();
			Core::SetStatusMessage("Statistics reset.");
		}
		if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
		{
			m_Settings.mode = (int)Mode::Timers;
			m_FocusSearch = true;
		}
		if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
		{
			FrameSelection(source);
			if ((Mode)m_Settings.mode != Mode::Detailed)
				m_Settings.mode = (int)Mode::Detailed;
		}
	}

	// ======================================================== Menu bar ========================================================
	void Overlay::DrawMenuBar(const IProfilerDataSource& source)
	{
		if (!ImGui::BeginMenuBar())
			return;

		const Meta& meta = source.GetMeta();
		ImGui::TextColored(ImVec4(0.55f, 0.75f, 1.f, 1.f), ICON_FA_MICROCHIP " RS Profiler");
		ImGui::Separator();

		static const char* s_ModeNames[] = { "Detailed", "Timers", "Graphs", "Counters" };
		for (int i = 0; i < (int)Mode::Count; ++i)
			if (ImGui::MenuItem(s_ModeNames[i], nullptr, m_Settings.mode == i))
				m_Settings.mode = i;
		ImGui::Separator();

		if (ImGui::BeginMenu("Groups"))
		{
			if (ImGui::MenuItem("Show all"))
				m_Settings.disabledGroups.clear();
			if (ImGui::MenuItem("Hide all"))
			{
				m_Settings.disabledGroups.clear();
				for (const GroupInfo& group : meta.groups)
					if (!Contains(m_Settings.disabledGroups, group.name))
						m_Settings.disabledGroups.push_back(group.name);
			}
			ImGui::Separator();
			std::vector<std::string> names;
			for (const GroupInfo& group : meta.groups)
				if (!Contains(names, group.name))
					names.push_back(group.name);
			std::sort(names.begin(), names.end());
			for (const std::string& name : names)
			{
				bool enabled = !Contains(m_Settings.disabledGroups, name);
				if (ImGui::Checkbox(name.c_str(), &enabled))
					Toggle(m_Settings.disabledGroups, name);
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Reference"))
		{
			struct Preset { const char* pName; float ms; };
			static const Preset s_Presets[] = { { "8.33 ms (120 FPS)", 1000.f / 120.f }, { "16.6 ms (60 FPS)", 1000.f / 60.f }, { "33.3 ms (30 FPS)", 1000.f / 30.f } };
			for (const Preset& preset : s_Presets)
				if (ImGui::MenuItem(preset.pName, nullptr, std::fabs(m_Settings.referenceMs - preset.ms) < 0.01f))
					m_Settings.referenceMs = preset.ms;
			ImGui::SetNextItemWidth(120.f * Scale());
			ImGui::DragFloat("Custom (ms)", &m_Settings.referenceMs, 0.05f, 0.1f, 1000.f, "%.2f");
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Options"))
		{
			const float w = 140.f * Scale();
			ImGui::SetNextItemWidth(w);
			ImGui::SliderFloat("Opacity", &m_Settings.opacity, 0.2f, 1.f, "%.2f");
			int window = (int)Core::GetStatsWindow();
			ImGui::SetNextItemWidth(w);
			if (ImGui::InputInt("Stats window (frames)", &window, 10, 60, ImGuiInputTextFlags_EnterReturnsTrue))
				SetStatsWindow((uint32)std::clamp(window, 1, 100000));
			float alpha = Core::GetEmaAlpha();
			ImGui::SetNextItemWidth(w);
			if (ImGui::SliderFloat("EMA alpha", &alpha, 0.001f, 1.f, "%.3f", ImGuiSliderFlags_Logarithmic))
				Core::SetEmaAlpha(alpha);
			int history = (int)Core::GetHistoryLength();
			ImGui::SetNextItemWidth(w);
			if (ImGui::InputInt("History (frames)", &history, 64, 512, ImGuiInputTextFlags_EnterReturnsTrue))
				Core::SetHistoryLength((uint32)std::clamp(history, 16, 1 << 20));
			ImGui::TextDisabled("History memory: %s / %s", Draw::FormatBytes((double)Core::GetHistoryMemory()).c_str(),
				Draw::FormatBytes((double)Core::GetDesc().memoryBudget).c_str());
			ImGui::Separator();
			ImGui::Checkbox("Vivid colors", &m_Settings.vividColors);
			ImGui::Checkbox("Frame graph in FPS", &m_Settings.showFps);
			ImGui::Separator();
			if (ImGui::BeginMenu("Threads"))
			{
				for (ThreadId t : GetAllThreadsOrdered(meta, m_Settings))
				{
					const std::string& name = meta.threads[t].name;
					ImGui::PushID(name.c_str());
					bool visible = !Contains(m_Settings.hiddenThreads, name);
					if (ImGui::Checkbox("##visible", &visible))
						Toggle(m_Settings.hiddenThreads, name);
					ImGui::SameLine();
					if (ImGui::ArrowButton("##up", ImGuiDir_Up))
						MoveThread(meta, m_Settings, name, -1);
					ImGui::SameLine();
					if (ImGui::ArrowButton("##down", ImGuiDir_Down))
						MoveThread(meta, m_Settings, name, 1);
					ImGui::SameLine();
					ImGui::TextUnformatted(name.c_str());
					ImGui::PopID();
				}
				if (ImGui::MenuItem("Reset order"))
				{
					m_Settings.threadOrder.clear();
					m_Settings.hiddenThreads.clear();
				}
				ImGui::EndMenu();
			}
			ImGui::EndMenu();
		}

		if (ImGui::BeginMenu("Capture"))
		{
			const float w = 90.f * Scale();
			if (IsRecording())
			{
				if (ImGui::MenuItem(ICON_FA_STOP " Stop recording"))
					StopRecording();
			}
			else
			{
				if (ImGui::MenuItem(ICON_FA_CIRCLE " Record until stopped"))
					StartRecording(0);
				ImGui::SetNextItemWidth(w);
				ImGui::InputInt("##captureFrames", &m_CaptureFrames, 0);
				m_CaptureFrames = std::clamp(m_CaptureFrames, 1, 1000000);
				ImGui::SameLine();
				if (ImGui::Button("Capture next N frames"))
				{
					StartRecording((uint32)m_CaptureFrames);
					ImGui::CloseCurrentPopup();
				}
			}
			ImGui::Separator();
			ImGui::SetNextItemWidth(w);
			ImGui::InputInt("##saveFrames", &m_SaveFrames, 0);
			m_SaveFrames = std::max(0, m_SaveFrames);
			ImGui::SameLine();
			if (ImGui::Button(m_SaveFrames == 0 ? ICON_FA_FLOPPY_DISK " Save all history" : ICON_FA_FLOPPY_DISK " Save last N frames"))
			{
				SaveLastFrames((uint32)m_SaveFrames);
				ImGui::CloseCurrentPopup();
			}
			if (ImGui::MenuItem("Export Chrome trace (selection or all)"))
			{
				size_t a = 0, b = source.GetFrameCount() > 0 ? source.GetFrameCount() - 1 : 0;
				if (m_Selection.valid)
					GetSourceRange(source, m_Selection.firstFrame, m_Selection.lastFrame, a, b);
				if (source.GetFrameCount() > 0)
					Core::ExportChromeTrace(a, b - a + 1);
			}
			ImGui::Separator();
			if (ImGui::BeginMenu(ICON_FA_FOLDER_OPEN " Load..."))
			{
				ImGui::SetNextItemWidth(320.f * Scale());
				const bool enter = ImGui::InputTextWithHint("##loadPath", "Path to a .rsprof file", m_LoadPath, sizeof(m_LoadPath), ImGuiInputTextFlags_EnterReturnsTrue);
				ImGui::SameLine();
				if ((ImGui::Button("Load") || enter) && m_LoadPath[0])
					Defer([path = std::string(m_LoadPath)] { LoadCapture(path); });
				ImGui::Separator();
				ImGui::TextDisabled("%s", Capture::GetCaptureDirectory().c_str());
				std::error_code ec;
				std::vector<std::filesystem::directory_entry> files;
				for (const auto& entry : std::filesystem::directory_iterator(Capture::GetCaptureDirectory(), ec))
					if (entry.is_regular_file(ec) && entry.path().extension() == Capture::FileExtension)
						files.push_back(entry);
				std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.path().filename() > b.path().filename(); });
				if (files.empty())
					ImGui::TextDisabled("No captures yet.");
				for (size_t i = 0; i < files.size() && i < 30; ++i)
					if (ImGui::MenuItem(files[i].path().filename().string().c_str()))
						Defer([path = files[i].path().string()] { LoadCapture(path); });
				ImGui::EndMenu();
			}
			if (Core::IsViewingFile() && ImGui::MenuItem("Close file (back to live)"))
				Defer([this] { Core::CloseFile(); OnFileLoaded(); });
			ImGui::EndMenu();
		}

		if (ImGui::MenuItem("Reset", "Ctrl+R"))
		{
			ResetStats();
			m_pSelectionStats.reset();
		}
		if (!Core::IsViewingFile())
		{
			bool frozen = IsFrozen();
			if (ImGui::MenuItem(ICON_FA_SNOWFLAKE " Freeze", "Space", &frozen))
				Defer([frozen] { SetFrozen(frozen); });
		}

		// Close button at the right edge.
		const float closeWidth = ImGui::CalcTextSize(ICON_FA_XMARK).x + ImGui::GetStyle().FramePadding.x * 4.f;
		ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - closeWidth);
		if (ImGui::MenuItem(ICON_FA_XMARK))
			m_RequestClose = true;
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("Close (PAUSE or ESC)");
		ImGui::EndMenuBar();
	}

	void Overlay::DrawStatusLine(const IProfilerDataSource& source)
	{
		const Meta& meta = source.GetMeta();
		const StatsDB& stats = source.GetStats();

		if (Core::IsViewingFile())
		{
			ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.f, 1.f), ICON_FA_FOLDER_OPEN " Viewing %s", source.GetName().c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Close file"))
				Defer([this] { Core::CloseFile(); OnFileLoaded(); });
			ImGui::SameLine();
		}
		else if (IsFrozen())
		{
			ImGui::TextColored(ImVec4(0.5f, 0.85f, 1.f, 1.f), ICON_FA_SNOWFLAKE " FROZEN");
			ImGui::SameLine();
		}

		const double cpuMs = ToMs(meta, stats.Get(meta.frameCpuTimer).avg);
		const double gpuMs = ToMs(meta, stats.Get(meta.frameGpuTimer).avg);
		ImGui::Text("Frames %zu | CPU %s", source.GetFrameCount(), Draw::FormatMs(cpuMs).c_str());
		if (Core::IsGpuEnabled() || stats.GetFrameCount(TimerType::GPU) > 0)
		{
			ImGui::SameLine(0.f, 0.f);
			ImGui::Text(" | GPU %s", Draw::FormatMs(gpuMs).c_str());
		}
		ImGui::SameLine(0.f, 0.f);
		ImGui::Text(" | %.1f FPS (avg %u frames)", cpuMs > 0.0 ? 1000.0 / cpuMs : 0.0, Core::GetStatsWindow());

		if (m_Selection.valid)
		{
			ImGui::SameLine();
			if (m_Selection.firstFrame == m_Selection.lastFrame)
				ImGui::TextColored(ImVec4(1.f, 0.85f, 0.4f, 1.f), "Selected #%llu", m_Selection.firstFrame);
			else
				ImGui::TextColored(ImVec4(1.f, 0.85f, 0.4f, 1.f), "Selected #%llu-#%llu (%llu frames)", m_Selection.firstFrame, m_Selection.lastFrame,
					m_Selection.lastFrame - m_Selection.firstFrame + 1);
		}

		if (IsRecording())
		{
			ImGui::SameLine();
			const uint32 left = Core::GetRecordingFramesLeft();
			ImGui::TextColored(ImVec4(1.f, 0.3f, 0.3f, 1.f), ICON_FA_CIRCLE " REC %u frames, %s%s", Core::GetRecordingFrames(),
				Draw::FormatBytes((double)Core::GetRecordingBytes()).c_str(), left > 0 ? std::format(", {} left", left).c_str() : "");
		}
		if (const uint32 dropped = Core::GetDroppedEvents(); dropped > 0)
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.f, 0.4f, 0.3f, 1.f), "%u events dropped (raise threadLogCapacity)", dropped);
		}
		if (const uint32 overflow = Core::GetGpuOverflow(); overflow > 0)
		{
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(1.f, 0.4f, 0.3f, 1.f), "%u GPU scopes without timestamps (raise gpuQueryCapacity)", overflow);
		}
		if (const std::string& message = Core::GetStatusMessage(); !message.empty())
		{
			ImGui::SameLine();
			ImGui::TextDisabled("%s", message.c_str());
		}
	}

	// ====================================================== Frame graph ======================================================
	void Overlay::DrawFrameGraph(const IProfilerDataSource& source, float height)
	{
		const Meta& meta = source.GetMeta();
		const size_t count = source.GetFrameCount();
		const float scale = Scale();
		const float barWidth = std::max(3.f, 4.f * scale);
		const float axisWidth = 64.f * scale;

		const ImVec2 cursor = ImGui::GetCursorScreenPos();
		const float totalWidth = ImGui::GetContentRegionAvail().x;
		const ImVec2 min(cursor.x, cursor.y);
		const ImVec2 max(cursor.x + totalWidth - axisWidth, cursor.y + height);
		ImGui::InvisibleButton("##FrameGraph", ImVec2(totalWidth, height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
		const bool hovered = ImGui::IsItemHovered();

		ImDrawList* pDrawList = ImGui::GetWindowDrawList();
		pDrawList->AddRectFilled(min, ImVec2(max.x + axisWidth, max.y), IM_COL32(0, 0, 0, 90));

		const int visible = std::max(1, (int)((max.x - min.x) / barWidth));
		const int maxScroll = std::max(0, (int)count - visible);
		if (hovered && ImGui::GetIO().MouseWheel != 0.f)
			m_HistoryScroll += (int)(ImGui::GetIO().MouseWheel * 10.f);
		m_HistoryScroll = std::clamp(m_HistoryScroll, 0, maxScroll);
		if (count == 0)
		{
			pDrawList->AddText(ImVec2(min.x + 8.f, min.y + 8.f), IM_COL32(200, 200, 200, 255), "No frames yet.");
			return;
		}

		const int newest = (int)count - 1 - m_HistoryScroll;
		const int oldest = std::max(0, newest - visible + 1);

		// Scale: at least 1.5x the reference, at most 4x, so one spike does not flatten the graph.
		double maxVisibleMs = 0.0;
		for (int i = oldest; i <= newest; ++i)
		{
			const FrameRecord& frame = source.GetFrame(i);
			maxVisibleMs = std::max({ maxVisibleMs, ToMs(meta, frame.GetCpuTicks()), ToMs(meta, frame.GetGpuTicks()) });
		}
		const double reference = m_Settings.referenceMs;
		const double yMax = std::max(reference * 1.5, std::min(maxVisibleMs * 1.1, reference * 4.0));
		auto yOf = [&](double ms) { return max.y - (float)(std::min(ms, yMax) / yMax) * (max.y - min.y); };
		auto xOf = [&](int i) { return max.x - (float)(newest - i + 1) * barWidth; };
		auto indexAt = [&](float x) { return std::clamp(newest - (int)((max.x - x) / barWidth), oldest, newest); };

		// Selection background.
		if (m_Selection.valid)
		{
			for (int i = oldest; i <= newest; ++i)
			{
				const uint64 index = source.GetFrame(i).frameIndex;
				if (index >= m_Selection.firstFrame && index <= m_Selection.lastFrame)
					pDrawList->AddRectFilled(ImVec2(xOf(i), min.y), ImVec2(xOf(i) + barWidth, max.y), IM_COL32(255, 220, 100, 45));
			}
		}

		const bool hasGpu = Core::IsGpuEnabled() || source.GetStats().GetFrameCount(TimerType::GPU) > 0;
		for (int i = oldest; i <= newest; ++i)
		{
			const FrameRecord& frame = source.GetFrame(i);
			const float x = xOf(i);
			const double cpuMs = ToMs(meta, frame.GetCpuTicks());
			if (hasGpu)
			{
				const float half = std::floor(barWidth * 0.5f);
				pDrawList->AddRectFilled(ImVec2(x, yOf(cpuMs)), ImVec2(x + half, max.y), Draw::FrameTimeColor(cpuMs, reference, 0.95f));
				if (frame.gpu.valid)
				{
					const double gpuMs = ToMs(meta, frame.GetGpuTicks());
					pDrawList->AddRectFilled(ImVec2(x + half, yOf(gpuMs)), ImVec2(x + barWidth - 1.f, max.y), Draw::FrameTimeColor(gpuMs, reference, 0.55f));
				}
			}
			else
				pDrawList->AddRectFilled(ImVec2(x, yOf(cpuMs)), ImVec2(x + barWidth - 1.f, max.y), Draw::FrameTimeColor(cpuMs, reference, 0.95f));
		}

		// Reference lines and the axis.
		auto label = [&](double ms) { return m_Settings.showFps ? std::format("{:.0f} FPS", 1000.0 / ms) : std::format("{:.1f} ms", ms); };
		for (double ms : { reference, reference * 2.0 })
		{
			if (ms > yMax)
				continue;
			const float y = yOf(ms);
			pDrawList->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), ms == reference ? IM_COL32(120, 220, 120, 140) : IM_COL32(230, 90, 70, 120));
			pDrawList->AddText(ImVec2(max.x + 4.f, y - ImGui::GetFontSize() * 0.5f), IM_COL32(200, 200, 200, 255), label(ms).c_str());
		}
		pDrawList->AddText(ImVec2(max.x + 4.f, min.y), IM_COL32(150, 150, 150, 255), label(yMax).c_str());
		if (hasGpu)
			pDrawList->AddText(ImVec2(max.x + 4.f, max.y - ImGui::GetFontSize()), IM_COL32(150, 150, 150, 255), "CPU|GPU");

		// Interaction: hover tooltip, click/drag selection, right click clears it.
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		if (hovered && mouse.x < max.x)
		{
			const int i = indexAt(mouse.x);
			const FrameRecord& frame = source.GetFrame(i);
			pDrawList->AddRect(ImVec2(xOf(i), min.y), ImVec2(xOf(i) + barWidth, max.y), IM_COL32(255, 255, 255, 120));
			ImGui::BeginTooltip();
			const double cpuMs = ToMs(meta, frame.GetCpuTicks());
			ImGui::Text("Frame #%llu", frame.frameIndex);
			ImGui::Text("CPU %s (%.1f FPS)", Draw::FormatMs(cpuMs).c_str(), cpuMs > 0.0 ? 1000.0 / cpuMs : 0.0);
			if (frame.gpu.valid)
				ImGui::Text("GPU %s", Draw::FormatMs(ToMs(meta, frame.GetGpuTicks())).c_str());
			else if (frame.gpuPending)
				ImGui::TextDisabled("GPU pending");
			ImGui::TextDisabled("Click: select  Drag: select range  Right click: clear  Wheel: scroll");
			ImGui::EndTooltip();

			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				m_GraphDragging = true;
				m_GraphDragStart = frame.frameIndex;
			}
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
			{
				m_Selection = {};
				m_Follow = true;
				m_FollowCustomView = false;
			}
		}
		if (m_GraphDragging)
		{
			const uint64 current = source.GetFrame(indexAt(mouse.x)).frameIndex;
			m_Selection = { true, std::min(m_GraphDragStart, current), std::max(m_GraphDragStart, current) };
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				m_GraphDragging = false;
				SelectFrames(source, m_Selection.firstFrame, m_Selection.lastFrame, true);
			}
		}
	}

	// ======================================================= Timeline =======================================================
	void Overlay::DrawTimeline(const IProfilerDataSource& source)
	{
		const Meta& meta = source.GetMeta();
		const size_t frameCount = source.GetFrameCount();
		if (frameCount == 0)
		{
			ImGui::TextDisabled("No frames yet.");
			return;
		}
		const float scale = Scale();
		const ImGuiIO& io = ImGui::GetIO();

		// A view pinned to absolute times shows nothing once its frames leave the history: follow the newest frame again.
		if (!m_Follow && m_ViewEnd > m_ViewStart && m_ViewEnd < (double)source.GetFrame(0).cpuBegin)
		{
			m_Follow = true;
			m_FollowCustomView = false;
			m_Selection = {};
			Core::SetStatusMessage("The viewed frames left the history. Following the newest frame again.");
		}

		// The newest frame with its GPU results, so the GPU rows are not empty. Zoom and pan keep following it.
		double followAnchor = 0.0;
		if (m_Follow || m_ViewEnd <= m_ViewStart)
		{
			size_t index = frameCount - 1;
			while (index > 0 && source.GetFrame(index).gpuPending && frameCount - index < 8)
				--index;
			const FrameRecord& frame = source.GetFrame(index);
			double start = (double)frame.cpuBegin;
			double end = (double)frame.cpuEnd;
			if (frame.gpu.valid)
				end = std::max(end, (double)frame.gpu.end);
			followAnchor = start;
			if (m_Follow && m_FollowCustomView && m_FollowRange > 0.0)
			{
				m_ViewStart = followAnchor + m_FollowStartOffset;
				m_ViewEnd = m_ViewStart + m_FollowRange;
			}
			else
			{
				const double margin = (end - start) * 0.02;
				m_ViewStart = start - margin;
				m_ViewEnd = end + margin;
			}
		}
		// Called after zoom or pan: while following, remember the range relative to the newest frame.
		auto storeFollowView = [&]()
		{
			if (!m_Follow)
				return;
			m_FollowCustomView = true;
			m_FollowStartOffset = m_ViewStart - followAnchor;
			m_FollowRange = m_ViewEnd - m_ViewStart;
		};

		// Toolbar.
		if (ImGui::Checkbox("Follow", &m_Follow) && m_Follow)
			m_Selection = {};
		ImGui::SameLine();
		if (!m_Follow)
		{
			ImGui::TextColored(ImVec4(1.f, 0.75f, 0.3f, 1.f), ICON_FA_PAUSE " Not following: showing older frames");
			ImGui::SameLine();
			if (ImGui::SmallButton("Follow newest"))
			{
				m_Follow = true;
				m_Selection = {};
			}
			ImGui::SameLine();
		}
		if (ImGui::SmallButton("Fit frame"))
		{
			m_FollowCustomView = false;
			if (!m_Follow)
				FrameSelection(source);
		}
		ImGui::SameLine();
		ImGui::TextDisabled("View %s", Draw::FormatMs(ToMs(meta, m_ViewEnd - m_ViewStart)).c_str());
		if (m_HighlightTimer != InvalidTimerId && m_HighlightTimer < meta.timers.size())
		{
			ImGui::SameLine();
			ImGui::Text("Highlight: %s", meta.timers[m_HighlightTimer].name.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Clear"))
				m_HighlightTimer = InvalidTimerId;
		}
		ImGui::SameLine();
		ImGui::TextDisabled("  Wheel: zoom  Drag: pan  Shift+Wheel: scroll  Double click: zoom to scope  F: frame selection");

		// Visible frames. GPU work of a frame can run a few frames later, so a few frames around the view are scanned.
		const size_t firstVisible = source.FindFrameAt((uint64)std::max(0.0, m_ViewStart));
		const size_t lastVisible = source.FindFrameAt((uint64)std::max(0.0, m_ViewEnd));
		const size_t scanFirst = firstVisible >= 3 ? firstVisible - 3 : 0;
		const size_t scanLast = std::min(frameCount - 1, lastVisible + 3);

		// Ruler.
		const float rulerHeight = ImGui::GetFontSize() + 6.f * scale;
		const ImVec2 rulerMin = ImGui::GetCursorScreenPos();
		const float width = std::max(1.f, ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize);
		const ImVec2 rulerMax(rulerMin.x + width, rulerMin.y + rulerHeight);
		ImGui::Dummy(ImVec2(width, rulerHeight));
		const double pxPerTick = width / std::max(1.0, m_ViewEnd - m_ViewStart);
		auto xOf = [&](double ticks, float originX) { return originX + (float)((ticks - m_ViewStart) * pxPerTick); };
		{
			ImDrawList* pDrawList = ImGui::GetWindowDrawList();
			pDrawList->AddRectFilled(rulerMin, rulerMax, IM_COL32(0, 0, 0, 110));
			const double base = (double)source.GetFrame(firstVisible).cpuBegin;
			const double viewMs = ToMs(meta, m_ViewEnd - m_ViewStart);
			const double stepMs = Draw::NiceStep(viewMs, std::max(2.0, width / (110.0 * scale)));
			const double stepTicks = stepMs * (double)meta.ticksPerSecond / 1000.0;
			if (stepTicks > 0.0)
			{
				const double firstTick = base + std::ceil((m_ViewStart - base) / stepTicks) * stepTicks;
				for (double t = firstTick; t <= m_ViewEnd; t += stepTicks)
				{
					const float x = xOf(t, rulerMin.x);
					pDrawList->AddLine(ImVec2(x, rulerMax.y - 5.f * scale), ImVec2(x, rulerMax.y), IM_COL32(180, 180, 180, 200));
					const std::string text = Draw::FormatMs(ToMs(meta, t - base));
					pDrawList->AddText(ImVec2(x + 2.f, rulerMin.y + 2.f), IM_COL32(170, 170, 170, 255), text.c_str());
				}
			}
		}

		// Tracks.
		ImGui::BeginChild("##TimelineTracks", ImVec2(0.f, 0.f), false, ImGuiWindowFlags_NoScrollWithMouse);
		ImDrawList* pDrawList = ImGui::GetWindowDrawList();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 clipMin = ImGui::GetWindowPos();
		const ImVec2 clipMax(clipMin.x + ImGui::GetWindowWidth(), clipMin.y + ImGui::GetWindowHeight());
		const ImVec2 mouse = io.MousePos;
		const bool windowHovered = ImGui::IsWindowHovered();

		// Frame lines and the selection.
		if (m_Selection.valid)
		{
			size_t a = 0, b = 0;
			if (GetSourceRange(source, m_Selection.firstFrame, m_Selection.lastFrame, a, b))
			{
				const float x0 = std::max(clipMin.x, xOf((double)source.GetFrame(a).cpuBegin, origin.x));
				const float x1 = std::min(clipMax.x, xOf((double)source.GetFrame(b).cpuEnd, origin.x));
				if (x1 > x0)
					pDrawList->AddRectFilled(ImVec2(x0, clipMin.y), ImVec2(x1, clipMax.y), IM_COL32(255, 220, 100, 18));
			}
		}
		for (size_t i = scanFirst; i <= scanLast; ++i)
		{
			const FrameRecord& frame = source.GetFrame(i);
			const float x = xOf((double)frame.cpuBegin, origin.x);
			if (x < clipMin.x || x > clipMax.x)
				continue;
			pDrawList->AddLine(ImVec2(x, clipMin.y), ImVec2(x, clipMax.y), IM_COL32(255, 255, 255, 40));
			const std::string text = std::format("#{}", frame.frameIndex);
			pDrawList->AddText(ImVec2(x + 3.f, clipMin.y + 1.f), IM_COL32(255, 255, 255, 90), text.c_str());
		}

		const float rowHeight = ImGui::GetFontSize() + 4.f * scale;
		const float headerHeight = ImGui::GetFontSize() + 4.f * scale;
		float y = origin.y + ImGui::GetFontSize() + 2.f * scale;	// Room for the frame labels.

		HoveredScope hoveredScope;
		std::string hoveredHeader;
		std::string label;

		auto drawTrack = [&](const std::string& name, auto&& getScopes)
		{
			// Pass 1: the depth of the visible scopes.
			int maxDepth = -1;
			for (size_t i = scanFirst; i <= scanLast; ++i)
			{
				const std::vector<ScopeRecord>* pScopes = getScopes(source.GetFrame(i));
				if (!pScopes)
					continue;
				for (const ScopeRecord& scope : *pScopes)
					if ((double)scope.end >= m_ViewStart && (double)scope.start <= m_ViewEnd)
						maxDepth = std::max(maxDepth, (int)scope.depth);
			}

			// Header.
			const bool collapsed = m_CollapsedThreads.contains(name);
			const ImVec2 hMin(origin.x, y);
			const ImVec2 hMax(origin.x + width, y + headerHeight);
			pDrawList->AddRectFilled(hMin, hMax, IM_COL32(40, 45, 55, 150));
			const std::string headerText = std::format("{} {}", collapsed ? ">" : "v", name);
			pDrawList->AddText(ImVec2(hMin.x + 4.f * scale, hMin.y + 2.f * scale), IM_COL32(220, 220, 230, 255), headerText.c_str());
			if (windowHovered && mouse.y >= hMin.y && mouse.y < hMax.y)
				hoveredHeader = name;
			y += headerHeight;
			if (collapsed || maxDepth < 0)
			{
				y += 2.f * scale;
				return;
			}

			// Pass 2: the scopes. Scopes narrower than a pixel are merged into one pixel per row.
			std::vector<float> lastPixel((size_t)maxDepth + 1, -FLT_MAX);
			for (size_t i = scanFirst; i <= scanLast; ++i)
			{
				const std::vector<ScopeRecord>* pScopes = getScopes(source.GetFrame(i));
				if (!pScopes)
					continue;
				for (const ScopeRecord& scope : *pScopes)
				{
					if ((double)scope.end < m_ViewStart || (double)scope.start > m_ViewEnd || !IsGroupEnabled(meta, scope.timer))
						continue;
					const float rowY = y + scope.depth * rowHeight;
					if (rowY > clipMax.y || rowY + rowHeight < clipMin.y)
						continue;
					float x0 = xOf((double)scope.start, origin.x);
					float x1 = xOf((double)scope.end, origin.x);
					const TimerInfo& info = meta.timers[scope.timer];
					const bool dimmed = m_HighlightTimer != InvalidTimerId && m_HighlightTimer != scope.timer;
					const ImU32 color = Draw::ToImColor(info.color, dimmed ? 0.3f : 1.f, !m_Settings.vividColors);
					if (x1 - x0 < 1.f)
					{
						const float pixel = std::floor(x0);
						if (pixel <= lastPixel[scope.depth])
							continue;
						lastPixel[scope.depth] = pixel;
						x0 = pixel;
						x1 = pixel + 1.f;
						pDrawList->AddRectFilled(ImVec2(x0, rowY), ImVec2(x1, rowY + rowHeight - 1.f), color);
					}
					else
					{
						lastPixel[scope.depth] = std::floor(x1);
						const float cx0 = std::max(x0, clipMin.x);
						const float cx1 = std::min(x1, clipMax.x);
						if (cx1 <= cx0)
							continue;
						const char* pLabel = nullptr;
						if (cx1 - cx0 > 20.f * scale)
						{
							label = std::format("{} {}", info.name, Draw::FormatMs(ToMs(meta, (double)(scope.end - scope.start))));
							pLabel = label.c_str();
						}
						Draw::Bar(pDrawList, ImVec2(cx0, rowY), ImVec2(cx1, rowY + rowHeight - 1.f), color, pLabel,
							dimmed ? IM_COL32(200, 200, 200, 120) : Draw::TextColorFor(info.color));
						if (m_HighlightTimer == scope.timer)
							pDrawList->AddRect(ImVec2(cx0, rowY), ImVec2(cx1, rowY + rowHeight - 1.f), IM_COL32(255, 255, 255, 230));
					}
					if (windowHovered && mouse.x >= x0 && mouse.x < std::max(x1, x0 + 1.f) && mouse.y >= rowY && mouse.y < rowY + rowHeight)
						hoveredScope = { true, scope, name };
				}
			}
			y += (maxDepth + 1) * rowHeight + 4.f * scale;
		};

		for (ThreadId thread : GetThreadOrder(meta))
		{
			drawTrack(meta.threads[thread].name, [thread](const FrameRecord& frame) -> const std::vector<ScopeRecord>*
				{
					for (const ThreadFrameData& data : frame.threads)
						if (data.thread == thread)
							return &data.scopes;
					return nullptr;
				});
		}
		for (uint32 q = 0; q < GpuQueueCount; ++q)
		{
			bool any = false;
			for (size_t i = scanFirst; i <= scanLast && !any; ++i)
				any = !source.GetFrame(i).gpu.queues[q].empty();
			if (!any)
				continue;
			drawTrack(std::format("GPU {}", ToString((GpuQueue)q)), [q](const FrameRecord& frame) -> const std::vector<ScopeRecord>*
				{
					return frame.gpu.valid ? &frame.gpu.queues[q] : nullptr;
				});
		}
		ImGui::SetCursorScreenPos(origin);
		ImGui::Dummy(ImVec2(width, std::max(1.f, y - origin.y)));

		// Interaction.
		if (windowHovered && io.MouseWheel != 0.f)
		{
			if (io.KeyShift)
				ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseWheel * rowHeight * 3.f);
			else
			{
				const double mouseTicks = m_ViewStart + (mouse.x - origin.x) / pxPerTick;
				const double factor = std::pow(0.8, (double)io.MouseWheel);
				const double minRange = (double)meta.ticksPerSecond * 1e-6;	// 1 us.
				const double range = std::max(minRange, (m_ViewEnd - m_ViewStart) * factor);
				const double t = (mouseTicks - m_ViewStart) / std::max(1.0, m_ViewEnd - m_ViewStart);
				m_ViewStart = mouseTicks - t * range;
				m_ViewEnd = m_ViewStart + range;
				storeFollowView();
			}
		}
		if (windowHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle)))
		{
			m_Panning = true;
			m_PanStartX = mouse.x;
			m_PanStartView = m_ViewStart;
		}
		if (m_Panning)
		{
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle))
			{
				const float dx = mouse.x - m_PanStartX;
				if (std::fabs(dx) > 3.f)
				{
					const double range = m_ViewEnd - m_ViewStart;
					m_ViewStart = m_PanStartView - dx / pxPerTick;
					m_ViewEnd = m_ViewStart + range;
					storeFollowView();
				}
			}
			else
				m_Panning = false;
		}

		const bool isClick = io.MouseDragMaxDistanceSqr[0] < 9.f;
		if (windowHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && isClick)
		{
			if (!hoveredHeader.empty())
			{
				if (m_CollapsedThreads.contains(hoveredHeader))
					m_CollapsedThreads.erase(hoveredHeader);
				else
					m_CollapsedThreads.insert(hoveredHeader);
			}
			else if (hoveredScope.valid)
				m_HighlightTimer = m_HighlightTimer == hoveredScope.scope.timer ? InvalidTimerId : hoveredScope.scope.timer;
			else
				m_HighlightTimer = InvalidTimerId;
		}
		if (hoveredScope.valid && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			const double length = (double)(hoveredScope.scope.end - hoveredScope.scope.start);
			const double margin = std::max(length * 0.05, (double)meta.ticksPerSecond * 1e-6);
			m_ViewStart = (double)hoveredScope.scope.start - margin;
			m_ViewEnd = (double)hoveredScope.scope.end + margin;
			m_Follow = false;
		}
		if (windowHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
		{
			if (!hoveredHeader.empty())
			{
				s_ContextThread = hoveredHeader;
				ImGui::OpenPopup(ImHashStr(ThreadContextName));
			}
			else if (hoveredScope.valid)
			{
				s_ContextTimer = hoveredScope.scope.timer;
				ImGui::OpenPopup(ImHashStr(TimerContextName));
			}
		}
		if (hoveredScope.valid && (!m_Panning || isClick))
			DrawTimerTooltip(source, hoveredScope.scope.timer, &hoveredScope.scope, hoveredScope.where);

		ImGui::EndChild();
	}

	void Overlay::DrawTimerTooltip(const IProfilerDataSource& source, TimerId timer, const ScopeRecord* pScope, const std::string& where)
	{
		const Meta& meta = source.GetMeta();
		if (timer >= meta.timers.size())
			return;
		const TimerInfo& info = meta.timers[timer];
		const TimerStatsView stats = GetStatsForView(source).Get(timer);
		auto ms = [&](double ticks) { return Draw::FormatMs(ToMs(meta, ticks)); };

		ImGui::BeginTooltip();
		ImGui::ColorButton("##color", ImGui::ColorConvertU32ToFloat4(Draw::ToImColor(info.color, 1.f, false)), ImGuiColorEditFlags_NoTooltip, ImVec2(ImGui::GetFontSize(), ImGui::GetFontSize()));
		ImGui::SameLine();
		ImGui::Text("%s", info.name.c_str());
		ImGui::TextDisabled("%s  (%s)", info.group.c_str(), info.type == TimerType::GPU ? "GPU" : "CPU");
		if (pScope)
		{
			ImGui::Separator();
			ImGui::Text("This call   %s  (exclusive %s)", ms((double)(pScope->end - pScope->start)).c_str(), ms((double)pScope->exclusive).c_str());
			ImGui::TextDisabled("%s, depth %u", where.c_str(), (uint32)pScope->depth);
		}
		ImGui::Separator();
		if (ImGui::BeginTable("##tooltipStats", 2, ImGuiTableFlags_SizingFixedFit))
		{
			auto row = [](const char* pName, const std::string& value)
			{
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextDisabled("%s", pName);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(value.c_str());
			};
			row("Last", ms(stats.last));
			row("Avg", ms(stats.avg));
			row("Min / Max", ms(stats.min) + " / " + ms(stats.max));
			row("Min / Max (all)", ms(stats.minAll) + " / " + ms(stats.maxAll));
			row("EMA", ms(stats.ema));
			row("Excl Avg / Max", ms(stats.exclusiveAvg) + " / " + ms(stats.exclusiveMax));
			row("Calls/frame", std::format("{:.2f} (max {})", stats.callsAvg, stats.callsMax));
			row("Call min / max", ms(stats.callMin) + " / " + ms(stats.callMax));
			row("Window", std::format("{} frames", stats.windowCount));
			ImGui::EndTable();
		}
		ImGui::TextDisabled("Right click for options");
		ImGui::EndTooltip();
	}

	void Overlay::DrawTimerContextMenu(const IProfilerDataSource& source, TimerId timer)
	{
		const Meta& meta = source.GetMeta();
		if (timer >= meta.timers.size())
		{
			ImGui::CloseCurrentPopup();
			return;
		}
		const TimerInfo& info = meta.timers[timer];
		const std::string key = GetTimerKey(meta, timer);
		ImGui::TextDisabled("%s", key.c_str());
		ImGui::Separator();

		if (ImGui::MenuItem("Reset stats"))
		{
			ResetStats(timer);
			m_pSelectionStats.reset();
		}
		if (ImGui::MenuItem(ICON_FA_THUMBTACK " Pin to graph", nullptr, IsTimerPinned(meta, timer)))
			TogglePinnedTimer(meta, timer);
		if (ImGui::MenuItem("Highlight in timeline", nullptr, m_HighlightTimer == timer))
		{
			m_HighlightTimer = m_HighlightTimer == timer ? InvalidTimerId : timer;
			if (m_HighlightTimer != InvalidTimerId)
				m_Settings.mode = (int)Mode::Detailed;
		}
		if (ImGui::MenuItem("Copy stats"))
		{
			const TimerStatsView s = GetStatsForView(source).Get(timer);
			auto ms = [&](double ticks) { return Draw::FormatMs(ToMs(meta, ticks)); };
			const std::string text = std::format("{}\nLast {}\nAvg {}\nMin {}\nMax {}\nEMA {}\nExcl Avg {}\nExcl Max {}\nCalls/frame {:.2f} (max {})\nCall min {}\nCall max {}\nWindow {} frames\n",
				key, ms(s.last), ms(s.avg), ms(s.min), ms(s.max), ms(s.ema), ms(s.exclusiveAvg), ms(s.exclusiveMax), s.callsAvg, s.callsMax,
				ms(s.callMin), ms(s.callMax), s.windowCount);
			ImGui::SetClipboardText(text.c_str());
			Core::SetStatusMessage("Copied the stats of " + key);
		}
		bool onlyActive = Core::GetViewStats().GetOnlyActiveFrames(timer);
		if (ImGui::MenuItem("Average only frames where it ran", nullptr, &onlyActive))
			Core::GetViewStats().SetOnlyActiveFrames(timer, onlyActive);

		ImGui::Separator();
		auto it = m_Settings.thresholdsMs.find(key);
		m_ThresholdEdit = it != m_Settings.thresholdsMs.end() ? it->second : 0.f;
		ImGui::SetNextItemWidth(100.f * Scale());
		if (ImGui::DragFloat("Red above (ms)", &m_ThresholdEdit, 0.01f, 0.f, 1000.f, m_ThresholdEdit > 0.f ? "%.3f" : "off"))
		{
			if (m_ThresholdEdit > 0.f)
				m_Settings.thresholdsMs[key] = m_ThresholdEdit;
			else
				m_Settings.thresholdsMs.erase(key);
		}
		if (source.IsLive())
		{
			ImVec4 color = ImGui::ColorConvertU32ToFloat4(Draw::ToImColor(info.color, 1.f, false));
			if (ImGui::ColorEdit3("Color", &color.x, ImGuiColorEditFlags_NoInputs))
			{
				const uint32 rgb = ((uint32)(color.x * 255.f + 0.5f) << 16) | ((uint32)(color.y * 255.f + 0.5f) << 8) | (uint32)(color.z * 255.f + 0.5f);
				Timers::SetColor(timer, rgb == 0 ? 1 : rgb);
			}
		}
	}

	// ======================================================== Timers ========================================================
	void Overlay::DrawTimers(const IProfilerDataSource& source)
	{
		const Meta& meta = source.GetMeta();
		const float scale = Scale();

		if (m_FocusSearch)
		{
			ImGui::SetKeyboardFocusHere();
			m_FocusSearch = false;
		}
		ImGui::SetNextItemWidth(220.f * scale);
		ImGui::InputTextWithHint("##search", "Search (Ctrl+F)", m_Search, sizeof(m_Search));
		ImGui::SameLine();
		ImGui::Checkbox("Only active", &m_ShowOnlyActive);
		ImGui::SameLine();
		ImGui::BeginDisabled(!m_Selection.valid);
		ImGui::Checkbox("Stats of the selection", &m_UseSelectionStats);
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Reset all"))
		{
			ResetStats();
			m_pSelectionStats.reset();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Window %u frames, EMA alpha %.3f", Core::GetStatsWindow(), Core::GetEmaAlpha());

		const StatsDB& stats = GetStatsForView(source);
		const double frameCpuAvg = stats.Get(meta.frameCpuTimer).avg;
		const double frameGpuAvg = stats.Get(meta.frameGpuTimer).avg;

		enum Column { ColName, ColLast, ColAvg, ColMin, ColMax, ColEma, ColExclAvg, ColExclMax, ColCalls, ColCallMinMax, ColPercent, ColHistory, ColCount };
		const ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
			ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Hideable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_SizingFixedFit;
		if (!ImGui::BeginTable("##Timers", ColCount, flags))
			return;
		ImGui::TableSetupScrollFreeze(1, 1);
		ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_NoHide | ImGuiTableColumnFlags_WidthStretch, 0.f, ColName);
		ImGui::TableSetupColumn("Last", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColLast);
		ImGui::TableSetupColumn("Avg", ImGuiTableColumnFlags_PreferSortDescending | ImGuiTableColumnFlags_DefaultSort, 0.f, ColAvg);
		ImGui::TableSetupColumn("Min", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColMin);
		ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColMax);
		ImGui::TableSetupColumn("EMA", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColEma);
		ImGui::TableSetupColumn("Excl Avg", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColExclAvg);
		ImGui::TableSetupColumn("Excl Max", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColExclMax);
		ImGui::TableSetupColumn("Calls/frame", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColCalls);
		ImGui::TableSetupColumn("Call min/max", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColCallMinMax);
		ImGui::TableSetupColumn("% frame", ImGuiTableColumnFlags_PreferSortDescending, 0.f, ColPercent);
		ImGui::TableSetupColumn("History", ImGuiTableColumnFlags_NoSort, 120.f * scale, ColHistory);
		ImGui::TableHeadersRow();

		int sortColumn = ColAvg;
		bool ascending = false;
		if (ImGuiTableSortSpecs* pSpecs = ImGui::TableGetSortSpecs(); pSpecs && pSpecs->SpecsCount > 0)
		{
			sortColumn = (int)pSpecs->Specs[0].ColumnUserID;
			ascending = pSpecs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
		}

		struct Row
		{
			TimerId timer;
			TimerStatsView view;
		};
		auto sortKey = [&](const TimerStatsView& v, double frameAvg) -> double
		{
			switch (sortColumn)
			{
			case ColLast:		return v.last;
			case ColMin:		return v.min;
			case ColMax:		return v.max;
			case ColEma:		return v.ema;
			case ColExclAvg:	return v.exclusiveAvg;
			case ColExclMax:	return v.exclusiveMax;
			case ColCalls:		return v.callsAvg;
			case ColCallMinMax:	return v.callMax;
			case ColPercent:	return frameAvg > 0.0 ? v.avg / frameAvg : 0.0;
			default:			return v.avg;
			}
		};

		struct GroupRows
		{
			const GroupInfo* pGroup;
			std::vector<Row> rows;
			TimerStatsView sum;
		};
		std::vector<GroupRows> groups;
		for (const GroupInfo& group : meta.groups)
		{
			if (Contains(m_Settings.disabledGroups, group.name))
				continue;
			GroupRows g{ &group };
			const bool groupMatches = ContainsNoCase(group.name, m_Search);
			for (TimerId timer : group.timers)
			{
				if (!groupMatches && !ContainsNoCase(meta.timers[timer].name, m_Search))
					continue;
				const TimerStatsView v = stats.Get(timer);
				if (m_ShowOnlyActive && v.callsAvg <= 0.0 && v.lastCalls == 0)
					continue;
				g.sum.last += v.last;
				g.sum.avg += v.avg;
				g.sum.ema += v.ema;
				g.sum.exclusiveAvg += v.exclusiveAvg;
				g.sum.callsAvg += v.callsAvg;
				g.rows.push_back({ timer, v });
			}
			if (g.rows.empty())
				continue;
			const double frameAvg = group.type == TimerType::GPU ? frameGpuAvg : frameCpuAvg;
			std::sort(g.rows.begin(), g.rows.end(), [&](const Row& a, const Row& b)
				{
					if (sortColumn == ColName)
						return ascending ? meta.timers[a.timer].name < meta.timers[b.timer].name : meta.timers[a.timer].name > meta.timers[b.timer].name;
					const double ka = sortKey(a.view, frameAvg), kb = sortKey(b.view, frameAvg);
					return ascending ? ka < kb : ka > kb;
				});
			groups.push_back(std::move(g));
		}
		std::sort(groups.begin(), groups.end(), [&](const GroupRows& a, const GroupRows& b)
			{
				// The built-in Frame group stays on top. Then CPU before GPU, then the sort column.
				const bool aFrame = a.pGroup->name == "Frame", bFrame = b.pGroup->name == "Frame";
				if (aFrame != bFrame)
					return aFrame;
				if (a.pGroup->type != b.pGroup->type)
					return a.pGroup->type == TimerType::CPU;
				if (sortColumn == ColName || sortColumn == ColMin || sortColumn == ColMax || sortColumn == ColExclMax || sortColumn == ColCallMinMax)
					return ascending ? a.pGroup->name < b.pGroup->name : a.pGroup->name > b.pGroup->name;
				const double ka = sortKey(a.sum, 1.0), kb = sortKey(b.sum, 1.0);
				return ascending ? ka < kb : ka > kb;
			});

		const ImU32 red = IM_COL32(255, 90, 80, 255);
		auto msCell = [&](double ticks, double thresholdMs)
		{
			const double ms = ToMs(meta, ticks);
			ImGui::TableNextColumn();
			if (thresholdMs > 0.0 && ms > thresholdMs)
				ImGui::PushStyleColor(ImGuiCol_Text, red);
			else
				ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
			ImGui::TextUnformatted(Draw::FormatMs(ms).c_str());
			ImGui::PopStyleColor();
		};

		std::vector<float> history;
		for (const GroupRows& g : groups)
		{
			const double frameAvg = g.pGroup->type == TimerType::GPU ? frameGpuAvg : frameCpuAvg;
			ImGui::PushID(g.pGroup);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			const std::string groupLabel = g.pGroup->type == TimerType::GPU ? g.pGroup->name + " [GPU]" : g.pGroup->name;
			const bool open = ImGui::TreeNodeEx(groupLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanFullWidth);
			if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
				ResetGroup(g.pGroup->name.c_str());
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Group sum. Right click resets the group's stats.");
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
			msCell(g.sum.last, -1.0);
			msCell(g.sum.avg, -1.0);
			ImGui::TableNextColumn(); ImGui::TextUnformatted("");
			ImGui::TableNextColumn(); ImGui::TextUnformatted("");
			msCell(g.sum.ema, -1.0);
			msCell(g.sum.exclusiveAvg, -1.0);
			ImGui::TableNextColumn(); ImGui::TextUnformatted("");
			ImGui::TableNextColumn(); ImGui::Text("%.1f", g.sum.callsAvg);
			ImGui::TableNextColumn(); ImGui::TextUnformatted("");
			ImGui::TableNextColumn(); ImGui::Text("%.1f %%", frameAvg > 0.0 && g.pGroup->name != "Frame" ? 100.0 * g.sum.avg / frameAvg : 0.0);
			ImGui::TableNextColumn();
			ImGui::PopStyleColor();

			if (open)
			{
				for (const Row& row : g.rows)
				{
					const TimerInfo& info = meta.timers[row.timer];
					const TimerStatsView& v = row.view;
					const double threshold = GetThresholdMs(meta, row.timer);
					ImGui::PushID((int)row.timer);
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::Indent();
					const float square = ImGui::GetFontSize() * 0.7f;
					const ImVec2 p = ImGui::GetCursorScreenPos();
					ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + (ImGui::GetFontSize() - square) * 0.5f),
						ImVec2(p.x + square, p.y + (ImGui::GetFontSize() + square) * 0.5f), Draw::ToImColor(info.color, 1.f, !m_Settings.vividColors));
					ImGui::SetCursorScreenPos(ImVec2(p.x + square + 4.f * scale, p.y));
					const std::string name = IsTimerPinned(meta, row.timer) ? info.name + " " ICON_FA_THUMBTACK : info.name;
					ImGui::Selectable(name.c_str(), m_HighlightTimer == row.timer, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowItemOverlap);
					if (ImGui::IsItemHovered())
						DrawTimerTooltip(source, row.timer, nullptr, {});
					if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
						m_HighlightTimer = m_HighlightTimer == row.timer ? InvalidTimerId : row.timer;
					if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
					{
						s_ContextTimer = row.timer;
						ImGui::OpenPopup(ImHashStr(TimerContextName));
					}
					ImGui::Unindent();

					msCell(v.last, threshold);
					msCell(v.avg, threshold);
					msCell(v.min, threshold);
					msCell(v.max, threshold);
					msCell(v.ema, threshold);
					msCell(v.exclusiveAvg, -1.0);
					msCell(v.exclusiveMax, -1.0);
					ImGui::TableNextColumn();
					ImGui::Text("%.2f (%u)", v.callsAvg, v.callsMax);
					ImGui::TableNextColumn();
					ImGui::Text("%s / %s", Draw::FormatMs(ToMs(meta, v.callMin)).c_str(), Draw::FormatMs(ToMs(meta, v.callMax)).c_str());
					ImGui::TableNextColumn();
					ImGui::Text("%.1f %%", frameAvg > 0.0 ? 100.0 * v.avg / frameAvg : 0.0);
					ImGui::TableNextColumn();
					if (const TimerStats* pStats = stats.Find(row.timer))
					{
						pStats->GetWindowValues(history);
						for (float& value : history)
							value = (float)ToMs(meta, value);
						Draw::Sparkline("##spark", history.data(), (int)history.size(), ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize()),
							Draw::ToImColor(info.color, 1.f, false), (float)threshold);
					}
					ImGui::PopID();
				}
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	// ======================================================== Graphs ========================================================
	void Overlay::DrawGraphs(const IProfilerDataSource& source)
	{
		const Meta& meta = source.GetMeta();
		const size_t frameCount = source.GetFrameCount();
		const float scale = Scale();

		ImGui::Checkbox("Avg line", &m_GraphShowAvg);
		ImGui::SameLine();
		ImGui::Checkbox("EMA line", &m_GraphShowEma);
		ImGui::SameLine();
		ImGui::TextDisabled("Pin timers from the Timers view (right click) and counters from the Counters view.");

		ImGui::BeginChild("##Graphs");
		const float graphHeight = 90.f * scale;
		const int maxPoints = std::max(2, (int)(ImGui::GetContentRegionAvail().x / (2.f * scale)));
		const size_t first = frameCount > (size_t)maxPoints ? frameCount - maxPoints : 0;
		std::vector<float> values;
		std::vector<float> secondary;
		std::vector<float> ema;

		// Draws one graph. 'reference' < 0 means none. Returns true if the Reset button was pressed.
		auto drawGraph = [&](const char* pId, const std::string& title, CounterUnit unit, const std::vector<float>& primary, const std::vector<float>* pSecondary,
			ImU32 color, ImU32 secondaryColor, float reference, double avgValue, bool* pUnpin) -> bool
		{
			ImGui::PushID(pId);
			float minValue = FLT_MAX, maxValue = 0.f, sum = 0.f;
			int n = 0;
			for (float v : primary)
				if (!std::isnan(v))
				{
					minValue = std::min(minValue, v);
					maxValue = std::max(maxValue, v);
					sum += v;
					++n;
				}
			if (n == 0)
				minValue = 0.f;
			ImGui::Text("%s", title.c_str());
			ImGui::SameLine();
			ImGui::TextDisabled("min %s  max %s  avg %s", Draw::FormatValue(minValue, unit).c_str(), Draw::FormatValue(maxValue, unit).c_str(),
				Draw::FormatValue(n > 0 ? sum / n : 0.0, unit).c_str());
			ImGui::SameLine();
			const bool reset = ImGui::SmallButton("Reset");
			if (pUnpin)
			{
				ImGui::SameLine();
				*pUnpin = ImGui::SmallButton("Unpin");
			}

			float top = maxValue;
			if (pSecondary)
				for (float v : *pSecondary)
					if (!std::isnan(v))
						top = std::max(top, v);
			if (reference > 0.f)
				top = std::max(top, reference * 1.2f);
			top = top > 0.f ? top * 1.1f : 1.f;

			const ImVec2 min = ImGui::GetCursorScreenPos();
			const ImVec2 size(ImGui::GetContentRegionAvail().x, graphHeight);
			const ImVec2 max(min.x + size.x, min.y + size.y);
			ImGui::InvisibleButton("##graph", size);
			ImDrawList* pDrawList = ImGui::GetWindowDrawList();
			pDrawList->AddRectFilled(min, max, IM_COL32(0, 0, 0, 90));
			if (reference > 0.f)
				Draw::HorizontalLine(pDrawList, min, max, reference, 0.f, top, IM_COL32(120, 220, 120, 140), Draw::FormatValue(reference, unit).c_str());
			if (pSecondary)
				Draw::LineGraph(pDrawList, min, max, pSecondary->data(), (int)pSecondary->size(), 0.f, top, secondaryColor);
			Draw::LineGraph(pDrawList, min, max, primary.data(), (int)primary.size(), 0.f, top, color, 1.5f);
			if (m_GraphShowAvg && avgValue >= 0.0)
				Draw::HorizontalLine(pDrawList, min, max, (float)avgValue, 0.f, top, IM_COL32(255, 255, 255, 110), ("avg " + Draw::FormatValue(avgValue, unit)).c_str());
			if (m_GraphShowEma && !primary.empty())
			{
				ema.resize(primary.size());
				float e = std::nanf("");
				const float alpha = Core::GetEmaAlpha();
				for (size_t i = 0; i < primary.size(); ++i)
				{
					if (!std::isnan(primary[i]))
						e = std::isnan(e) ? primary[i] : e + alpha * (primary[i] - e);
					ema[i] = e;
				}
				Draw::LineGraph(pDrawList, min, max, ema.data(), (int)ema.size(), 0.f, top, IM_COL32(255, 200, 60, 220), 1.5f);
			}
			pDrawList->AddText(ImVec2(min.x + 3.f, min.y + 1.f), IM_COL32(150, 150, 150, 255), Draw::FormatValue(top, unit).c_str());

			if (ImGui::IsItemHovered() && primary.size() > 1)
			{
				const float t = (ImGui::GetIO().MousePos.x - min.x) / size.x;
				const size_t i = std::min(primary.size() - 1, (size_t)std::max(0.f, std::round(t * (primary.size() - 1))));
				const float x = min.x + size.x * (float)i / (float)(primary.size() - 1);
				pDrawList->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), IM_COL32(255, 255, 255, 120));
				ImGui::BeginTooltip();
				if (first + i < frameCount)
					ImGui::Text("Frame #%llu", source.GetFrame(first + i).frameIndex);
				ImGui::Text("%s", Draw::FormatValue(primary[i], unit).c_str());
				if (pSecondary && i < pSecondary->size())
					ImGui::TextDisabled("%s", Draw::FormatValue((*pSecondary)[i], unit).c_str());
				ImGui::EndTooltip();
			}
			ImGui::PopID();
			ImGui::Spacing();
			return reset;
		};

		// Frame time (or FPS).
		{
			values.clear();
			secondary.clear();
			for (size_t i = first; i < frameCount; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				const double cpuMs = ToMs(meta, frame.GetCpuTicks());
				const double gpuMs = frame.gpu.valid ? ToMs(meta, frame.GetGpuTicks()) : std::nan("");
				values.push_back((float)(m_Settings.showFps ? (cpuMs > 0.0 ? 1000.0 / cpuMs : 0.0) : cpuMs));
				secondary.push_back((float)(m_Settings.showFps ? (gpuMs > 0.0 ? 1000.0 / gpuMs : std::nan("")) : gpuMs));
			}
			const double avgMs = ToMs(meta, source.GetStats().Get(meta.frameCpuTimer).avg);
			const double avg = m_Settings.showFps ? (avgMs > 0.0 ? 1000.0 / avgMs : 0.0) : avgMs;
			const float reference = m_Settings.showFps ? 1000.f / m_Settings.referenceMs : m_Settings.referenceMs;
			if (drawGraph("frame", m_Settings.showFps ? "Frame rate (CPU, GPU dim)" : "Frame time (CPU, GPU dim)", m_Settings.showFps ? CounterUnit::Count : CounterUnit::Ms,
				values, Core::IsGpuEnabled() ? &secondary : nullptr, IM_COL32(120, 200, 255, 255), IM_COL32(255, 140, 80, 180), reference, avg, nullptr))
			{
				ResetStats(meta.frameCpuTimer);
				ResetStats(meta.frameGpuTimer);
			}
		}

		// Pinned timers.
		std::string unpinTimer;
		for (const std::string& key : m_Settings.pinnedTimers)
		{
			TimerId timer = InvalidTimerId;
			for (size_t t = 0; t < meta.timers.size(); ++t)
				if (GetTimerKey(meta, (TimerId)t) == key)
				{
					timer = (TimerId)t;
					break;
				}
			if (timer == InvalidTimerId)
			{
				ImGui::TextDisabled("%s (not registered in this data)", key.c_str());
				continue;
			}
			const bool gpu = meta.timers[timer].type == TimerType::GPU;
			values.clear();
			for (size_t i = first; i < frameCount; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				if (gpu && !frame.gpu.valid)
				{
					values.push_back(std::nanf(""));
					continue;
				}
				const TimerFrameSample* pSample = frame.FindSample(timer);
				values.push_back(pSample ? (float)ToMs(meta, pSample->total) : 0.f);
			}
			bool unpin = false;
			const TimerStatsView view = source.GetStats().Get(timer);
			if (drawGraph(key.c_str(), key, CounterUnit::Ms, values, nullptr, Draw::ToImColor(meta.timers[timer].color, 1.f, false), 0,
				(float)GetThresholdMs(meta, timer), ToMs(meta, view.avg), &unpin))
				ResetStats(timer);
			if (unpin)
				unpinTimer = key;
		}
		if (!unpinTimer.empty())
			Toggle(m_Settings.pinnedTimers, unpinTimer);

		// Pinned counters.
		std::string unpinCounter;
		for (const std::string& name : m_Settings.pinnedCounters)
		{
			const CounterId counter = FindCounter(meta, name);
			if (counter >= meta.counters.size())
			{
				ImGui::TextDisabled("%s (not registered in this data)", name.c_str());
				continue;
			}
			const uint64 resetFrame = m_CounterResetFrame.contains(counter) ? m_CounterResetFrame[counter] : 0;
			values.clear();
			double sum = 0.0;
			int n = 0;
			for (size_t i = first; i < frameCount; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				const double v = frame.frameIndex >= resetFrame ? frame.GetCounter(counter) : std::nan("");
				values.push_back((float)v);
				if (!std::isnan(v))
				{
					sum += v;
					++n;
				}
			}
			bool unpin = false;
			if (drawGraph(name.c_str(), name, meta.counters[counter].unit, values, nullptr, Draw::ToImColor(ColorFromName(name), 1.f, false), 0, -1.f,
				n > 0 ? sum / n : -1.0, &unpin))
				m_CounterResetFrame[counter] = frameCount > 0 ? source.GetFrame(frameCount - 1).frameIndex + 1 : 0;
			if (unpin)
				unpinCounter = name;
		}
		if (!unpinCounter.empty())
			Toggle(m_Settings.pinnedCounters, unpinCounter);
		ImGui::EndChild();
	}

	// ======================================================= Counters =======================================================
	void Overlay::DrawCounters(const IProfilerDataSource& source)
	{
		const Meta& meta = source.GetMeta();
		const size_t frameCount = source.GetFrameCount();
		const float scale = Scale();

		// VRAM usage against the budget.
		auto budgetBar = [&](const char* pLabel, const char* pUsage, const char* pBudget)
		{
			const CounterId usage = FindCounter(meta, pUsage);
			const CounterId budget = FindCounter(meta, pBudget);
			if (usage >= meta.counters.size() || budget >= meta.counters.size())
				return;
			const double used = NewestCounterValue(source, usage);
			const double total = NewestCounterValue(source, budget);
			if (std::isnan(used) || std::isnan(total) || total <= 0.0)
				return;
			const float fraction = (float)(used / total);
			ImGui::PushStyleColor(ImGuiCol_PlotHistogram, fraction > 0.9f ? ImVec4(0.9f, 0.25f, 0.2f, 1.f) : ImVec4(0.3f, 0.6f, 0.9f, 1.f));
			const std::string overlay = std::format("{}: {} / {} ({:.0f}%)", pLabel, Draw::FormatBytes(used), Draw::FormatBytes(total), fraction * 100.f);
			ImGui::ProgressBar(std::min(1.f, fraction), ImVec2(360.f * scale, 0.f), overlay.c_str());
			ImGui::PopStyleColor();
			ImGui::SameLine();
		};
		budgetBar("VRAM local", "VRAM/Local Usage", "VRAM/Local Budget");
		budgetBar("VRAM non-local", "VRAM/Non-Local Usage", "VRAM/Non-Local Budget");
		ImGui::NewLine();

		const ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
			ImGuiTableFlags_SizingFixedFit;
		if (!ImGui::BeginTable("##Counters", 7, flags))
			return;
		ImGui::TableSetupScrollFreeze(1, 1);
		ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Value");
		ImGui::TableSetupColumn("Min");
		ImGui::TableSetupColumn("Max");
		ImGui::TableSetupColumn("Avg");
		ImGui::TableSetupColumn("History", 0, 160.f * scale);
		ImGui::TableSetupColumn("");
		ImGui::TableHeadersRow();

		std::vector<CounterId> order;
		for (size_t i = 0; i < meta.counters.size(); ++i)
			order.push_back((CounterId)i);
		std::sort(order.begin(), order.end(), [&](CounterId a, CounterId b) { return meta.counters[a].name < meta.counters[b].name; });

		const int points = 120;
		const size_t first = frameCount > (size_t)points ? frameCount - points : 0;
		std::vector<float> history;
		for (CounterId counter : order)
		{
			const CounterInfo& info = meta.counters[counter];
			const uint64 resetFrame = m_CounterResetFrame.contains(counter) ? m_CounterResetFrame[counter] : 0;
			double minValue = DBL_MAX, maxValue = -DBL_MAX, sum = 0.0;
			int n = 0;
			for (size_t i = 0; i < frameCount; ++i)
			{
				const FrameRecord& frame = source.GetFrame(i);
				if (frame.frameIndex < resetFrame)
					continue;
				const double v = frame.GetCounter(counter);
				if (std::isnan(v))
					continue;
				minValue = std::min(minValue, v);
				maxValue = std::max(maxValue, v);
				sum += v;
				++n;
			}
			history.clear();
			for (size_t i = first; i < frameCount; ++i)
				history.push_back((float)source.GetFrame(i).GetCounter(counter));

			ImGui::PushID((int)counter);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(info.name.c_str());
			if (info.resetEveryFrame && ImGui::IsItemHovered())
				ImGui::SetTooltip("Per frame counter (reset every frame).");
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(Draw::FormatValue(NewestCounterValue(source, counter), info.unit).c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(n > 0 ? Draw::FormatValue(minValue, info.unit).c_str() : "-");
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(n > 0 ? Draw::FormatValue(maxValue, info.unit).c_str() : "-");
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(n > 0 ? Draw::FormatValue(sum / n, info.unit).c_str() : "-");
			ImGui::TableNextColumn();
			Draw::Sparkline("##spark", history.data(), (int)history.size(), ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize()),
				Draw::ToImColor(ColorFromName(info.name), 1.f, false));
			ImGui::TableNextColumn();
			bool pinned = Contains(m_Settings.pinnedCounters, info.name);
			if (ImGui::Checkbox(ICON_FA_THUMBTACK, &pinned))
				Toggle(m_Settings.pinnedCounters, info.name);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Pin to the Graphs view");
			ImGui::SameLine();
			if (ImGui::SmallButton("Reset"))
				m_CounterResetFrame[counter] = frameCount > 0 ? source.GetFrame(frameCount - 1).frameIndex + 1 : 0;
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
}

#endif // RS_PROFILER_ENABLED
