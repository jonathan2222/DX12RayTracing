#pragma once

#include "Format.h"

namespace RS
{
	class CorePlatform
	{
	public:
		CorePlatform();
		virtual ~CorePlatform() = default;
		RS_NO_COPY_AND_MOVE(CorePlatform)

		static std::shared_ptr<CorePlatform> Get();

		// From here on every path in a std::string is UTF-8, as the text of ImGui and JSON is. Else a file with a letter such
		// as 'å' in its name cannot be shown or saved. Call it first in main.
		static void UseUtf8Paths();

		// What this program was started with, in UTF-8. The first is the program.
		static std::vector<std::string> GetArguments();
		// Absolute, in UTF-8, with '/'. Folders end with it.
		static std::string GetExecutablePath();
		static std::string GetExecutableFolder();
		// Where programs keep the files of this user of this PC (%LOCALAPPDATA%). Empty if Windows does not say.
		static std::string GetLocalAppDataFolder();
		// Shows it in Explorer: a folder's contents, or a file selected in its folder.
		static void ShowInExplorer(const std::string& path);
		// Does nothing after DisableErrorDialogs.
		static void ShowErrorBox(const std::string& title, const std::string& text);

		// From here on nothing that goes wrong waits for a click: not a failed assert, abort, a failed check of the C++ runtime
		// (such as a vector index out of range in Debug) or a crash. The program ends instead. Failed checks are logged with a
		// callstack. For runs that nobody watches: tests, scripts and agents (-noErrorDialogs).
		static void DisableErrorDialogs();

		std::string GetComputerNameStr() const;
		std::string GetUserNameStr() const;

		std::string GetConfigurationAsStr() const;

		static const std::string& GetTemporaryDirectoryPath() { return m_sTemporaryDirectoryPath; }

		RS_BEGIN_FLAGS_U32(ImageFlag)
			RS_FLAG(FLIP_Y)
			RS_END_FLAGS()
		struct Image
		{
			Image() : pData(nullptr), width(0u), height(0u), format(Format::UNKNOWN) {}
			virtual ~Image();
			uint8* pData;
			uint32 width;
			uint32 height;
			Format format;
		};
		static std::unique_ptr<Image> LoadImageData(const std::string& path, Format requestedFormat, ImageFlags flags = ImageFlag::NONE, bool isInternalPath = false);

		struct BinaryFile
		{
			std::unique_ptr<uint8> pData = nullptr;
			uint64 size = 0;
		};
		static BinaryFile LoadBinaryFile(const std::string& path, uint32 offset = 0);

		static std::string GetLastErrorString();

		// A native file dialog for one file. Blocks until the user picks a file (returns its absolute path, with '/')
		// or cancels (returns an empty string). 'filterName' and 'filterPattern' limit the files shown, for example
		// "Level files" and "*.level.json". 'initialFolder' may be relative to the working directory. The working
		// directory is not changed.
		static std::string OpenFileDialog(const std::string& title, const std::string& filterName, const std::string& filterPattern,
			const std::string& initialFolder = "");
		// Like OpenFileDialog, but for a file to write: asks before overwriting, and adds 'defaultExtension' (without
		// the leading dot) when the user types a name without one.
		static std::string SaveFileDialog(const std::string& title, const std::string& filterName, const std::string& filterPattern,
			const std::string& initialFolder = "", const std::string& defaultFileName = "", const std::string& defaultExtension = "");

		static void SetCurrentThreadName(const std::string& name);
		static void ThreadSleep(uint64 milliseconds);
		static uint GetCoreCount(uint defaultCount = 8);

	private:
		std::string CreateTemporaryPath();

	private:
		inline static std::string m_sTemporaryDirectoryPath;
	};
}