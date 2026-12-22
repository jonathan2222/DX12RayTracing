#pragma once

#include "EditorWindow.h"
#include "ECS/Entity.h"
#include "Scene/Level.h"

namespace RSE
{
	/*
		The open level as trees: one per layer, with the entities nested by parent.

		- Click to select. Ctrl + click selects more, or one less, and Shift + click everything up to there. All that are
		  selected are dragged together.
		- Drag an entity onto another entity to make it a child, onto a layer to make it a root of that
		  layer, onto an entity reference in Properties to refer to it, and drag a layer onto another layer to reorder the
		  layers. An entity is selected when the button is released, so dragging it leaves Properties as it is.
		- Right-click for adding, copying, reordering and deleting. The keys for that work when the window has focus.
		- The eye and lock buttons hide a layer or stop it from being picked in the canvas.
		- Prefab instances are in another color. What belongs to the prefab cannot be moved, only what was added to it.
	*/
	class Hierarchy : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Hierarchy";

		Hierarchy(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// Undo history: the filter.
		virtual nlohmann::json GetHistoryState() const override { return { {"filter", m_Filter} }; }
		virtual void SetHistoryState(const nlohmann::json& state) override { m_Filter = state.value("filter", std::string()); }
		virtual std::string DescribeHistoryChange(const nlohmann::json&, const nlohmann::json& after) const override
		{
			const std::string filter = after.value("filter", std::string());
			return filter.empty() ? "Clear hierarchy filter" : "Filter hierarchy by '" + filter + "'";
		}

	protected:
		virtual void Render() override;

	private:
		void DrawLayer(RS::Level& level, const RS::Layer& layer, int32 layerIndex);
		void DrawEntity(RS::Level& level, RS::ECS::Entity entity);
		void DrawEntityContextMenu(RS::Level& level, RS::ECS::Entity entity);
		bool MatchesFilter(const RS::Level& level, RS::ECS::Entity entity) const;

	private:
		std::string	m_Filter;
		void SelectRange(RS::Level& level, RS::ECS::Entity to);

		RS::ECS::Entity m_PressedEntity;		// Selected when the button is released on it.
		RS::ECS::Entity m_RangeEnd;				// Shift was held: selected when all rows are known.
		RS::EntityId m_RangeStart = RS::InvalidEntityId;	// What was clicked last without Shift.
		std::vector<RS::ECS::Entity> m_Rows;	// Those that are shown, from the top.
		uint64		m_SeenSelectionVersion = 0;
		bool		m_RevealSelection = false;	// Open the parents of a newly selected entity and scroll to it.
	};
}
