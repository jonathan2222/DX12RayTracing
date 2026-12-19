#pragma once

/*
	RHI = Render Hardware Interface.

	Everything in Graphics/RHI is graphics API agnostic. No header in this folder may include or use
	any API specific type (D3D12, DXGI, Vulkan, Windows handles...). Backends live in their own folders
	(DX12/RHI for Direct3D 12) and implement the abstract classes declared here.

	Conventions:
	- Objects are created through RHI::Device and returned as Ref<T> (std::shared_ptr). The backend keeps the GPU
	  memory alive until the GPU is done with it, so it is always safe to drop a Ref.
	- Every public function validates its input. Recoverable errors are logged with RS_RHI_LOG_ERROR and the call is
	  ignored (or returns nullptr/false). Errors that leave the renderer in a broken state use RS_RHI_ASSERT, which logs
	  as critical and then asserts.
*/

#include "Types.h"
#include <memory>
#include <string>
#include <vector>
#include <type_traits>

namespace RS::RHI
{
	template<typename T>
	using Ref = std::shared_ptr<T>;

	enum class GraphicsAPI : uint32
	{
		Unknown = 0,
		DX12,
		Vulkan, // Reserved for a future backend.
	};

	const char* ToString(GraphicsAPI api);
}

// ---------------------------------------------------- Logging ----------------------------------------------------
// All RHI messages are prefixed with [RHI] such that they are easy to filter in the log.
#define RS_RHI_LOG_DEBUG(fmt, ...)		RS_LOG_DEBUG("[RHI] " fmt, ## __VA_ARGS__)
#define RS_RHI_LOG_INFO(fmt, ...)		RS_LOG_INFO("[RHI] " fmt, ## __VA_ARGS__)
#define RS_RHI_LOG_WARNING(fmt, ...)	RS_LOG_WARNING("[RHI] " fmt, ## __VA_ARGS__)
#define RS_RHI_LOG_ERROR(fmt, ...)		RS_LOG_ERROR("[RHI] " fmt, ## __VA_ARGS__)

// Fatal error: logs as critical, flushes the log and asserts.
#define RS_RHI_ASSERT(cond, fmt, ...)	RS_ASSERT(cond, "[RHI] " fmt, ## __VA_ARGS__)

// Recoverable error: if 'cond' is false, log an error and return 'retVal' from the calling function.
// Use RS_RHI_VERIFY_VOID in functions returning void.
#define RS_RHI_VERIFY(cond, retVal, fmt, ...)				\
	do {													\
		if (!(cond)) {										\
			RS_RHI_LOG_ERROR(fmt, ## __VA_ARGS__);			\
			return retVal;									\
		}													\
	} while (0)
#define RS_RHI_VERIFY_VOID(cond, fmt, ...)					\
	do {													\
		if (!(cond)) {										\
			RS_RHI_LOG_ERROR(fmt, ## __VA_ARGS__);			\
			return;											\
		}													\
	} while (0)

// ------------------------------------------------ Flag enum helpers ------------------------------------------------
// Adds the bitwise operators to an 'enum class' such that it can be used as a set of flags.
#define RS_RHI_FLAG_OPERATORS(EnumType)																												\
	inline constexpr EnumType operator|(EnumType a, EnumType b) { using U = std::underlying_type_t<EnumType>; return (EnumType)((U)a | (U)b); }	\
	inline constexpr EnumType operator&(EnumType a, EnumType b) { using U = std::underlying_type_t<EnumType>; return (EnumType)((U)a & (U)b); }	\
	inline constexpr EnumType operator~(EnumType a) { using U = std::underlying_type_t<EnumType>; return (EnumType)(~(U)a); }					\
	inline constexpr EnumType& operator|=(EnumType& a, EnumType b) { a = a | b; return a; }													\
	inline constexpr EnumType& operator&=(EnumType& a, EnumType b) { a = a & b; return a; }													\
	inline constexpr bool HasAnyFlag(EnumType value, EnumType flags) { using U = std::underlying_type_t<EnumType>; return ((U)value & (U)flags) != 0; } \
	inline constexpr bool HasAllFlags(EnumType value, EnumType flags) { using U = std::underlying_type_t<EnumType>; return ((U)value & (U)flags) == (U)flags; }
