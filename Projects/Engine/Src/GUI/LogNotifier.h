#pragma once

#include "GUI/ImGuiNotify.h"

// Toasts for developers. They compile out in Production, where a game does not draw toasts. For a toast that every
// configuration should show, call ImGui::InsertNotification.
#ifdef RS_CONFIG_DEVELOPMENT
#define RS_NOTIFY_DETAILED(type, ...) ImGui::InsertNotification(ImGuiToast{ type, __VA_ARGS__ })
#define RS_NOTIFY_INFO(...) RS_NOTIFY_DETAILED(ImGuiToastType_Info, __VA_ARGS__)
#define RS_NOTIFY_SUCCESS(...) RS_NOTIFY_DETAILED(ImGuiToastType_Success, __VA_ARGS__)
#define RS_NOTIFY_WARNING(...) RS_NOTIFY_DETAILED(ImGuiToastType_Warning, __VA_ARGS__)
#define RS_NOTIFY_ERROR(...) RS_NOTIFY_DETAILED(ImGuiToastType_Error, __VA_ARGS__)
#define RS_NOTIFY_CRITICAL(...) RS_NOTIFY_DETAILED(ImGuiToastType_Critical, __VA_ARGS__)
#define RS_NOTIFY_DEBUG(...) RS_NOTIFY_DETAILED(ImGuiToastType_Debug, __VA_ARGS__)
#else
#define RS_NOTIFY_DETAILED(type, ...) ((void)0)
#define RS_NOTIFY_INFO(...) ((void)0)
#define RS_NOTIFY_SUCCESS(...) ((void)0)
#define RS_NOTIFY_WARNING(...) ((void)0)
#define RS_NOTIFY_ERROR(...) ((void)0)
#define RS_NOTIFY_CRITICAL(...) ((void)0)
#define RS_NOTIFY_DEBUG(...) ((void)0)
#endif