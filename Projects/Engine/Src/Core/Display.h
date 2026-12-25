#pragma once

#include "Core/AppIcon.h"

#include <GLFW/glfw3.h>

namespace RS
{
	struct DisplayDescription
	{
		// Initial states
		std::string	Title					= "Untitled Window";
		uint32_t	Width					= 1920;
		uint32_t	Height					= 1080;
		bool		Fullscreen				= false;

		// Settings
		bool		UseWindowedFullscreen	= false;
		bool		VSync					= true;
		bool		Hidden					= false;	// No window is shown (-hideWindow).

		// All but the title, in Config: what the user changed is there the next time the application starts.
		void LoadFromConfig();	// Keeps the values that are not in the config.
		void SaveToConfig() const;
	};

	class IDisplaySizeChange
	{
	public:
		virtual void OnSizeChange(uint32 width, uint32 height, bool isFullscreen, bool windowed) = 0;
	};

	class Display
	{
	public:
		RS_DEFAULT_ABSTRACT_CLASS(Display);

		static std::shared_ptr<Display> Get();

		void Init(const DisplayDescription& description);
		void Release();

		bool ShouldClose() const;
		void Close() noexcept;
		// Undoes a close asked for this frame (Close, the window's close button), e.g. to ask the user to save first.
		void CancelClose() noexcept;

		void PollEvents();

		// Files and folders that the user dropped on the window since the last call, and where, in pixels of the window.
		struct DroppedFiles
		{
			std::vector<std::string>	paths;
			glm::vec2					position = glm::vec2(0.f);
		};
		DroppedFiles TakeDroppedFiles() { return std::exchange(m_DroppedFiles, {}); }

		GLFWwindow* GetGLFWWindow();
		HWND GetHWND();

		void SetDescription(const DisplayDescription& description);
		DisplayDescription& GetDescription();
		// To save it: in full screen with the size that the window had before.
		DisplayDescription GetDescriptionToSave() const;

		// Pictures of several sizes: Windows takes the ones that fit.
		void SetIcon(const std::vector<AppIcon::Image>& images);
		// Of the title bar and the window's edge. Windows 10 only makes the title bar dark.
		void SetTitleBarColors(const glm::vec3& background, const glm::vec3& text, const glm::vec3& border);

		void ToggleFullscreen();
		bool IsFullscreen();

		uint32	GetWidth() const;
		uint32	GetHeight() const;
		glm::vec2 GetSize() const;
		float	GetAspectRatio() const;
		bool	HasFocus() const;

		void AddOnSizeChangeCallback(const std::string& key, IDisplaySizeChange* pCallback);
		void RemoveOnSizeChangeCallback(const std::string& key);

	private:
		static void ErrorCallback(int error, const char* description);
		static void FrameBufferResizeCallback(GLFWwindow* window, int width, int height);
		static void WindowFocusCallback(GLFWwindow* window, int focus);
		static void DropCallback(GLFWwindow* window, int count, const char** pPaths);

	private:
		inline static Display* m_pSelf		= nullptr;

		uint32					m_PreWidth		= 0;
		uint32					m_PreHeight		= 0;
		DisplayDescription		m_Description;
		bool					m_ShouldClose	= false;
		GLFWwindow*				m_pWindow		= nullptr;
		HWND					m_HWND			= nullptr;

		bool					m_HasFocus		= false;
		DroppedFiles			m_DroppedFiles;

		std::unordered_map<std::string, IDisplaySizeChange*> m_pCallbacks;
	};
}