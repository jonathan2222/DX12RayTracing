#include "PreCompiled.h"
#include "Game1Module.h"

#include "Components.h"
#include "Scene/ComponentReflection.h"

namespace Game1
{
	namespace
	{
		class Module final : public RS::GameModule
		{
		public:
			const char* GetName() const override { return "Game1"; }

			void RegisterComponents() override
			{
				RS::ComponentReflection::Register<PlayerComponent>("Player")
					.Field("Speed", &PlayerComponent::speed)
					.Field("Max Health", &PlayerComponent::maxHealth, RS::FieldHint::None, 1.f);
			}
		};
	}

	RS::GameModule& GetModule()
	{
		static Module s_Module;
		return s_Module;
	}
}
