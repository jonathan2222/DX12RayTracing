#pragma once

/*
	ImDrawList helpers for the profiler overlay: bars, graphs, sparklines and value formatting.
	Everything is custom drawn for speed and to match the MicroProfile look (no ImPlot).
*/

#include "Profiler/ProfilerTypes.h"

#if RS_PROFILER_ENABLED

#include <imgui.h>

namespace RS::Profiler::Draw
{
	// 0xRRGGBB to an ImGui color. 'muted' blends the color towards grey for the default calm look.
	ImU32 ToImColor(uint32 rgb, float alpha = 1.f, bool muted = true);
	// Green below the reference, yellow up to twice the reference, red above.
	ImU32 FrameTimeColor(double ms, double referenceMs, float alpha = 1.f);
	ImU32 TextColorFor(uint32 rgb);	// Black or white, whichever reads better on the color.

	std::string FormatMs(double ms);
	std::string FormatValue(double value, CounterUnit unit);
	std::string FormatBytes(double bytes);

	// A filled bar with a label clipped to the bar.
	void Bar(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, ImU32 color, const char* pLabel, ImU32 textColor);

	// A line graph of 'count' values scaled to [minValue, maxValue]. NaN values break the line.
	void LineGraph(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, const float* pValues, int count, float minValue, float maxValue, ImU32 color, float thickness = 1.f);
	// A horizontal line at 'value' with an optional label at the right end.
	void HorizontalLine(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, float value, float minValue, float maxValue, ImU32 color, const char* pLabel = nullptr);

	// An inline sparkline item (uses ImGui layout). Returns true if hovered.
	bool Sparkline(const char* pId, const float* pValues, int count, const ImVec2& size, ImU32 color, float referenceValue = -1.f);

	// "Nice" step (1, 2, 5 x 10^n) so that 'range / step' is about 'targetCount'.
	double NiceStep(double range, double targetCount);
}

#endif // RS_PROFILER_ENABLED
