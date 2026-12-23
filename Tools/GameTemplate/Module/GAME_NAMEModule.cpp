#include "PreCompiled.h"
#include "GAME_NAMEModule.h"

#include "Components.h"
#include "Scene/ComponentReflection.h"
#include "Scene/SystemRegistry.h"
#include "Systems.h"

namespace GAME_NAME
{
	namespace
	{
		class Module final : public RS::GameModule
		{
		public:
			const char* GetName() const override { return "GAME_NAME"; }

			// What the editor shows of the components, and what is saved in a level.
			void RegisterComponents() override
			{
				using RS::ComponentReflection;
				using RS::FieldHint;
				ComponentReflection::Register<PlayerComponent>("Player")
					.Field("Speed", &PlayerComponent::speed, FieldHint::None, 1.f).Range(0.f).Tooltip("World units per second.");
			}

			// They run in every level.
			void RegisterSystems() override
			{
				RS::SystemRegistry::Register<PlayerSystem>();
			}
		};
	}

	RS::GameModule& GetModule()
	{
		static Module s_Module;
		return s_Module;
	}
}
