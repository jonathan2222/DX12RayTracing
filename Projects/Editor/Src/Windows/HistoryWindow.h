#pragma once

#include "EditorWindow.h"

namespace RSE
{
	/*
		The editor's undo history (EditorHistory), oldest step first. The step the editor is at is highlighted; the
		steps after it were undone and can be redone. Click a step to go to it. Edit > History opens the window.
	*/
	class HistoryWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "History";

		HistoryWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

	protected:
		virtual void Render() override;

	private:
		size_t m_SeenCurrent = ~size_t(0);	// Scroll to the current step when it changes.
		size_t m_SeenCount = 0;
	};
}
