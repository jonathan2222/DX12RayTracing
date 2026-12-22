#pragma once

#include "EditorWindow.h"
#include "Physics/CollisionLayers.h"

#include <string>
#include <vector>

namespace RSE
{
	/*
		The project's collision layers (Physics/CollisionLayers.h): add, rename and remove them, and choose which collide.
		While the level plays it also shows how many bodies there are. Changes are used and saved at once ("Physics.json"),
		and can be undone.
	*/
	class PhysicsWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Physics";

		PhysicsWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// Undo history: the layers.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;
		virtual bool IsHistoryStateOfLevel() const override { return false; }

	protected:
		virtual void Render() override;

	private:
		void DrawStats() const;
		void DrawLayers(std::vector<RS::CollisionLayer>& layers);
		void DrawName(std::vector<RS::CollisionLayer>& layers, size_t index);

	private:
		static constexpr size_t None = ~size_t(0);

		size_t		m_RenamedLayer = None;
		std::string	m_NewName;
	};
}
