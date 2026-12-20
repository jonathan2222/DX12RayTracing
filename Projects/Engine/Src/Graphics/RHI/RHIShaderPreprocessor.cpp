#include "PreCompiled.h"
#include "Graphics/RHI/RHIShaderPreprocessor.h"

#include <array>
#include <cctype>

namespace RS::RHI
{
	namespace
	{
		SamplerDesc MakeSampler(SamplerDesc::Filter filter, SamplerDesc::AddressMode address)
		{
			SamplerDesc desc;
			desc.minFilter = desc.magFilter = desc.mipFilter = filter;
			desc.addressU = desc.addressV = desc.addressW = address;
			return desc;
		}

		const std::array<BindlessSampler, 6>& GetSamplerTable()
		{
			using F = SamplerDesc::Filter;
			using A = SamplerDesc::AddressMode;
			static const std::array<BindlessSampler, 6> s_Samplers =
			{ {
				{ "PointClampSampler",			MakeSampler(F::Point, A::Clamp), 0 },
				{ "PointWrapSampler",			MakeSampler(F::Point, A::Wrap), 1 },
				{ "LinearClampSampler",			MakeSampler(F::Linear, A::Clamp), 2 },
				{ "LinearWrapSampler",			MakeSampler(F::Linear, A::Wrap), 3 },
				{ "AnisotropicClampSampler",	MakeSampler(F::Anisotropic, A::Clamp), 4 },
				{ "AnisotropicWrapSampler",		MakeSampler(F::Anisotropic, A::Wrap), 5 },
			} };
			return s_Samplers;
		}

		bool IsIdentChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

		std::string_view Trim(std::string_view s)
		{
			while (!s.empty() && std::isspace((unsigned char)s.front())) s.remove_prefix(1);
			while (!s.empty() && std::isspace((unsigned char)s.back())) s.remove_suffix(1);
			return s;
		}

		// A copy of the source where comments, strings and preprocessor lines are replaced with spaces (newlines are kept),
		// so the parser only sees code and the positions and line numbers stay the same.
		std::string MaskNonCode(std::string_view source)
		{
			std::string code(source);
			enum class State { Code, LineComment, BlockComment, String, Directive } state = State::Code;
			bool lineStart = true;
			for (size_t i = 0; i < code.size(); ++i)
			{
				const char c = code[i];
				const char next = i + 1 < code.size() ? code[i + 1] : '\0';
				switch (state)
				{
				case State::Code:
					if (c == '/' && next == '/') { state = State::LineComment; code[i] = ' '; }
					else if (c == '/' && next == '*') { state = State::BlockComment; code[i] = ' '; code[++i] = ' '; }
					else if (c == '"') { state = State::String; code[i] = ' '; }
					else if (c == '#' && lineStart) { state = State::Directive; code[i] = ' '; }
					break;
				case State::LineComment:
				case State::Directive:
					if (c == '\n')
					{
						// A directive continues on the next line after a backslash.
						if (state == State::Directive && i > 0 && (source[i - 1] == '\\' || (source[i - 1] == '\r' && i > 1 && source[i - 2] == '\\')))
							break;
						state = State::Code;
					}
					else
						code[i] = ' ';
					break;
				case State::BlockComment:
					if (c == '*' && next == '/') { state = State::Code; code[i] = ' '; code[++i] = ' '; }
					else if (c != '\n') code[i] = ' ';
					break;
				case State::String:
					if (c == '\\' && next != '\n') { code[i] = ' '; code[++i] = ' '; }
					else if (c == '"') { state = State::Code; code[i] = ' '; }
					else if (c != '\n') code[i] = ' ';
					break;
				}

				if (c == '\n')
					lineStart = true;
				else if (!std::isspace((unsigned char)c))
					lineStart = false;
			}
			return code;
		}

		uint32 LineOf(std::string_view text, size_t pos)
		{
			return 1 + (uint32)std::count(text.begin(), text.begin() + std::min(pos, text.size()), '\n');
		}

		size_t SkipSpace(std::string_view code, size_t pos)
		{
			while (pos < code.size() && std::isspace((unsigned char)code[pos]))
				pos++;
			return pos;
		}

		size_t ReadIdentifier(std::string_view code, size_t pos, std::string_view& identifier)
		{
			const size_t start = pos;
			if (pos < code.size() && (std::isalpha((unsigned char)code[pos]) || code[pos] == '_'))
				while (pos < code.size() && IsIdentChar(code[pos]))
					pos++;
			identifier = code.substr(start, pos - start);
			return pos;
		}

		std::string ToLinePath(const std::string& path)
		{
			std::string result = path;
			std::replace(result.begin(), result.end(), '\\', '/');
			return result;
		}

		struct BlockDecl
		{
			std::string type;
			std::string name;
			uint32 line = 0;
		};

		struct ParsedBlock
		{
			bool found = false;
			std::string name;
			uint32 line = 0;
			size_t begin = 0;	// Position of the 'bindings' keyword.
			size_t end = 0;		// Position after the closing brace (and an optional ';').
			std::vector<BlockDecl> decls;
		};

		bool ParseBindingsBlock(std::string_view source, std::string_view code, const std::string& path, ParsedBlock& block, std::string& error)
		{
			auto Fail = [&](size_t pos, const std::string& message)
				{
					error += std::format("{}({}): error: {}\n", path, LineOf(source, pos), message);
					return false;
				};

			constexpr std::string_view keyword = "bindings";
			size_t searchPos = 0;
			while (true)
			{
				const size_t pos = code.find(keyword, searchPos);
				if (pos == std::string_view::npos)
					return true;
				searchPos = pos + keyword.size();

				const bool startsToken = pos == 0 || !IsIdentChar(code[pos - 1]);
				const bool endsToken = searchPos >= code.size() || !IsIdentChar(code[searchPos]);
				if (!startsToken || !endsToken)
					continue;

				// bindings <Name> {
				std::string_view name;
				size_t cursor = ReadIdentifier(code, SkipSpace(code, searchPos), name);
				cursor = SkipSpace(code, cursor);
				if (name.empty() || cursor >= code.size() || code[cursor] != '{')
					continue; // 'bindings' used as a normal identifier.

				if (block.found)
					return Fail(pos, std::format("a second bindings block '{}'. A shader can only have one (the first is '{}' on line {}).", name, block.name, block.line));

				block.found = true;
				block.name = std::string(name);
				block.line = LineOf(source, pos);
				block.begin = pos;

				const size_t bodyStart = cursor + 1;
				const size_t bodyEnd = code.find('}', bodyStart);
				if (bodyEnd == std::string_view::npos)
					return Fail(pos, std::format("the bindings block '{}' has no closing '}}'.", name));

				size_t declStart = bodyStart;
				for (size_t i = bodyStart; i <= bodyEnd; ++i)
				{
					if (i < bodyEnd && code[i] == '{')
						return Fail(i, "unexpected '{' in the bindings block. Only declarations like 'Texture2D<float4> name;' are allowed.");
					if (i < bodyEnd && code[i] != ';')
						continue;

					std::string_view decl = Trim(code.substr(declStart, i - declStart));
					const size_t declPos = declStart + (code.substr(declStart).find_first_not_of(" \t\r\n"));
					declStart = i + 1;
					if (decl.empty())
						continue;
					if (i == bodyEnd)
						return Fail(declPos, std::format("missing ';' after '{}' in the bindings block.", decl));
					if (decl.find(':') != std::string_view::npos)
						return Fail(declPos, std::format("'{}': do not give registers in a bindings block, the engine assigns them.", decl));
					if (decl.find('[') != std::string_view::npos)
						return Fail(declPos, std::format("'{}': arrays are not supported in a bindings block.", decl));

					size_t nameStart = decl.size();
					while (nameStart > 0 && IsIdentChar(decl[nameStart - 1]))
						nameStart--;
					const std::string_view declName = decl.substr(nameStart);
					const std::string_view declType = Trim(decl.substr(0, nameStart));
					if (declName.empty() || declType.empty() || std::isdigit((unsigned char)declName[0]))
						return Fail(declPos, std::format("'{}' is not a declaration like 'Texture2D<float4> name;'.", decl));

					for (const BlockDecl& other : block.decls)
						if (other.name == declName)
							return Fail(declPos, std::format("'{}' is declared twice in the bindings block (first on line {}).", declName, other.line));

					// Collapse the white space in the type ("RWTexture2D< float4 >" works too).
					std::string type;
					for (char c : declType)
						if (!std::isspace((unsigned char)c))
							type += c;
						else if (!type.empty() && type.back() != ' ')
							type += ' ';

					block.decls.push_back({ type, std::string(declName), LineOf(source, declPos) });
				}

				block.end = bodyEnd + 1;
				const size_t afterBrace = SkipSpace(code, block.end);
				if (afterBrace < code.size() && code[afterBrace] == ';')
					block.end = afterBrace + 1;
				searchPos = block.end;
			}
		}

		bool IsWritableType(std::string_view type)
		{
			return type.starts_with("RW") || type.starts_with("RasterizerOrdered") || type.starts_with("Append") || type.starts_with("Consume")
				|| type.starts_with("globallycoherent");
		}

		std::string DefaultType(ShaderBindingKind kind)
		{
			switch (kind)
			{
			case ShaderBindingKind::Buffer:		return "ByteAddressBuffer";
			case ShaderBindingKind::RWBuffer:	return "RWByteAddressBuffer";
			case ShaderBindingKind::Texture:	return "Texture2D<float4>";
			case ShaderBindingKind::RWTexture:	return "RWTexture2D<float4>";
			case ShaderBindingKind::AccelerationStructure:	return "RaytracingAccelerationStructure";
			default:							return "uint";
			}
		}

		// Checks that the HLSL type fits the C++ binding kind. Returns an error message, or an empty string.
		std::string CheckType(const BlockDecl& decl, const ShaderBindingEntry& entry, const std::string& layoutName)
		{
			if (!IsResource(entry.kind))
				return std::format("'{}' is a {} in the C++ struct '{}' and is declared there. Only resources go in the bindings block.",
					decl.name, entry.kind == ShaderBindingKind::Scalar ? "scalar" : "constant", layoutName);

			const bool isAccelerationStructure = decl.type == "RaytracingAccelerationStructure";
			if (isAccelerationStructure != (entry.kind == ShaderBindingKind::AccelerationStructure))
				return isAccelerationStructure
					? std::format("'{} {}' needs RSE_ACCELERATION_STRUCTURE_BINDING in the C++ struct '{}'.", decl.type, decl.name, layoutName)
					: std::format("'{} {}' is declared with RSE_ACCELERATION_STRUCTURE_BINDING in the C++ struct '{}', so its type must be RaytracingAccelerationStructure.", decl.type, decl.name, layoutName);
			if (isAccelerationStructure)
				return {};

			const bool isTexture = decl.type.find("Texture") != std::string::npos;
			const bool isBuffer = !isTexture && decl.type.find("Buffer") != std::string::npos;
			if (!isTexture && !isBuffer)
				return std::format("'{} {}': the type must be a buffer or a texture (samplers are not bound here, use the engine samplers like LinearClampSampler).", decl.type, decl.name);

			const char* pMacro = nullptr;
			switch (entry.kind)
			{
			case ShaderBindingKind::Buffer:		pMacro = "RSE_BUFFER_BINDING"; break;
			case ShaderBindingKind::RWBuffer:	pMacro = "RSE_BUFFER_RW_BINDING"; break;
			case ShaderBindingKind::Texture:	pMacro = "RSE_TEXTURE_BINDING"; break;
			default:							pMacro = "RSE_TEXTURE_RW_BINDING"; break;
			}

			if (isTexture != IsTexture(entry.kind))
				return std::format("'{} {}' is a {} but the C++ struct '{}' declares it with {}.", decl.type, decl.name,
					isTexture ? "texture" : "buffer", layoutName, pMacro);
			if (IsWritableType(decl.type) != IsWritable(entry.kind))
				return std::format("'{} {}' is {} but the C++ struct '{}' declares it with {}.", decl.type, decl.name,
					IsWritableType(decl.type) ? "read/write" : "read only", layoutName, pMacro);
			return {};
		}
	}

	bool ShaderPreprocessor::IsRShaderPath(std::string_view path)
	{
		return path.ends_with(Extension);
	}

	std::span<const BindlessSampler> ShaderPreprocessor::GetSamplers()
	{
		return GetSamplerTable();
	}

	bool ShaderPreprocessor::Process(std::string_view source, const std::string& path, const ShaderBindingLayout* pLayout,
		std::string& output, std::string& error)
	{
		output.clear();
		error.clear();

		const std::string code = MaskNonCode(source);
		ParsedBlock block;
		if (!ParseBindingsBlock(source, code, path, block, error))
			return false;

		if (block.found && !pLayout)
		{
			error += std::format("{}({}): error: the shader declares 'bindings {}' but ShaderDesc::bindings is not set. "
				"Set it to &RHI::ShaderBindingLayout::Get<{}>().\n", path, block.line, block.name, block.name);
			return false;
		}
		if (block.found && block.name != pLayout->GetName())
		{
			error += std::format("{}({}): error: the shader declares 'bindings {}' but is compiled with the C++ struct '{}'.\n",
				path, block.line, block.name, pLayout->GetName());
			return false;
		}

		// Types of the resources, from the block or the defaults.
		std::vector<std::string> resourceTypes;
		if (pLayout)
		{
			for (const BlockDecl& decl : block.decls)
			{
				const ShaderBindingEntry* pEntry = pLayout->Find(decl.name);
				if (!pEntry)
				{
					error += std::format("{}({}): error: '{}' is not in the C++ struct '{}'. Add it there with an RSE_*_BINDING macro.\n",
						path, decl.line, decl.name, pLayout->GetName());
					continue;
				}
				const std::string typeError = CheckType(decl, *pEntry, pLayout->GetName());
				if (!typeError.empty())
					error += std::format("{}({}): error: {}\n", path, decl.line, typeError);
			}
			if (!error.empty())
				return false;

			for (const ShaderBindingEntry& entry : pLayout->GetEntries())
			{
				if (!IsResource(entry.kind))
					continue;
				auto it = std::find_if(block.decls.begin(), block.decls.end(), [&](const BlockDecl& decl) { return decl.name == entry.name; });
				resourceTypes.push_back(it != block.decls.end() ? it->type : DefaultType(entry.kind));
			}
		}

		const std::string linePath = ToLinePath(path);

		// Top of the file: samplers, constants and the constant buffer.
		output += std::format("// Generated by the engine from '{}'. Edit the .rshader file instead.\n", linePath);
		output += "#line 1 \"<rshader generated>\"\n";
		for (const BindlessSampler& sampler : GetSamplers())
			output += std::format("SamplerState {} : register(s{}, space0);\n", sampler.pName, sampler.shaderRegister);
		if (pLayout)
			output += pLayout->GenerateHLSLDeclarations();

		// The resource accessors. Placed where the block was, or at the top when there is no block.
		std::string accessors;
		if (pLayout)
		{
			uint32 resourceIndex = 0;
			for (const ShaderBindingEntry& entry : pLayout->GetEntries())
			{
				if (!IsResource(entry.kind))
					continue;
				const std::string& type = resourceTypes[resourceIndex++];
				accessors += std::format("{0} RS_Get_{1}() {{ {0} resource = ResourceDescriptorHeap[RS_Index_{1}]; return resource; }}\n", type, entry.name);
				accessors += std::format("#define {0} RS_Get_{0}()\n", entry.name);
			}
		}

		if (!block.found)
		{
			output += accessors;
			output += std::format("#line 1 \"{}\"\n", linePath);
			output += source;
		}
		else
		{
			output += std::format("#line 1 \"{}\"\n", linePath);
			output += source.substr(0, block.begin);
			output += std::format("\n#line {} \"<rshader bindings {}>\"\n", block.line, block.name);
			output += accessors;
			output += std::format("#line {} \"{}\"\n", LineOf(source, block.end), linePath);
			// Keep the column of the code after the block.
			const size_t lineStart = source.rfind('\n', block.end == 0 ? 0 : block.end - 1);
			const size_t column = block.end - (lineStart == std::string_view::npos ? 0 : lineStart + 1);
			output += std::string(column, ' ');
			output += source.substr(block.end);
		}
		return true;
	}
}
