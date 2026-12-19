#include "PreCompiled.h"
#include "Profiler/ProfilerDraw.h"

#if RS_PROFILER_ENABLED

#include <cmath>
#include <algorithm>

namespace RS::Profiler::Draw
{
	ImU32 ToImColor(uint32 rgb, float alpha, bool muted)
	{
		float r = ((rgb >> 16) & 0xFF) / 255.f;
		float g = ((rgb >> 8) & 0xFF) / 255.f;
		float b = (rgb & 0xFF) / 255.f;
		if (muted)
		{
			const float grey = 0.35f;
			const float t = 0.25f;
			r = r + (grey - r) * t;
			g = g + (grey - g) * t;
			b = b + (grey - b) * t;
		}
		return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, alpha));
	}

	ImU32 FrameTimeColor(double ms, double referenceMs, float alpha)
	{
		ImVec4 color;
		if (ms <= referenceMs)
			color = ImVec4(0.35f, 0.75f, 0.35f, alpha);
		else if (ms <= referenceMs * 2.0)
			color = ImVec4(0.90f, 0.75f, 0.25f, alpha);
		else
			color = ImVec4(0.90f, 0.30f, 0.25f, alpha);
		return ImGui::ColorConvertFloat4ToU32(color);
	}

	ImU32 TextColorFor(uint32 rgb)
	{
		const float luminance = 0.299f * ((rgb >> 16) & 0xFF) + 0.587f * ((rgb >> 8) & 0xFF) + 0.114f * (rgb & 0xFF);
		return luminance > 140.f ? IM_COL32(15, 15, 15, 255) : IM_COL32(240, 240, 240, 255);
	}

	std::string FormatMs(double ms)
	{
		if (std::isnan(ms))
			return "-";
		const double a = std::fabs(ms);
		if (a >= 100.0)
			return std::format("{:.1f} ms", ms);
		if (a >= 1.0)
			return std::format("{:.2f} ms", ms);
		if (a >= 0.01)
			return std::format("{:.3f} ms", ms);
		if (a == 0.0)
			return "0";
		return std::format("{:.2f} us", ms * 1000.0);
	}

	std::string FormatBytes(double bytes)
	{
		const double a = std::fabs(bytes);
		if (a >= 1024.0 * 1024.0 * 1024.0)
			return std::format("{:.2f} GB", bytes / (1024.0 * 1024.0 * 1024.0));
		if (a >= 1024.0 * 1024.0)
			return std::format("{:.1f} MB", bytes / (1024.0 * 1024.0));
		if (a >= 1024.0)
			return std::format("{:.1f} KB", bytes / 1024.0);
		return std::format("{:.0f} B", bytes);
	}

	std::string FormatValue(double value, CounterUnit unit)
	{
		if (std::isnan(value))
			return "-";
		switch (unit)
		{
		case CounterUnit::Bytes:	return FormatBytes(value);
		case CounterUnit::Percent:	return std::format("{:.1f} %", value);
		case CounterUnit::Ms:		return FormatMs(value);
		default:
			if (value == std::floor(value) && std::fabs(value) < 1e15)
				return std::format("{}", (int64)value);
			return std::format("{:.3f}", value);
		}
	}

	void Bar(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, ImU32 color, const char* pLabel, ImU32 textColor)
	{
		pDrawList->AddRectFilled(min, max, color);
		if (!pLabel || max.x - min.x < 12.f)
			return;
		const float fontSize = ImGui::GetFontSize();
		const ImVec2 textPos(min.x + 3.f, min.y + std::max(0.f, (max.y - min.y - fontSize) * 0.5f));
		const ImVec4 clip(min.x, min.y, max.x - 2.f, max.y);
		pDrawList->AddText(ImGui::GetFont(), fontSize, textPos, textColor, pLabel, nullptr, 0.f, &clip);
	}

	void LineGraph(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, const float* pValues, int count, float minValue, float maxValue, ImU32 color, float thickness)
	{
		if (count < 1 || maxValue <= minValue)
			return;
		const float width = max.x - min.x;
		const float height = max.y - min.y;
		const float step = count > 1 ? width / (float)(count - 1) : 0.f;
		ImVec2 previous;
		bool hasPrevious = false;
		for (int i = 0; i < count; ++i)
		{
			const float v = pValues[i];
			if (std::isnan(v))
			{
				hasPrevious = false;
				continue;
			}
			const float t = std::clamp((v - minValue) / (maxValue - minValue), 0.f, 1.f);
			const ImVec2 point(min.x + step * i, max.y - t * height);
			if (hasPrevious)
				pDrawList->AddLine(previous, point, color, thickness);
			else if (count == 1)
				pDrawList->AddCircleFilled(point, thickness + 1.f, color);
			previous = point;
			hasPrevious = true;
		}
	}

	void HorizontalLine(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max, float value, float minValue, float maxValue, ImU32 color, const char* pLabel)
	{
		if (maxValue <= minValue || value < minValue || value > maxValue)
			return;
		const float y = max.y - (value - minValue) / (maxValue - minValue) * (max.y - min.y);
		pDrawList->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), color, 1.f);
		if (pLabel)
		{
			const ImVec2 size = ImGui::CalcTextSize(pLabel);
			pDrawList->AddText(ImVec2(max.x - size.x - 2.f, y - size.y), color, pLabel);
		}
	}

	bool Sparkline(const char* pId, const float* pValues, int count, const ImVec2& size, ImU32 color, float referenceValue)
	{
		ImGui::PushID(pId);
		const ImVec2 min = ImGui::GetCursorScreenPos();
		const ImVec2 max(min.x + size.x, min.y + size.y);
		ImGui::Dummy(size);
		const bool hovered = ImGui::IsItemHovered();
		ImGui::PopID();
		if (count <= 0)
			return hovered;

		float maxValue = 0.f;
		for (int i = 0; i < count; ++i)
			if (!std::isnan(pValues[i]))
				maxValue = std::max(maxValue, pValues[i]);
		if (referenceValue > 0.f)
			maxValue = std::max(maxValue, referenceValue);
		if (maxValue <= 0.f)
			maxValue = 1.f;

		ImDrawList* pDrawList = ImGui::GetWindowDrawList();
		pDrawList->AddRectFilled(min, max, IM_COL32(0, 0, 0, 60));
		if (referenceValue > 0.f)
			HorizontalLine(pDrawList, min, max, referenceValue, 0.f, maxValue * 1.05f, IM_COL32(200, 60, 60, 120));
		LineGraph(pDrawList, min, max, pValues, count, 0.f, maxValue * 1.05f, color);
		return hovered;
	}

	double NiceStep(double range, double targetCount)
	{
		if (range <= 0.0 || targetCount <= 0.0)
			return 1.0;
		const double rough = range / targetCount;
		const double magnitude = std::pow(10.0, std::floor(std::log10(rough)));
		const double normalized = rough / magnitude;
		double nice = 10.0;
		if (normalized <= 1.0)
			nice = 1.0;
		else if (normalized <= 2.0)
			nice = 2.0;
		else if (normalized <= 5.0)
			nice = 5.0;
		return nice * magnitude;
	}
}

#endif // RS_PROFILER_ENABLED
