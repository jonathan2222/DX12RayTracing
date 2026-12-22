#pragma once

#include "Render/ImGuiRenderer.h"

#include <string>

namespace RSE::Widgets
{
	// An entity that is dragged: a uint64, ECS::Entity::ToId().
	inline constexpr const char* EntityPayload = "RSE_ENTITY";

	namespace Detail
	{
		inline int ResizeStringCallback(ImGuiInputTextCallbackData* pData)
		{
			if (pData->EventFlag == ImGuiInputTextFlags_CallbackResize)
			{
				std::string* pString = static_cast<std::string*>(pData->UserData);
				pString->resize((size_t)pData->BufTextLen);
				pData->Buf = pString->data();
			}
			return 0;
		}
	}

	// ImGui::InputText for a std::string of any length.
	inline bool InputString(const char* label, std::string& value, ImGuiInputTextFlags flags = 0, const char* hint = nullptr)
	{
		flags |= ImGuiInputTextFlags_CallbackResize;
		if (hint)
			return ImGui::InputTextWithHint(label, hint, value.data(), value.capacity() + 1, flags, Detail::ResizeStringCallback, &value);
		return ImGui::InputText(label, value.data(), value.capacity() + 1, flags, Detail::ResizeStringCallback, &value);
	}

	// The same with several lines. A height of 0 fits what is in it, up to 8 lines.
	inline bool InputStringMultiline(const char* label, std::string& value, float height = 0.f, ImGuiInputTextFlags flags = 0)
	{
		if (height <= 0.f)
		{
			const float lines = (float)std::clamp<ptrdiff_t>(std::count(value.begin(), value.end(), '\n') + 1, 2, 8);
			height = lines * ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 2.f;
		}
		return ImGui::InputTextMultiline(label, value.data(), value.capacity() + 1, ImVec2(-FLT_MIN, height), flags | ImGuiInputTextFlags_CallbackResize,
			Detail::ResizeStringCallback, &value);
	}

	// Text in bold: the editor has no bold font, so the text is drawn twice, one pixel apart. It is one item (for
	// IsItemHovered and tooltips).
	inline void TextBold(const std::string& text, const ImVec4& color)
	{
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const ImVec2 size = ImGui::CalcTextSize(text.c_str());
		ImDrawList* pDrawList = ImGui::GetWindowDrawList();
		const ImU32 packed = ImGui::GetColorU32(color);
		pDrawList->AddText(pos, packed, text.c_str());
		pDrawList->AddText(ImVec2(pos.x + 1.f, pos.y), packed, text.c_str());
		ImGui::Dummy(ImVec2(size.x + 1.f, size.y));
	}

	// The color that shows that a level is playing or paused.
	inline ImVec4 PlayColor(bool paused) { return paused ? ImVec4(0.16f, 0.36f, 0.62f, 1.f) : ImVec4(0.72f, 0.33f, 0.06f, 1.f); }

	// The color of a level name with unsaved changes.
	inline ImVec4 UnsavedChangesColor() { return ImVec4(1.f, 0.72f, 0.25f, 1.f); }
}
