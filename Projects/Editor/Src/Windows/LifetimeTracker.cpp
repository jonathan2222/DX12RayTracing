#include "PreCompiled.h"
#include "LifetimeTracker.h"

#include "Graphics/RHI/RHI.h"
#include "Utils/Utils.h"

void RSE::LifetimeTracker::Render()
{
	if (ImGui::Begin(m_Name.c_str()))
	{
		// Device information
		if (RS::RHI::Device::IsCreated())
		{
			const RS::RHI::DeviceCapabilities& caps = RS::RHI::GetDevice()->GetCapabilities();
			ImGui::Text("API: %s (%s)", caps.apiName.c_str(), caps.featureLevel.c_str());
			ImGui::Text("Adapter: %s (%llu MB)", caps.adapterName.c_str(), (unsigned long long)(caps.dedicatedVideoMemory / (1024ull * 1024ull)));
			ImGui::Text("Raytracing: %s, Mesh shaders: %s, VRS: %s",
				caps.supportsRaytracing ? "yes" : "no", caps.supportsMeshShaders ? "yes" : "no", caps.supportsVariableRateShading ? "yes" : "no");
		}

		// Live resources
		std::vector<RS::RHI::ResourceTracker::Entry> entries = RS::RHI::ResourceTracker::GetSnapshot();
		std::string header = std::format("Live resources ({})###Resources", entries.size());
		bool open = ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen);

		static ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_ScrollY;
		if (open && ImGui::BeginTable("ResourceTable", 4, flags, ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 12)))
		{
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("ID");
			ImGui::TableSetupColumn("Type");
			ImGui::TableSetupColumn("Name");
			ImGui::TableSetupColumn("Alive Time (s)");
			ImGui::TableHeadersRow();

			const uint64 nowMs = RS::RHI::ResourceTracker::GetTimeMs();
			ImGuiListClipper clipper;
			clipper.Begin((int)entries.size());
			while (clipper.Step())
			{
				for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
				{
					const RS::RHI::ResourceTracker::Entry& entry = entries[row];
					ImGui::TableNextColumn();
					ImGui::Text("%llu", (unsigned long long)entry.id);
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(entry.type == RS::RHI::ResourceType::Buffer ? "Buffer" : "Texture");
					ImGui::TableNextColumn();
					ImGui::TextUnformatted(entry.name.c_str());
					ImGui::TableNextColumn();
					ImGui::Text("%.1f", (nowMs - entry.creationTimeMs) / 1000.0);
				}
			}
			ImGui::EndTable();
		}
	}
	ImGui::End();
}
