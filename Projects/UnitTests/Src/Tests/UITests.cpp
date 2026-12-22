#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Render/FontCache.h"
#include "Render/Renderer.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRenderer.h"
#include "Scene/UI.h"
#include "Scene/UISystem.h"

#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	constexpr float Step = 1.f / 60.f;

	void CheckNear(const glm::vec2& value, const glm::vec2& expected, float tolerance = 0.01f)
	{
		INFO("(" << value.x << ", " << value.y << ") should be (" << expected.x << ", " << expected.y << ")");
		CHECK(glm::length(value - expected) < tolerance);
	}

	ECS::Entity AddElement(Level& level, const std::string& name, const UIElementComponent& element, ECS::Entity parent = ECS::NullEntity)
	{
		const ECS::Entity entity = level.CreateEntity(name, level.GetLayers()[0].id, parent);
		level.GetRegistry().Add<UIElementComponent>(entity) = element;
		return entity;
	}

	UIElementComponent FillParent()
	{
		UIElementComponent element;
		element.anchorMin = glm::vec2(0.f);
		element.anchorMax = glm::vec2(1.f);
		element.size = glm::vec2(0.f);
		return element;
	}

	// A level that plays, with input that the test makes. The picture is 960 x 540: half a pixel per unit of the UI.
	struct UIScope
	{
		SceneManager* pScenes = SceneManager::Get();
		std::vector<std::string> clicks;	// Actions of the buttons that were clicked.

		UIScope()
		{
			Input::ResetState();
			Input::Get()->SetView(glm::vec2(0.f), glm::vec2(960.f, 540.f));
			MoveMouse(glm::vec2(5.f));
			pScenes->Init(nullptr);
			pScenes->NewLevel("UI");
			InputActions::SetActions({
				{ "Fire", InputActionType::Button, { { MB::LEFT }, { Key::SPACE } } },
				{ "Move", InputActionType::Axis2D, { { Key::A, InputDirection::Left }, { Key::DOWN, InputDirection::Down } } } });
		}
		~UIScope()
		{
			InputActions::SetActions({});
			pScenes->Release();
			Input::ResetState();
		}
		Level& GetLevel() { return *pScenes->GetActiveLevel(); }
		ECS::Registry& GetRegistry() { return GetLevel().GetRegistry(); }

		ECS::Entity AddButton(const std::string& action, const glm::vec2& position, ECS::Entity parent = ECS::NullEntity)
		{
			UIElementComponent element;
			element.anchorMin = element.anchorMax = element.pivot = glm::vec2(0.f);
			element.position = position;
			element.size = glm::vec2(200.f, 100.f);
			const ECS::Entity entity = AddElement(GetLevel(), action, element, parent);
			GetRegistry().Add<UIButtonComponent>(entity).action = action;
			return entity;
		}
		void MoveMouse(const glm::vec2& point) { Input::SimulateCursorPos(point.x * 0.5f, point.y * 0.5f); }
		void Play()
		{
			pScenes->StartPlaying();
			Run();
		}
		void Run(int frames = 1)
		{
			for (int i = 0; i < frames; ++i)
			{
				Input::Get()->PreUpdate();
				InputActions::Update();
				for (ECS::Entity entity : GetRegistry().GetEntitiesWith<UIButtonStateComponent>())
				{
					if (GetRegistry().Get<UIButtonStateComponent>(entity).wasClicked)
						clicks.push_back(GetRegistry().Get<UIButtonComponent>(entity).action);
				}
				pScenes->Update(Step);
				Input::Get()->PostUpdate(Step);
			}
		}
		void Press(Key key)
		{
			Input::SimulateKeyEvent(key, 1);
			Run();
			Input::SimulateKeyEvent(key, 0);
			Run();
		}
		std::string GetFocus()
		{
			const ECS::Entity focus = UISystem::GetFocus(GetLevel());
			return focus ? GetLevel().GetEntityName(focus) : "";
		}
		std::vector<std::string> TakeClicks() { return std::exchange(clicks, {}); }
	};
	using Names = std::vector<std::string>;
}

TEST_CASE("UTF-8", "[UI][Text]")
{
	CHECK(DecodeUtf8("") == U"");
	CHECK(DecodeUtf8("Ab1") == U"Ab1");
	CHECK(DecodeUtf8("\xC3\xA5\xE2\x82\xAC\xF0\x9F\x99\x82") == U"\u00E5\u20AC\U0001F642");
	CHECK(DecodeUtf8("a\xFF" "b") == U"a\uFFFD" U"b");
	CHECK(DecodeUtf8("a\xE2\x82")[1] == U'\uFFFD'); // Cut off.
	CHECK(DecodeUtf8("\xC0\x80")[0] == U'\uFFFD'); // Longer than it has to be.
	CHECK(DecodeUtf8("\xED\xA0\x80")[0] == U'\uFFFD'); // Half of a UTF-16 pair.
}

TEST_CASE("Text layout", "[UI][Text]")
{
	FontCache fonts;
	const TextLayout one = fonts.Layout("Hello", { .size = 40.f });
	CHECK(one.lineCount == 1);
	CHECK(one.glyphs.size() == 5);
	CHECK(one.size.x > 60.f);
	CHECK(one.size.x < 120.f);
	CHECK(one.size.y > 38.f);
	CHECK(one.size.y < 60.f);
	for (const TextLayout::Glyph& glyph : one.glyphs)
	{
		CHECK(glyph.min.x > -8.f);
		CHECK(glyph.max.x < one.size.x + 8.f);
		CHECK(glyph.uvMax.x > glyph.uvMin.x);
	}
	CHECK(fonts.GetGlyphCount() == 4); // The l once.

	SECTION("It scales with the size")
	{
		const TextLayout large = fonts.Layout("Hello", { .size = 80.f });
		CheckNear(large.size, one.size * 2.f, 0.1f);
		CheckNear(large.glyphs[3].min, one.glyphs[3].min * 2.f, 0.1f);
		CHECK(large.glyphs[3].uvMin == one.glyphs[3].uvMin);
		CHECK(fonts.GetGlyphCount() == 4);
	}
	SECTION("Lines")
	{
		const TextLayout lines = fonts.Layout("Hello\n\nHello", { .size = 40.f });
		CHECK(lines.lineCount == 3);
		CheckNear(lines.size, glm::vec2(one.size.x, one.size.y * 3.f), 0.1f);
		CheckNear(lines.glyphs[5].min - lines.glyphs[0].min, glm::vec2(0.f, one.size.y * 2.f), 0.1f);
		const TextLayout spaced = fonts.Layout("Hello\nHello", { .size = 40.f, .lineSpacing = 2.f });
		CheckNear(spaced.glyphs[5].min - spaced.glyphs[0].min, glm::vec2(0.f, one.size.y * 2.f), 0.1f);
		CHECK(fonts.Layout("Hello\r\nHello", { .size = 40.f }).lineCount == 2);
	}
	SECTION("Alignment")
	{
		const TextLayout center = fonts.Layout("Hello Hello\nHello", { .size = 40.f, .align = 0.5f });
		const TextLayout right = fonts.Layout("Hello Hello\nHello", { .size = 40.f, .align = 1.f });
		const float room = center.size.x - one.size.x;
		CHECK(std::abs(center.glyphs[10].min.x - one.glyphs[0].min.x - room * 0.5f) < 0.1f);
		CHECK(std::abs(right.glyphs[10].min.x - one.glyphs[0].min.x - room) < 0.1f);
	}
	SECTION("Wrapping")
	{
		const float width = one.size.x * 2.6f;
		const TextLayout wrapped = fonts.Layout("Hello Hello Hello", { .size = 40.f, .wrapWidth = width });
		CHECK(wrapped.lineCount == 2);
		CHECK(wrapped.size.x == width);
		CheckNear(wrapped.glyphs[10].min, one.glyphs[0].min + glm::vec2(0.f, one.size.y), 0.1f);
		// A word that is too long is broken anywhere.
		const TextLayout broken = fonts.Layout("HelloHelloHello", { .size = 40.f, .wrapWidth = one.size.x * 1.2f });
		CHECK(broken.lineCount >= 3);
		for (const TextLayout::Glyph& glyph : broken.glyphs)
			CHECK(glyph.max.x < one.size.x * 1.2f + 8.f);
		// Never without an end, or a letter less.
		CHECK(fonts.Layout("Hello", { .size = 40.f, .wrapWidth = 0.1f }).glyphs.size() == 5);
	}
	SECTION("Letters close together")
	{
		CHECK(fonts.Layout("AV", {}).size.x < fonts.Layout("A", {}).size.x + fonts.Layout("V", {}).size.x - 1.f);
	}
	SECTION("Nothing to show")
	{
		CHECK(fonts.Layout("", {}).glyphs.empty());
		CHECK(fonts.Layout("   ", {}).glyphs.empty());
		CHECK(fonts.Layout("   ", {}).lineCount == 1);
		CHECK(fonts.Layout("Hello", { .size = 0.f }).glyphs.empty());
	}
	SECTION("A font that does not exist")
	{
		const TextLayout other = fonts.Layout("Hello", { .font = "NoSuchFont.ttf", .size = 40.f });
		CHECK(other.glyphs.size() == 5);
		CheckNear(other.size, one.size);
	}
}

TEST_CASE("Where UI elements go", "[UI]")
{
	CHECK(UI::GetScale(glm::vec2(1920.f, 1080.f)) == 1.f);
	CHECK(UI::GetScale(glm::vec2(3840.f, 2160.f)) == 2.f);
	CHECK(std::abs(UI::GetScale(glm::vec2(1280.f, 720.f)) - 2.f / 3.f) < 1e-5f);
	CheckNear(UI::GetReferencePicture(16.f / 9.f), glm::vec2(1920.f, 1080.f));
	CheckNear(UI::GetReferencePicture(2.f), glm::vec2(2160.f, 1080.f));
	CheckNear(UI::GetReferencePicture(1.f), glm::vec2(1920.f, 1920.f));

	Level level("UI");
	level.CreateLayer("Layer");
	UIElementComponent corner; // In the bottom right one, 20 away from the edges.
	corner.anchorMin = corner.anchorMax = corner.pivot = glm::vec2(1.f);
	corner.position = glm::vec2(-20.f);
	corner.size = glm::vec2(100.f, 50.f);
	const ECS::Entity inCorner = AddElement(level, "Corner", corner);
	UIElementComponent bar = FillParent(); // Along the top.
	bar.anchorMax.y = 0.f;
	bar.pivot = glm::vec2(0.5f, 0.f);
	bar.size = glm::vec2(-40.f, 60.f);
	const ECS::Entity onTop = AddElement(level, "Bar", bar);
	UIElementComponent middle;
	middle.anchorMin = middle.anchorMax = middle.pivot = glm::vec2(0.5f);
	middle.position = glm::vec2(0.f);
	middle.size = glm::vec2(10.f);
	const ECS::Entity inBar = AddElement(level, "Middle", middle, onTop);
	level.CreateEntity("No UI", level.GetLayers()[0].id);

	for (const glm::vec2& size : { glm::vec2(1920.f, 1080.f), glm::vec2(1280.f, 720.f), glm::vec2(3840.f, 2160.f), glm::vec2(2560.f, 1080.f), glm::vec2(600.f, 800.f) })
	{
		const UILayout layout = UI::MakeLayout(level, size);
		REQUIRE(layout.items.size() == 3);
		CheckNear(layout.size * layout.scale, size, 0.1f);
		CHECK(layout.size.x >= 1919.9f);
		CHECK(layout.size.y >= 1079.9f);
		CheckNear(layout.Find(inCorner)->rect.max, layout.size - 20.f);
		CheckNear(layout.Find(inCorner)->rect.GetSize(), glm::vec2(100.f, 50.f));
		CheckNear(layout.Find(onTop)->rect.min, glm::vec2(20.f, 0.f));
		CheckNear(layout.Find(onTop)->rect.max, glm::vec2(layout.size.x - 20.f, 60.f));
		CheckNear(layout.Find(inBar)->rect.GetCenter(), glm::vec2(layout.size.x * 0.5f, 30.f));
		CheckNear(layout.Find(inBar)->parentRect.max, layout.Find(onTop)->rect.max);
	}

	SECTION("Placing one keeps its anchors")
	{
		const UIRect parent{ glm::vec2(100.f), glm::vec2(500.f, 300.f) };
		const UIRect rect{ glm::vec2(130.f, 90.f), glm::vec2(200.f, 280.f) };
		for (UIElementComponent element : { corner, bar, middle, FillParent() })
		{
			const glm::vec2 anchor = element.anchorMin;
			UI::SetRect(element, parent, rect);
			CheckNear(UI::GetRect(element, parent).min, rect.min);
			CheckNear(UI::GetRect(element, parent).max, rect.max);
			CHECK(element.anchorMin == anchor);
		}
	}
	SECTION("Hidden ones")
	{
		level.GetRegistry().Get<UIElementComponent>(onTop).visible = false;
		const UILayout layout = UI::MakeLayout(level, UI::ReferenceSize);
		CHECK_FALSE(layout.Find(onTop)->isVisible);
		CHECK_FALSE(layout.Find(inBar)->isVisible);
		CHECK(layout.Find(inCorner)->isVisible);
		const UILayout shown = UI::MakeLayout(level, UI::ReferenceSize, inBar);
		CHECK(shown.Find(onTop)->isVisible);
		CHECK(shown.Find(inBar)->isVisible);
		CHECK(UI::MakeLayout(level, UI::ReferenceSize, onTop).Find(onTop)->isVisible);
		CHECK_FALSE(UI::MakeLayout(level, UI::ReferenceSize, inCorner).Find(onTop)->isVisible);
	}
	SECTION("Progress bars")
	{
		const UIRect rect{ glm::vec2(10.f), glm::vec2(110.f, 60.f) };
		UIProgressBarComponent progress;
		progress.value = 0.25f;
		CHECK(UI::GetFilledPart(progress, rect).max.x == 35.f);
		progress.direction = UIFillDirection::Left;
		CHECK(UI::GetFilledPart(progress, rect).min.x == 85.f);
		progress.direction = UIFillDirection::Up;
		CHECK(UI::GetFilledPart(progress, rect).min.y == 47.5f);
		progress.direction = UIFillDirection::Down;
		progress.value = 3.f;
		CHECK(UI::GetFilledPart(progress, rect).max.y == 60.f);
	}
}

TEST_CASE("Clicking buttons", "[UI][Input]")
{
	UIScope scope;
	scope.AddButton("One", glm::vec2(100.f, 100.f));
	const ECS::Entity two = scope.AddButton("Two", glm::vec2(100.f, 300.f));
	scope.Play();
	CHECK(scope.GetFocus() == "One");

	// A click is a press and a release over the same button.
	scope.MoveMouse(glm::vec2(200.f, 350.f));
	scope.Run();
	CHECK(scope.GetFocus() == "Two");
	CHECK(UISystem::IsPointerOver(scope.GetLevel()));
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run();
	CHECK(scope.GetRegistry().Get<UIButtonStateComponent>(two).isPressed);
	CHECK_FALSE(InputActions::WasPressed("Fire"));
	CHECK_FALSE(InputActions::IsDown("Fire"));
	CHECK(scope.TakeClicks().empty());
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run(2);
	CHECK(scope.TakeClicks() == Names{ "Two" });
	CHECK_FALSE(scope.GetRegistry().Get<UIButtonStateComponent>(two).isPressed);

	// Let go elsewhere.
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run();
	scope.MoveMouse(glm::vec2(1000.f, 350.f));
	scope.Run();
	CHECK_FALSE(scope.GetRegistry().Get<UIButtonStateComponent>(two).isPressed);
	CHECK_FALSE(InputActions::IsDown("Fire")); // It belongs to the UI until then.
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run();
	CHECK(scope.TakeClicks().empty());

	// The game gets what is not over the UI.
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run();
	CHECK(InputActions::WasPressed("Fire"));
	scope.MoveMouse(glm::vec2(200.f, 350.f));
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run();
	CHECK(scope.TakeClicks().empty());

	// Down and up between two frames.
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run(2);
	CHECK(scope.TakeClicks() == Names{ "Two" });

	scope.GetRegistry().Get<UIButtonComponent>(two).enabled = false;
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run();
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run();
	CHECK(scope.TakeClicks().empty());
	CHECK(scope.GetFocus() == "One");
}

TEST_CASE("Choosing buttons with keys and a gamepad", "[UI][Input]")
{
	UIScope scope;
	scope.AddButton("One", glm::vec2(100.f, 100.f));
	scope.AddButton("Two", glm::vec2(100.f, 300.f));
	scope.AddButton("Side", glm::vec2(500.f, 300.f));
	scope.Play();

	scope.Press(Key::DOWN);
	CHECK(scope.GetFocus() == "Two");
	scope.Press(Key::RIGHT);
	CHECK(scope.GetFocus() == "Side");
	scope.Press(Key::A);
	CHECK(scope.GetFocus() == "Two");
	scope.Press(Key::DOWN); // Starts over.
	CHECK(scope.GetFocus() == "One");
	CHECK(InputActions::GetAxis2D("Move") == glm::vec2(0.f));

	scope.Press(Key::SPACE);
	CHECK(scope.TakeClicks() == Names{ "One" });
	Input::SimulateKeyEvent(Key::ENTER, 1);
	scope.Run(5); // Held: once.
	CHECK_FALSE(InputActions::IsDown("Fire"));
	Input::SimulateKeyEvent(Key::ENTER, 0);
	scope.Run();
	CHECK(scope.TakeClicks() == Names{ "One" });

	// Held, it goes on after a while.
	Input::SimulateKeyEvent(Key::DOWN, 1);
	scope.Run(10);
	CHECK(scope.GetFocus() == "Two");
	scope.Run(17);
	CHECK(scope.GetFocus() == "One");
	Input::SimulateKeyEvent(Key::DOWN, 0);
	scope.Run();

	GamepadState gamepad;
	gamepad.axes[(size_t)GamepadAxis::LeftStickY] = -1.f;
	Input::SimulateGamepad(gamepad);
	scope.Run();
	CHECK(scope.GetFocus() == "Two");
	gamepad = {};
	gamepad.buttons[(size_t)GamepadButton::A] = true;
	Input::SimulateGamepad(gamepad);
	scope.Run();
	CHECK(scope.TakeClicks() == Names{ "Two" });
}

TEST_CASE("The UI takes no input without buttons, and none back that is held", "[UI][Input]")
{
	UIScope scope;
	const ECS::Entity button = scope.AddButton("One", glm::vec2(100.f, 100.f));
	scope.GetRegistry().Get<UIElementComponent>(button).visible = false;
	scope.Play();
	CHECK(scope.GetFocus() == "");
	Input::SimulateKeyEvent(Key::A, 1);
	Input::SimulateKeyEvent(Key::SPACE, 1);
	scope.Run();
	CHECK(InputActions::GetAxis2D("Move").x == -1.f);
	CHECK(InputActions::WasPressed("Fire"));
	CHECK(scope.TakeClicks().empty());
	Input::SimulateKeyEvent(Key::SPACE, 0);
	scope.Run();

	// Space clicks the button. The button hides, but the game does not see Space until it is pressed again.
	scope.GetRegistry().Get<UIElementComponent>(button).visible = true;
	Input::SimulateKeyEvent(Key::SPACE, 1);
	scope.Run();
	CHECK(scope.TakeClicks() == Names{ "One" });
	CHECK(InputActions::GetAxis2D("Move").x == 0.f);
	scope.GetRegistry().Get<UIElementComponent>(button).visible = false;
	scope.Run(3);
	CHECK_FALSE(InputActions::IsDown("Fire"));
	Input::SimulateKeyEvent(Key::SPACE, 0);
	scope.Run();
	Input::SimulateKeyEvent(Key::SPACE, 1);
	scope.Run();
	CHECK(InputActions::WasPressed("Fire"));
	CHECK(scope.TakeClicks().empty());
}

TEST_CASE("A menu blocks what is behind it", "[UI][Input]")
{
	UIScope scope;
	scope.AddButton("Behind", glm::vec2(100.f, 100.f));
	UIElementComponent panel = FillParent();
	panel.blocksInput = true;
	const ECS::Entity menu = AddElement(scope.GetLevel(), "Menu", panel);
	scope.AddButton("Front", glm::vec2(100.f, 400.f), menu);
	scope.Play();
	CHECK(scope.GetFocus() == "Front");
	scope.Press(Key::DOWN);
	CHECK(scope.GetFocus() == "Front");

	scope.MoveMouse(glm::vec2(200.f, 150.f));
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run();
	CHECK_FALSE(InputActions::WasPressed("Fire"));
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run();
	CHECK(scope.TakeClicks().empty());

	scope.GetRegistry().Get<UIElementComponent>(menu).visible = false;
	scope.Run();
	CHECK(scope.GetFocus() == "Behind");
}

TEST_CASE("UI components in level files", "[UI][Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	Level level("UI");
	level.CreateLayer("Layer");
	UIElementComponent element = FillParent();
	element.blocksInput = true;
	const ECS::Entity entity = AddElement(level, "Everything", element);
	ECS::Registry& registry = level.GetRegistry();
	registry.Add<UIImageComponent>(entity).texture = "Frame.png";
	registry.Add<UIProgressBarComponent>(entity).direction = UIFillDirection::Up;
	registry.Add<UIButtonComponent>(entity).action = "Go";
	registry.Add<UIButtonStateComponent>(entity).hasFocus = true;
	TextComponent& text = registry.Add<TextComponent>(entity);
	text.text = "Two\nlines";
	text.align = TextAlign::Right;

	const nlohmann::json json = LevelSerializer::ToJson(level);
	const LevelLoadResult loaded = LevelSerializer::FromJson(json);
	REQUIRE(loaded);
	CHECK(loaded.warnings.empty());
	CHECK(LevelSerializer::ToJson(*loaded.pLevel) == json);
	const ECS::Registry& copy = loaded.pLevel->GetRegistry();
	const ECS::Entity copied = loaded.pLevel->FindEntity("Everything");
	CHECK(copy.Get<UIElementComponent>(copied).blocksInput);
	CHECK(copy.Get<UIProgressBarComponent>(copied).direction == UIFillDirection::Up);
	CHECK(copy.Get<UIButtonComponent>(copied).action == "Go");
	CHECK(copy.Get<TextComponent>(copied).text == "Two\nlines");
	CHECK_FALSE(copy.Has<UIButtonStateComponent>(copied));
}

TEST_CASE("The UI and text are drawn", "[gpu][UI][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	SceneRenderer sceneRenderer;
	sceneRenderer.Init(Format::RGBA8_UNORM, Format::D32_FLOAT);

	Level level("UI");
	level.CreateLayer("Layer");
	ECS::Registry& registry = level.GetRegistry();
	UIElementComponent left = FillParent(); // The left quarter: red, half of it covered by a green bar.
	left.anchorMax.x = 0.25f;
	const ECS::Entity bar = AddElement(level, "Bar", left);
	registry.Add<UIImageComponent>(bar).color = glm::vec4(1.f, 0.f, 0.f, 1.f);
	UIProgressBarComponent& progress = registry.Add<UIProgressBarComponent>(bar);
	progress.color = glm::vec4(0.f, 1.f, 0.f, 1.f);
	progress.direction = UIFillDirection::Up;
	progress.value = 0.5f;
	UIElementComponent right = FillParent(); // The right half: a large letter in the middle of it.
	right.anchorMin.x = 0.5f;
	const ECS::Entity letter = AddElement(level, "Letter", right);
	TextComponent text;
	text.text = "I";
	text.size = 700.f;
	text.color = glm::vec4(0.f, 0.f, 1.f, 1.f);
	text.align = TextAlign::Center;
	text.verticalAlign = TextVerticalAlign::Middle;
	registry.Add<TextComponent>(letter) = text;
	// The same in the level: seen by the third target.
	const ECS::Entity world = level.CreateEntity("World Text", level.GetLayers()[0].id);
	registry.Add<TextComponent>(world) = text;
	registry.Get<TextComponent>(world).size = 1.f;
	level.Update(0.f);

	constexpr uint32 Width = 128;
	constexpr uint32 Height = 72;
	std::vector<SceneTarget> targets(3);
	RHI::Ref<RHI::Buffer> readbacks[3];
	for (size_t i = 0; i < targets.size(); ++i)
	{
		targets[i].name = "UI View " + std::to_string(i);
		targets[i].pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("UI Test Target", Width, Height, Format::RGBA8_UNORM));
		readbacks[i] = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("UI Test Readback", Height * 512));
		REQUIRE(targets[i].pColor);
		REQUIRE(readbacks[i]);
	}
	targets[0].ui = UIView{ glm::vec2((float)Width, (float)Height) };
	SceneView view;
	view.projection = glm::orthoRH_ZO(-1.f, 1.f, -0.5625f, 0.5625f, 100.f, -100.f);
	targets[1].view = view;
	targets[1].drawLevel = false;
	targets[2].view = view;

	RenderGraph& graph = Renderer::Get()->GetGraph();
	sceneRenderer.Render(graph, &level, targets);
	for (size_t i = 0; i < targets.size(); ++i)
	{
		const RGTexture target = graph.Import(targets[i].pColor);
		graph.AddPass("Readback", RGQueue::Graphics,
			[&](RGBuilder& builder)
			{
				builder.Read(target, RHI::ResourceState::CopySource);
				builder.Write(readbacks[i], RHI::ResourceState::CopyDest);
				builder.SideEffect();
			},
			[target, pBuffer = readbacks[i]](RGContext& ctx) { ctx->ReadbackTexture(*pBuffer, ctx.Get(target)); });
	}
	Renderer::Get()->SubmitFrame();
	Renderer::Get()->Flush();

	std::vector<uint32> pixels[3];
	for (size_t i = 0; i < targets.size(); ++i)
	{
		const uint8* pData = (const uint8*)readbacks[i]->Map();
		REQUIRE(pData);
		for (uint32 y = 0; y < Height; ++y)
			for (uint32 x = 0; x < Width; ++x)
				pixels[i].push_back(((const uint32*)(pData + y * 512))[x]); // ABGR
		readbacks[i]->Unmap();
	}
	const auto at = [&](size_t view, uint32 x, uint32 y) { return pixels[view][y * Width + x]; };
	CHECK(at(0, 10, 10) == 0xFF0000FF);
	CHECK(at(0, 10, 60) == 0xFF00FF00);
	CHECK(at(0, 40, 36) == 0xFF000000);
	CHECK(at(0, 96, 36) == 0xFFFF0000);
	CHECK(at(0, 118, 36) == 0xFF000000);
	// The letter's edges are smooth.
	uint32 partly = 0;
	for (uint32 y = 0; y < Height; ++y)
		for (uint32 x = 64; x < Width; ++x)
			partly += at(0, x, y) != 0xFFFF0000 && at(0, x, y) != 0xFF000000 ? 1 : 0;
	CHECK(partly > 20);
	CHECK(std::all_of(pixels[1].begin(), pixels[1].end(), [](uint32 pixel) { return pixel == 0xFF000000; }));
	CHECK(at(2, 64, 36) == 0xFFFF0000);
	CHECK(at(2, 10, 10) == 0xFF000000); // Not the UI.

	sceneRenderer.Release();
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
