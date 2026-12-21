#pragma once

#include <mutex>
#include <imgui.h>
#include <optional>

namespace RS
{
	class Console
	{
	public:
		RS_BEGIN_FLAGS_U32(Flag)
			RS_FLAG(ReadOnly) // Does not work on Functions
		RS_END_FLAGS();

		struct FuncArg
		{
			RS_BEGIN_BITFLAGS_U32(TypeFlag)
				RS_BITFLAG(Bool)
				RS_BITFLAG(Int)
				RS_BITFLAG(Float)
				RS_BITFLAG(Named)
				RS_BITFLAG(Function)
			RS_END_BITFLAGS();

			TypeFlags type = TypeFlag::NONE;
			std::string name = "";
			union
			{
				union
				{
					bool b;
					int32 i32;
					uint32 ui32;
					int64 i64;
					uint64 ui64;
					float f;
					double d;
				} types;
				uint64 value = 0;
			};
			FuncArg() = default;
			FuncArg(TypeFlags type) : type(type), name(""), value(0) {}
			FuncArg(const std::string& name) : type(TypeFlag::Named), name(name), value(0) {}
			FuncArg(TypeFlags type, const std::string& name) : type(type), name(name), value(0) {}
			FuncArg(TypeFlags type, const std::string& name, uint64 value) : type(type), name(name), value(value) {}
		};

		struct FuncArgsInternal : public std::vector<FuncArg>
		{
			FuncArgsInternal() : vector() {};
			FuncArgsInternal(std::initializer_list<FuncArg> _Ilist) : vector(_Ilist) {}

			std::optional<FuncArg> Get(uint32 index) const
			{
				if (index >= size())
					return {};
				return at(index);
			}

			std::optional<FuncArg> Get(const std::string& name) const
			{
				if (empty())
					return {};
				auto it = std::find_if(begin(), end(), [name](const FuncArg& arg)->bool { return arg.name == name; });
				if (it == end())
					return {};
				return *it;
			}

			std::optional<FuncArg> GetUnnamed(uint32 index) const
			{
				if (empty())
					return {};
				uint32 currentIndex = 0;
				auto it = std::find_if(begin(), end(), [&](const FuncArg& arg)->bool
					{
						if (arg.name.empty() && (arg.type != FuncArg::TypeFlag::NONE && (arg.type & FuncArg::TypeFlag::Named) != 0))
						{
							currentIndex++;
							if (currentIndex == index)
								return true;
						}
						return false;
					}
				);
				if (it == end())
					return {};
				return *it;
			}
		};

		using FuncArgs = const FuncArgsInternal&;
		using Func = std::function<bool(FuncArgs)>;
		// Returns what can be written as the next argument. 'args' are the complete arguments before it.
		using ArgSuggestions = std::function<std::vector<std::string>(const std::vector<std::string>& args)>;

		enum class Type : uint32
		{
			Unknown = 0,
			Bool,
			Int8,
			Int16,
			Int32,
			Int64,
			UInt8,
			UInt16,
			UInt32,
			UInt64,
			Float,
			Double,
			Function
		};
		inline static std::vector<Type> s_VariableTypes = { Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64, Type::UInt8, Type::UInt16, Type::UInt32, Type::UInt64, Type::Float, Type::Double };

		struct Variable
		{
			std::string	name	= "";
			Type		type	= Type::Unknown;
			Flags		flags	= Flag::NONE;
			void*		pVar	= nullptr;
			Func		func	= nullptr;
			Variable() = default;
			Variable(const std::string& name, Type type, Flags flags, void* pVar, Func func, const std::string& docs)
				: name(name), type(type), flags(flags), pVar(pVar), func(func), documentation(docs)
			{}

			std::vector<FuncArg::TypeFlags> searchableTypes;
			ArgSuggestions argSuggestions = nullptr;
			std::string documentation;
		};
	public:
		RS_NO_COPY_AND_MOVE(Console);
		~Console() = default;

		static Console* Get();

		void Init();
		void Release();

		template<typename T>
		bool AddVar(const std::string& name, T& var, Flags flags = Flag::NONE, const std::string& docs = "");
		
		template<typename T>
		bool AddVar(const std::string& name, T& var, const std::vector<FuncArg::TypeFlags>& searchableTypes, Flags flags = Flag::NONE, const std::string& docs = "");

		RS_BEGIN_BITFLAGS_U32(ValidateFuncArgsFlag)
			RS_BITFLAG(ArgCountMustMatch)
			RS_BITFLAG(TypeMatchOnly)
			RS_BITFLAG_COMBO(Strict, ArgCountMustMatch)
		RS_END_BITFLAGS();

		uint64 GetStateHash() const;

		/*
		* A function can only hold arguments of type unknown, int32, and float.
		*/
		bool AddFunction(const std::string& name, Func func, Flags flags = Flag::NONE, const std::string& docs = "");
		/*
		* searchableTypes: the first argument is the name of a command of one of these types, and those names are suggested.
		*/
		bool AddFunction(const std::string& name, Func func, const std::vector<FuncArg::TypeFlags>& searchableTypes, Flags flags = Flag::NONE, const std::string& docs = "");
		static bool ValidateFuncArgs(FuncArgs args, FuncArgs validArgs, ValidateFuncArgsFlags flags = ValidateFuncArgsFlag::NONE);

		/*
		* Sets what the console suggests for the arguments of a command that is already added. Called while the user types,
		* so it can return what exists right now. Suggestions with spaces are left out. Bool variables suggest true and
		* false without this. Other commands have no argument suggestions.
		*/
		bool SetArgSuggestions(const std::string& name, ArgSuggestions suggestions);
		// The same suggestions every time, only for the first argument.
		bool SetArgSuggestions(const std::string& name, const std::vector<std::string>& firstArgument);
		// What the console suggests for the last word of the line, best match first.
		std::vector<std::string> GetSuggestions(const std::string& line);

		bool RemoveVar(const std::string& name);

		// Names are not case sensitive.
		Variable* GetVariable(const std::string& name);
		std::vector<Variable> GetVariables() const;
		std::vector<Variable> GetVariables(const std::vector<Type>& includeList) const;

		// Runs a command line as if the user typed it. Command names are not case sensitive. Returns false if the command
		// was not found or failed (its error is printed to the console).
		bool ExecuteCommand(const std::string& cmd);

		// Does nothing if the console was already drawn this ImGui frame. The profiler overlay draws it inside its modal
		// popup (the only way it gets input there), before the application's own call.
		void Render();

		template<typename... Args>
		void Print(const std::string_view, Args&&...args);
		template<typename... Args>
		void Print(const ImVec4& color, const std::string_view, Args&&...args);

		void Print(const char* txt);
		void Print(const ImVec4& color, const char* txt);

		// Number of lines in the console log.
		size_t GetHistorySize() const { return m_History.size(); }

		// TODO: thread safe these?
		void Enable() { m_Enabled = true; }
		void Disable() { m_Enabled = false; }
		[[nodiscard]] bool IsEnabled() const { return m_Enabled; }

		static std::string VarTypeToString(Type type);
		static std::string VarValueToString(Type type, void* value);
		static Type StringToVarValue(Type type, const std::string& str, void* refValue, int _internal = 0);
		static Type StringToVarType(const std::string& str);

		enum class TypeInfo : uint32
		{
			NumInts = (uint32)Type::Int64 - (uint32)Type::Int8 + 1,
			NumUInts = (uint32)Type::UInt64 - (uint32)Type::UInt8 + 1,
			NumFloats = (uint32)Type::Float - (uint32)Type::Double + 1,
		};
		inline static bool IsTypeBool(Type type) { return type == Type::Bool; }
		inline static bool IsTypeInt(Type type) { return type >= Type::Int8 && type <= Type::Int64; }
		inline static bool IsTypeUInt(Type type) { return type >= Type::UInt8 && type <= Type::UInt64; }
		inline static bool IsTypeFloat(Type type) { return type >= Type::Float && type <= Type::Double; }
		inline static bool IsTypeFunction(Type type) { return type == Type::Function; }
		inline static bool IsOfSameType(Type a, Type b)
		{
			return a == b || (IsTypeBool(a) && IsTypeBool(b)) || (IsTypeInt(a) && IsTypeInt(b)) || (IsTypeUInt(a) && IsTypeUInt(b)) || (IsTypeFloat(a) && IsTypeFloat(b));
		}
		inline static bool IsTypeVariable(Type type) { return IsTypeBool(type) || IsTypeInt(type) || IsTypeUInt(type) || IsTypeFloat(type); }
		static int GetByteCountFromType(Type type);
		static FuncArg::TypeFlags TypeToFuncArgType(Type type)
		{
			FuncArg::TypeFlags types = FuncArg::TypeFlag::NONE;
			if (IsTypeBool(type)) types |= FuncArg::TypeFlag::Bool;
			if (IsTypeInt(type) || IsTypeUInt(type)) types |= FuncArg::TypeFlag::Int;
			if (IsTypeFloat(type)) types |= FuncArg::TypeFlag::Float;
			if (type == Type::Function) types |= FuncArg::TypeFlag::Function;
			return types;
		}
	private:
		Console() = default;

		struct Line
		{
			std::string str;
			ImVec4		color = { 1.0f, 1.0f, 1.0f, 1.0f };
		};

		// A position in the log: line index and byte offset in that line.
		struct TextPos
		{
			int32 line = 0;
			int32 col = 0;
			bool operator==(const TextPos& o) const { return line == o.line && col == o.col; }
			bool operator<(const TextPos& o) const { return line < o.line || (line == o.line && col < o.col); }
		};

		void RenderLog();
		void RenderInput();
		void SelectAllLog();
		void ClearLogSelection();
		void CopyLogSelection() const;
		std::string GetLogSelectionText() const;

		using VariableMap = std::unordered_map<std::string, Variable>;
		static std::string ToKey(const std::string& name); // The map key of a name: lower case.
		VariableMap::iterator FindVar(const std::string& name);

		void RegisterRemoteCommands();

		bool AddVarInternal(const std::string& name, const Variable& var);

		inline static int InputTextCallback(ImGuiInputTextCallbackData* data)
		{
			Console*pConsole = (Console*)data->UserData;
			return pConsole->HandleInputText(data);
		}

		int HandleInputText(ImGuiInputTextCallbackData* data);

		struct MatchedSearchItem
		{
			int32 matchedCount = -1;
			int32 startIndex = -1;
			std::string fullLine;
			std::vector<Line> parts;
		};
		struct Suggestions
		{
			uint32 wordStart = 0; // Where the word that is typed starts in the line.
			std::vector<MatchedSearchItem> matches;
		};
		Suggestions FindSuggestions(const std::string& line);
		std::vector<std::string> GetArgCandidates(const Variable& var, const std::vector<std::string>& args, bool& outAreCommands);
		void Search(const std::string& searchableLine, const std::vector<std::string>& searchStrings, std::vector<MatchedSearchItem>& refIntermediateMatchedList);
		bool SearchSinglePart(const std::string& searchWord, const std::string& searchableLine, int& outMatchedCount, int& outStartIndex);

		std::string PerformSearchCompletion();

		void UpdateStateHash(const Variable& var);

	private:
		std::mutex m_VariablesMutex;
		VariableMap m_VariablesMap; // Key: the lower case name (see ToKey). Variable::name keeps the registered case.

		std::vector<Line> m_History; // All history of prints to the console.
		std::vector<std::string> m_CommandHistory; // All history of command executions to the console.

		uint32		m_CurrentWordStartPos = 0; // The word the matches replace.
		std::vector<std::string> m_SearchableItems; // All searchable commands are here.
		std::vector<MatchedSearchItem> m_MatchedSearchList; // Items that were matched with when searched.

		bool	m_Initialized = false;
		bool	m_Enabled = false;
		int32	m_LastRenderedFrame = -1; // ImGui frame.
		bool	m_ScrollToBottom = false; // Set when a command runs: the history view jumps to the newest line.
		char	m_InputBuf[512];

		// Log selection. While the log has a selection it has the keyboard (Ctrl+C, Ctrl+A); typing goes back to the input line.
		TextPos	m_SelAnchor;
		TextPos	m_SelEnd;
		bool	m_HasSelection = false;
		bool	m_Selecting = false; // Mouse held after a click in the log.
		bool	m_LogFocused = false;

		// Input line. Its cursor and selection are kept while it is not focused: refocusing it would otherwise select all of its text.
		int32	m_InputCursor = 0;
		int32	m_InputSelStart = 0;
		int32	m_InputSelEnd = 0;
		bool	m_RestoreInputCursor = false;
		bool	m_InputEditedByCallback = false;
		std::string m_PendingInputChars; // Typed while the log had the keyboard; inserted when the input line has it again.

		int32	m_CurrentCmdHistoryIndexOffset = -1;
		float	m_DisplayHeightRatio = 0.25f;
		float	m_Opacity = 0.75f;
		uint32	m_SearchPopupMaxDisplayCount = 5;
		uint32	m_CurrentMatchedVarIndex = UINT32_MAX;

		uint64	m_StateHash = 0xdeadbeef;
	};

	template<typename T>
	inline bool Console::AddVar(const std::string& name, T& var, Console::Flags flags, const std::string& docs)
	{
		return AddVarInternal(name, Variable(name, Type::Unknown, flags, &var, nullptr, docs));
	}

	template<typename T>
	inline bool Console::AddVar(const std::string& name, T& var, const std::vector<FuncArg::TypeFlags>& searchableTypes, Flags flags, const std::string& docs)
	{
		Variable varObj(name, Type::Unknown, flags, &var, nullptr, docs);
		varObj.searchableTypes = searchableTypes;
		return AddVarInternal(name, varObj);
	}

	template<typename... Args>
	inline void Console::Print(const std::string_view format, Args&&...args)
	{
		const std::string str = std::vformat(format, std::make_format_args(std::forward<Args>(args)...));
		Print(str.c_str());
	}

	template<typename... Args>
	inline void Console::Print(const ImVec4& color, const std::string_view format, Args&&...args)
	{
		const std::string str = std::vformat(format, std::make_format_args(std::forward<Args&>(args)...));
		Print(color, str.c_str());
	}

#define RS_ADD_VAR(type, enumType) \
	template<>	\
	inline bool Console::AddVar(const std::string& name, type& var, Console::Flags flags, const std::string& docs) \
	{ \
		return AddVarInternal(name, Variable( name, enumType, flags, &var, nullptr, docs)); \
	}; \
	template<>	\
	inline bool Console::AddVar(const std::string& name, type& var, const std::vector<FuncArg::TypeFlags>& searchableTypes, Console::Flags flags, const std::string& docs) \
	{ \
		Variable varObj(name, enumType, flags, &var, nullptr, docs); \
		varObj.searchableTypes = searchableTypes; \
		return AddVarInternal(name, varObj); \
	};

	RS_ADD_VAR(bool, Console::Type::Bool);
	RS_ADD_VAR(int8, Console::Type::Int8);
	RS_ADD_VAR(int16, Console::Type::Int16);
	RS_ADD_VAR(int32, Console::Type::Int32);
	RS_ADD_VAR(int64, Console::Type::Int64);
	RS_ADD_VAR(uint8, Console::Type::UInt8);
	RS_ADD_VAR(uint16, Console::Type::UInt16);
	RS_ADD_VAR(uint32, Console::Type::UInt32);
	RS_ADD_VAR(uint64, Console::Type::UInt64);
	RS_ADD_VAR(float, Console::Type::Float);
	RS_ADD_VAR(double, Console::Type::Double);

#undef RS_ADD_VAR

}

// Example usage: RS_ADD_GLOBAL_CONSOLE_VAR(bool, "Canvas.debug1", g_Debug1, false, "A debug var");
#define RS_ADD_GLOBAL_CONSOLE_VAR(type, name, var, defaultValue, docs) static inline type var = defaultValue; \
	class CONCAT(_RSGlobalConsoleVar,var) \
	{ \
	public: \
		CONCAT(_RSGlobalConsoleVar, var)() \
		{ \
			RS::Console::Get()->AddVar<type>(name, var, RS::Console::Flag::NONE, docs); \
		}\
	}; \
	static inline CONCAT(_RSGlobalConsoleVar, var) CONCAT(g_RSGlobalConsoleVar, var) = CONCAT(_RSGlobalConsoleVar, var)();

// Example usage: RS_ADD_GLOBAL_READONLY_CONSOLE_VAR(bool, "Canvas.debug1", g_Debug1, false, "A debug var");
#define RS_ADD_GLOBAL_READONLY_CONSOLE_VAR(type, name, var, defaultValue, docs) static inline type var = defaultValue; \
	class CONCAT(_RSGlobalRConsoleVar,var) \
	{ \
	public: \
		CONCAT(_RSGlobalRConsoleVar, var)() \
		{ \
			RS::Console::Get()->AddVar<type>(name, var, RS::Console::Flag::ReadOnly, docs); \
		}\
	}; \
	static inline CONCAT(_RSGlobalRConsoleVar, var) CONCAT(g_RSGlobalRConsoleVar, var) = CONCAT(_RSGlobalRConsoleVar, var)();