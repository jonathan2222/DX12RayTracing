#pragma once

#include "Render/ImGuiRenderer.h"

#include <string>

namespace RSE::Widgets
{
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
}
