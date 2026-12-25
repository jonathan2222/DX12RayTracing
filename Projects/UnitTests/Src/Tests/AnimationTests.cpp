#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Remote/RemoteControl.h"
#include "Render/AnimationClip.h"
#include "Render/MeshAsset.h"
#include "Render/Renderer.h"
#include "Render/Skeleton.h"
#include "Scene/AnimationSystem.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Components.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/MeshRenderer.h"
#include "Scene/SceneManager.h"
#include "Scene/Systems.h"

#include <nlohmann/json.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <set>

/*
	Tests for skeletal animation: skin weights, skeletons, playing animations, and what is loaded from FBX files. The WW1 soldier is the test file:
	four meshes on one skeleton, made in Blender, with the animations Idle, Walk, Aim, Reload and Rest.
	Run them with: UnitTests.exe [animation]
*/
using namespace RS;

namespace
{
	const char* const SoldierFile = "WW1Soldier_LowPoly.fbx";
	const char* const StaticSoldierFile = "WW1Soldier_LowPoly_Static.fbx";	// Without skeleton, in the pose of Idle.

	std::vector<glm::vec3> SkinPositions(const MeshAsset& mesh, const std::vector<JointPose>& pose)
	{
		std::vector<glm::mat4> matrices = mesh.pSkeleton->GetModelMatrices(pose);
		for (size_t i = 0; i < matrices.size(); ++i)
			matrices[i] = matrices[i] * mesh.pSkeleton->joints[i].inverseBind;
		std::vector<glm::vec3> positions;
		for (size_t i = 0; i < mesh.positions.size(); ++i)
		{
			glm::vec3 position(0.f);
			for (uint32 k = 0; k < SkinVertex::MaxInfluences; ++k)
				position += (float)mesh.skin[i].weights[k] / 255.f * glm::vec3(matrices[mesh.skin[i].joints[k]] * glm::vec4(mesh.positions[i], 1.f));
			positions.push_back(position);
		}
		return positions;
	}

	std::vector<JointPose> GetClipPose(const Skeleton& skeleton, const AnimationClip& clip, uint32 poseIndex)
	{
		std::vector<JointPose> pose = skeleton.GetBindPose();
		for (uint32 i = 0; i < (uint32)clip.joints.size(); ++i)
		{
			const uint32 joint = skeleton.Find(clip.joints[i]);
			REQUIRE(joint != Skeleton::NoJoint);
			pose[joint] = clip.GetPose(poseIndex, i);
		}
		return pose;
	}

	Bounds GetBounds(const std::vector<glm::vec3>& points)
	{
		Bounds bounds;
		for (const glm::vec3& point : points)
			bounds.Add(point);
		return bounds;
	}

	float GetLargestDistance(const std::vector<glm::vec3>& a, const std::vector<glm::vec3>& b)
	{
		REQUIRE(a.size() == b.size());
		float largest = 0.f;
		for (size_t i = 0; i < a.size(); ++i)
			largest = std::max(largest, glm::distance(a[i], b[i]));
		return largest;
	}
}

TEST_CASE("Skin weights", "[animation]")
{
	const auto getSum = [](const SkinVertex& vertex) { return vertex.weights[0] + vertex.weights[1] + vertex.weights[2] + vertex.weights[3]; };

	// The four strongest, in order.
	const SkinVertex vertex = SkinVertex::Make({ { 1, 0.1f }, { 2, 0.4f }, { 3, 0.05f }, { 4, 0.3f }, { 5, 0.2f }, { 6, 0.f } });
	CHECK(vertex.joints[0] == 2);
	CHECK(vertex.joints[1] == 4);
	CHECK(vertex.joints[2] == 5);
	CHECK(vertex.joints[3] == 1);
	CHECK(vertex.weights[0] == 102);
	CHECK(getSum(vertex) == 255);

	// Weights that do not add up to 1, and rounding.
	CHECK(getSum(SkinVertex::Make({ { 0, 1.f }, { 1, 1.f }, { 2, 1.f } })) == 255);
	CHECK(getSum(SkinVertex::Make({ { 0, 7.f }, { 1, 7.f }, { 2, 7.f }, { 3, 7.f } })) == 255);
	const SkinVertex none = SkinVertex::Make({ { 9, 0.f } });
	CHECK(none.joints[0] == 0);
	CHECK(none.weights[0] == 255);
}

TEST_CASE("Skinned mesh assets", "[animation]")
{
	// Three points: two at the same place that follow different joints, which is moved up by 1.
	auto pSkeleton = std::make_shared<Skeleton>();
	pSkeleton->joints.resize(2);
	pSkeleton->joints[0].name = "root";
	pSkeleton->joints[1].name = "tip";
	pSkeleton->joints[1].parent = 0;
	pSkeleton->joints[1].bindPose.pose.position = glm::vec3(0.f, 1.f, 0.f);
	pSkeleton->joints[1].inverseBind = glm::translate(glm::mat4(1.f), glm::vec3(0.f, -1.f, 0.f));
	const std::vector<glm::vec3> positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 2, 0 }, { 0, 0, 0 }, { 1, 0, 0 }, { 0, 2, 0 } };
	const std::vector<MeshAttribute> attributes(positions.size());
	const SkinVertex root = SkinVertex::Make({ { 0, 1.f } }), tip = SkinVertex::Make({ { 1, 1.f } });
	MeshAsset mesh = MeshAsset::FromTriangles("Skinned", positions, attributes, { root, root, tip, root, root, root });
	CHECK(mesh.GetVertexCount() == 4);
	REQUIRE(mesh.skin.size() == 4);

	Test::ErrorLogCounter errors;
	CHECK_FALSE(mesh.Finalize());	// Weights without a skeleton.
	mesh.pSkeleton = pSkeleton;
	REQUIRE(mesh.Finalize());
	REQUIRE(mesh.jointBounds.size() == 2);
	CHECK(mesh.jointBounds[1].min == glm::vec3(0.f, 1.f, 0.f));	// In the joint's space.
	CHECK(mesh.jointBounds[1].max == glm::vec3(0.f, 1.f, 0.f));
	mesh.skin[0].joints[0] = 2;
	CHECK_FALSE(mesh.Finalize());	// No such joint.
	mesh.skin.pop_back();
	CHECK_FALSE(mesh.Finalize());
	CHECK(errors.GetCount() == 3);
}

TEST_CASE("Skeletons from FBX files", "[animation]")
{
	Test::ErrorLogCounter errors;
	const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(SoldierFile);
	REQUIRE(pMesh);
	REQUIRE(pMesh->IsSkinned());
	const Skeleton& skeleton = *pMesh->pSkeleton;
	CHECK(errors.GetCount() == 0);

	SECTION("Joints")
	{
		std::set<std::string> names;
		for (uint32 i = 0; i < (uint32)skeleton.joints.size(); ++i)
		{
			const Skeleton::Joint& joint = skeleton.joints[i];
			CHECK(names.insert(joint.name).second);
			CHECK((joint.parent == Skeleton::NoJoint || joint.parent < i));
		}
		const auto getParent = [&](const char* pName) { return skeleton.joints[skeleton.joints[skeleton.Find(pName)].parent].name; };
		REQUIRE(skeleton.Find("hand.R") != Skeleton::NoJoint);
		CHECK(getParent("hand.R").starts_with("forearm"));
		CHECK(getParent("shin.L") == "thigh.L");
		CHECK(skeleton.Find("NoSuchJoint") == Skeleton::NoJoint);

		// In meters, with Y up, and without the scale of 100 that is in the file.
		const std::vector<glm::mat4> matrices = skeleton.GetModelMatrices(skeleton.GetBindPose());
		const glm::mat4& head = matrices[skeleton.Find("head")];
		CHECK(head[3].y > 1.3f);
		CHECK(head[3].y < 2.f);
		CHECK(std::abs(matrices[skeleton.Find("foot.L")][3].y) < 0.3f);
		for (const glm::mat4& matrix : matrices)
			CHECK(glm::length(glm::vec3(matrix[0])) == Catch::Approx(1.f).margin(0.001f));
	}

	SECTION("Material slots")
	{
		// Levels name the materials in this order. It depends on how the file is exported.
		const char* const names[] = { "Gear", "Rifle", "Head", "Uniform" };
		REQUIRE(pMesh->materialSlots.size() == 4);
		for (size_t i = 0; i < 4; ++i)
		{
			INFO(pMesh->materialSlots[i]);
			CHECK(pMesh->materialSlots[i].find(names[i]) != std::string::npos);
		}
	}

	SECTION("The bind pose gives the vertices back")
	{
		REQUIRE(pMesh->skin.size() == pMesh->positions.size());
		CHECK(std::all_of(pMesh->skin.begin(), pMesh->skin.end(), [](const SkinVertex& v) { return v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3] == 255; }));
		CHECK(GetLargestDistance(SkinPositions(*pMesh, skeleton.GetBindPose()), pMesh->positions) < 0.0005f);
		CHECK(pMesh->boundsMin.y == Catch::Approx(0.f).margin(0.05f));
		CHECK(pMesh->boundsMax.y > 1.6f);
		CHECK(pMesh->boundsMax.y < 2.2f);
		CHECK(pMesh->submeshes.size() == 4);
	}

	SECTION("Animations")
	{
		const std::shared_ptr<const AnimationSet> pSet = Animations::Get(SoldierFile);
		REQUIRE(pSet);
		CHECK(Animations::Get(SoldierFile) == pSet);	// Read once.
		CHECK(pSet->clips.size() == 5);
		const AnimationClip* pIdle = pSet->Find("Idle_PortArms");
		const AnimationClip* pWalk = pSet->Find("Walk_PortArms");
		const AnimationClip* pRest = pSet->Find("Rest_APose");
		REQUIRE(pIdle);
		REQUIRE(pWalk);
		REQUIRE(pRest);
		CHECK(pIdle->length == Catch::Approx(4.f).margin(0.05f));
		CHECK(pWalk->length == Catch::Approx(1.0333f).margin(0.05f));
		for (const AnimationClip& clip : pSet->clips)
			CHECK(clip.poses.size() == clip.poseCount * clip.joints.size());

		// Rest is the pose the soldier was bound in.
		CHECK(GetLargestDistance(SkinPositions(*pMesh, GetClipPose(skeleton, *pRest, 0)), pMesh->positions) < 0.001f);

		// The static file was made from the soldier in the pose of Idle.
		const std::shared_ptr<MeshAsset> pStatic = MeshAsset::Load(StaticSoldierFile);
		REQUIRE(pStatic);
		CHECK_FALSE(pStatic->IsSkinned());
		const Bounds idle = GetBounds(SkinPositions(*pMesh, GetClipPose(skeleton, *pIdle, 0)));
		INFO("Idle " << idle.min.x << " " << idle.min.y << " " << idle.min.z << " to " << idle.max.x << " " << idle.max.y << " " << idle.max.z);
		INFO("Static " << pStatic->boundsMin.x << " " << pStatic->boundsMin.y << " " << pStatic->boundsMin.z << " to " << pStatic->boundsMax.x << " " << pStatic->boundsMax.y << " " << pStatic->boundsMax.z);
		CHECK(glm::distance(idle.min, pStatic->boundsMin) < 0.02f);
		CHECK(glm::distance(idle.max, pStatic->boundsMax) < 0.02f);

		// In every pose the vertices are inside of the joints' bounds, and neighbouring poses are close.
		std::vector<glm::vec3> previous;
		for (uint32 i = 0; i < pWalk->poseCount; ++i)
		{
			const std::vector<JointPose> pose = GetClipPose(skeleton, *pWalk, i);
			const std::vector<glm::mat4> matrices = skeleton.GetModelMatrices(pose);
			Bounds joints;
			for (size_t joint = 0; joint < matrices.size(); ++joint)
			{
				const Bounds& bounds = pMesh->jointBounds[joint];
				for (int corner = 0; corner < 8 && !bounds.IsEmpty(); ++corner)
					joints.Add(glm::vec3(matrices[joint] * glm::vec4(corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z, 1.f)));
			}
			std::vector<glm::vec3> positions = SkinPositions(*pMesh, pose);
			const Bounds walk = GetBounds(positions);
			CHECK(glm::all(glm::lessThanEqual(joints.min, walk.min + 0.0001f)));
			CHECK(glm::all(glm::greaterThanEqual(joints.max, walk.max - 0.0001f)));
			if (!previous.empty())
				CHECK(GetLargestDistance(positions, previous) < 0.3f);
			previous = std::move(positions);
		}
		CHECK(errors.GetCount() == 0);
	}
}

TEST_CASE("Animations of files without any", "[animation]")
{
	Test::ErrorLogCounter errors;
	const std::shared_ptr<const AnimationSet> pBarrel = Animations::Get("Barrel.fbx");
	REQUIRE(pBarrel);
	CHECK(pBarrel->clips.empty());
	const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load("Barrel.fbx");
	REQUIRE(pMesh);
	CHECK_FALSE(pMesh->IsSkinned());
	CHECK(pMesh->skin.empty());
	CHECK(Animations::Get("")  == nullptr);
	CHECK(errors.GetCount() == 0);

	CHECK(Animations::Get("NoSuchFile.fbx") == nullptr);
	CHECK(Animations::Get("NoSuchFile.fbx") == nullptr);
	CHECK(errors.GetCount() == 1);	// Logged once.
	Animations::Reload("NoSuchFile.fbx");
}

namespace
{
	const char* const RigName = "@TestRig";

	JointPose MakePose(const glm::vec3& position, float degreesAroundZ = 0.f)
	{
		JointPose pose;
		pose.pose.position = position;
		pose.pose.rotation = glm::angleAxis(glm::radians(degreesAroundZ), glm::vec3(0.f, 0.f, 1.f));
		return pose;
	}

	// Two joints, the second 1 above the first. Lasts as long as the scope.
	struct TestRig
	{
		std::shared_ptr<Skeleton> pSkeleton = std::make_shared<Skeleton>();

		TestRig()
		{
			pSkeleton->joints.resize(2);
			pSkeleton->joints[0].name = "root";
			pSkeleton->joints[1].name = "tip";
			pSkeleton->joints[1].parent = 0;
			pSkeleton->joints[1].bindPose = MakePose({ 0.f, 1.f, 0.f });
			Animations::Set(RigName, MakeSet({ MakeMove("Move", 4.f), MakeTurn() }));
		}
		~TestRig() { Animations::Set(RigName, nullptr); }

		std::shared_ptr<AnimationSet> MakeSet(std::vector<AnimationClip> clips) const
		{
			auto pSet = std::make_shared<AnimationSet>();
			pSet->clips = std::move(clips);
			pSet->pSkeleton = pSkeleton;
			return pSet;
		}

		// The root goes along X, to 'distance' in 2 seconds.
		static AnimationClip MakeMove(const std::string& name, float distance)
		{
			AnimationClip clip;
			clip.name = name;
			clip.length = 2.f;
			clip.poseCount = 3;
			clip.joints = { "root" };
			clip.poses = { MakePose({ 0.f, 0.f, 0.f }), MakePose({ distance * 0.5f, 0.f, 0.f }), MakePose({ distance, 0.f, 0.f }) };
			return clip;
		}

		// The root turns by 90 degrees in 1 second. It also moves a joint that the skeleton does not have.
		static AnimationClip MakeTurn()
		{
			AnimationClip clip;
			clip.name = "Turn";
			clip.length = 1.f;
			clip.poseCount = 2;
			clip.joints = { "tail", "root" };
			clip.poses = { MakePose({ 9.f, 9.f, 9.f }), MakePose(glm::vec3(0.f), 0.f), MakePose({ 9.f, 9.f, 9.f }), MakePose(glm::vec3(0.f), 90.f) };
			return clip;
		}
	};

	struct AnimatedLevel
	{
		Level level{ "Animations" };
		LayerId layer = level.CreateLayer("Default");
		ECS::Entity entity;

		explicit AnimatedLevel(const AnimatorComponent& animator, const std::string& mesh = RigName)
		{
			entity = level.CreateEntity("Soldier", layer);
			level.GetRegistry().Add<MeshComponent>(entity).mesh = mesh;
			level.GetRegistry().Add<AnimatorComponent>(entity) = animator;
		}
		ECS::SystemContext GetContext() { return ECS::SystemContext{ level.GetRegistry(), 0.f, true, &level }; }
		AnimatorComponent& GetAnimator() { return level.GetRegistry().Get<AnimatorComponent>(entity); }
		const SkeletalPoseComponent& GetPose() { return level.GetRegistry().Get<SkeletalPoseComponent>(entity); }
		float GetX() { return GetPose().matrices[0][3].x; }
		bool Play(const std::string& name, const AnimationParams& params = {}) { return AnimationSystem::Play(GetContext(), entity, name, params); }
		bool IsFinished() { return AnimationSystem::IsFinished(GetContext(), entity); }
	};
}

TEST_CASE("Sampling and blending poses", "[animation]")
{
	const TestRig rig;
	const AnimationClip move = TestRig::MakeMove("Move", 4.f), turn = TestRig::MakeTurn();
	const auto sample = [&](const AnimationClip& clip, float seconds)
		{
			std::vector<JointPose> pose = rig.pSkeleton->GetBindPose();
			clip.Sample(seconds, clip.FindJoints(*rig.pSkeleton), pose);
			return pose;
		};
	CHECK(sample(move, 0.f)[0].pose.position.x == Catch::Approx(0.f));
	CHECK(sample(move, 0.5f)[0].pose.position.x == Catch::Approx(1.f));
	CHECK(sample(move, 1.f)[0].pose.position.x == Catch::Approx(2.f));
	CHECK(sample(move, 2.f)[0].pose.position.x == Catch::Approx(4.f));
	CHECK(sample(move, -1.f)[0].pose.position.x == Catch::Approx(0.f));
	CHECK(sample(move, 99.f)[0].pose.position.x == Catch::Approx(4.f));
	CHECK(sample(move, 1.f)[1].pose.position.y == 1.f);	// Not in the clip: the bind pose.

	// Half-way through the turn the tip is up and to the left.
	const std::vector<glm::mat4> matrices = rig.pSkeleton->GetModelMatrices(sample(turn, 0.5f));
	CHECK(matrices[1][3].x == Catch::Approx(-std::sqrt(0.5f)));
	CHECK(matrices[1][3].y == Catch::Approx(std::sqrt(0.5f)));

	// From 170 to -170 degrees is 20 degrees, through 180. The same when a quaternion has the other sign.
	const JointPose a = MakePose({ 0.f, 0.f, 0.f }, 170.f);
	JointPose b = MakePose({ 2.f, 0.f, 0.f }, -170.f);
	b.scale = glm::vec3(3.f);
	for (int i = 0; i < 2; ++i)
	{
		const JointPose middle = Blend(a, b, 0.5f);
		CHECK((middle.pose.rotation * glm::vec3(1.f, 0.f, 0.f)).x == Catch::Approx(-1.f));
		CHECK(middle.pose.position.x == Catch::Approx(1.f));
		CHECK(middle.scale.x == Catch::Approx(2.f));
		b.pose.rotation = -b.pose.rotation;
	}
}

TEST_CASE("Animators play animations", "[animation]")
{
	const TestRig rig;
	Test::ErrorLogCounter errors;

	SECTION("While editing: the first pose")
	{
		AnimatedLevel scene({ .animation = "Turn" });
		scene.level.Update(0.5f);
		CHECK(scene.GetPose().matrices[1][3].y == Catch::Approx(1.f));
		scene.GetAnimator().speed = -1.f;	// Backwards it is the last one.
		scene.GetAnimator().animation = "Move";
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(4.f));
		scene.GetAnimator().animation.clear();
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == 0.f);

		// Play starts from the beginning, and is over when it stops.
		scene.GetAnimator() = { .animation = "Move" };
		scene.level.Start();
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(0.f));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(1.f));
		scene.level.Stop();
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(0.f));

		// Without an Animator there is no pose.
		scene.level.GetRegistry().Remove<AnimatorComponent>(scene.entity);
		scene.level.Update(0.5f);
		CHECK_FALSE(scene.level.GetRegistry().Has<SkeletalPoseComponent>(scene.entity));
	}

	SECTION("Loop, speed and pause")
	{
		AnimatedLevel scene({ .animation = "Move" });
		scene.level.Start();
		scene.level.Update(0.1f);
		CHECK(scene.GetX() == Catch::Approx(0.f));	// The first pose is seen.
		scene.level.Update(1.5f);
		CHECK(scene.GetX() == Catch::Approx(3.f));
		scene.level.Update(1.f);
		CHECK(scene.GetX() == Catch::Approx(1.f));	// Around the end.
		CHECK_FALSE(scene.IsFinished());

		scene.level.UpdatePaused();
		scene.level.UpdateStopped(1.f, 0.f);
		CHECK(scene.GetX() == Catch::Approx(1.f));
		scene.GetAnimator().speed = 0.f;
		scene.level.Update(1.f);
		CHECK(scene.GetX() == Catch::Approx(1.f));
		scene.GetAnimator().speed = -2.f;
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(3.f));	// Around the start, backwards.
	}

	SECTION("To the end")
	{
		AnimatedLevel scene({ .animation = "Move", .loop = false });
		scene.level.Start();
		scene.level.Update(0.f);
		scene.level.Update(1.9f);
		CHECK_FALSE(scene.IsFinished());
		scene.level.Update(0.2f);
		CHECK(scene.IsFinished());
		CHECK(scene.GetX() == Catch::Approx(4.f));
		scene.level.Update(5.f);
		CHECK(scene.GetX() == Catch::Approx(4.f));	// It stays there.

		CHECK(scene.Play("Move", { .loop = false }));	// It has ended: again does nothing.
		CHECK(scene.IsFinished());
		CHECK(scene.Play("Move", { .loop = false, .speed = -1.f, .restart = true }));
		CHECK_FALSE(scene.IsFinished());
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(4.f));
		scene.level.Update(3.f);
		CHECK(scene.GetX() == Catch::Approx(0.f));
		CHECK(scene.IsFinished());

		// From somewhere in the middle.
		CHECK(scene.Play("Move", { .loop = false, .restart = true, .time = 0.5f }));
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(1.f));
		scene.level.Update(1.f);
		CHECK(scene.GetX() == Catch::Approx(3.f));
		CHECK(scene.Play("Move", { .loop = false, .speed = -1.f, .restart = true, .time = 0.5f }));
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(3.f));
		CHECK(scene.Play("Move", { .loop = false, .restart = true, .time = 9.f }));
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(4.f));
	}

	SECTION("Games choose what plays")
	{
		AnimatedLevel scene({ .animation = "Move", .playOnStart = false });
		scene.level.Start();
		scene.level.Update(0.f);
		scene.level.Update(1.f);
		CHECK(scene.GetX() == Catch::Approx(0.f));	// It waits.
		CHECK(scene.Play("Move"));
		scene.level.Update(0.f);
		for (int i = 0; i < 4; ++i)
		{
			CHECK(scene.Play("Move"));	// Does not start over.
			scene.level.Update(0.25f);
		}
		CHECK(scene.GetX() == Catch::Approx(2.f));
		CHECK(scene.Play("Turn"));
		CHECK(AnimationSystem::GetAnimation(scene.GetContext(), scene.entity) == "Turn");
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(0.f));
		scene.level.Update(0.5f);
		CHECK(scene.GetPose().matrices[1][3].x == Catch::Approx(-std::sqrt(0.5f)));

		// A joint in the world.
		scene.level.GetRegistry().Get<TransformComponent>(scene.entity).position = glm::vec3(10.f, 0.f, 0.f);
		scene.level.Update(0.f);
		CHECK(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "tip")[3].x == Catch::Approx(10.f - std::sqrt(0.5f)));
		CHECK(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "NoSuchJoint")[3].x == Catch::Approx(10.f));

		// Play before the first update of an entity.
		const ECS::Entity made = scene.level.CreateEntity("Made", scene.layer);
		CHECK_FALSE(AnimationSystem::Play(scene.GetContext(), made, "Move"));	// No Animator.
		CHECK_FALSE(AnimationSystem::Play(scene.GetContext(), ECS::NullEntity, "Move"));
		scene.level.GetRegistry().Add<MeshComponent>(made).mesh = RigName;
		scene.level.GetRegistry().Add<AnimatorComponent>(made).animation = "Move";
		CHECK(AnimationSystem::Play(scene.GetContext(), made, "Turn"));
		scene.level.Update(0.f);
		CHECK(AnimationSystem::GetAnimation(scene.GetContext(), made) == "Turn");
	}

	SECTION("Names that do not exist")
	{
		AnimatedLevel scene({ .animation = "Run" });
		scene.level.Start();
		scene.level.Update(0.f);
		CHECK(scene.GetPose().matrices[1][3].y == 1.f);	// The bind pose.
		CHECK(scene.Play("Move"));
		scene.level.Update(0.f);
		scene.level.Update(0.5f);
		CHECK_FALSE(scene.Play("NoSuchAnimation"));	// Goes on with Move.
		CHECK_FALSE(scene.Play("NoSuchAnimation"));
		CHECK(errors.GetWarningCount() == 2);	// Once for each name.
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(2.f));

		// Another entity whose file is added later.
		AnimatedLevel other({ .animation = "Run" });
		other.level.Start();
		other.level.Update(0.f);
		other.level.Update(0.f);
		CHECK(errors.GetWarningCount() == 3);	// Once for each level.
		Animations::Set("@TestRun", rig.MakeSet({ TestRig::MakeMove("Run", 8.f), TestRig::MakeMove("Move", 100.f) }));
		other.GetAnimator().animationFiles = { "@TestRun" };
		other.level.Update(0.f);
		other.level.Update(1.f);
		CHECK(other.GetX() == Catch::Approx(4.f));
		CHECK(other.Play("Move"));	// The file of the mesh comes first.
		other.level.Update(0.f);
		other.level.Update(1.f);
		CHECK(other.GetX() == Catch::Approx(2.f));
		Animations::Set("@TestRun", nullptr);

		// A mesh without a skeleton.
		AnimatedLevel cube({ .animation = "Move" }, "@Cube");
		cube.level.Start();
		cube.level.Update(0.f);
		CHECK_FALSE(cube.Play("Move"));
		CHECK_FALSE(cube.level.GetRegistry().Has<SkeletalPoseComponent>(cube.entity));
	}

	SECTION("The file changes while it plays")
	{
		AnimatedLevel scene({ .animation = "Move" });
		scene.level.Start();
		scene.level.Update(0.f);
		scene.level.Update(0.5f);
		Animations::Set(RigName, rig.MakeSet({ TestRig::MakeMove("Move", 40.f) }));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(20.f));	// Goes on from where it was.
		Animations::Set(RigName, rig.MakeSet({}));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == 0.f);
	}

	SECTION("Many at once")
	{
		AnimatedLevel scene({ .animation = "Move" });
		std::vector<ECS::Entity> entities;
		for (int i = 0; i < 100; ++i)
		{
			const ECS::Entity entity = scene.level.CreateEntity("Soldier", scene.layer);
			scene.level.GetRegistry().Add<MeshComponent>(entity).mesh = RigName;
			scene.level.GetRegistry().Add<AnimatorComponent>(entity) = { .animation = "Move", .speed = (float)i / 100.f };
			entities.push_back(entity);
		}
		scene.level.Start();
		scene.level.Update(0.f);
		scene.level.Update(1.f);
		for (int i = 0; i < 100; ++i)
			CHECK(scene.level.GetRegistry().Get<SkeletalPoseComponent>(entities[i]).matrices[0][3].x == Catch::Approx(2.f * (float)i / 100.f));
	}

	SECTION("In level files")
	{
		ComponentReflection::RegisterBuiltIns();
		AnimatedLevel scene({ .animation = "Move", .animationFiles = { "Extra.fbx" }, .speed = 1.5f, .loop = false, .playOnStart = false });
		scene.level.Update(0.f);
		const nlohmann::json document = LevelSerializer::ToJson(scene.level);
		CHECK(document.dump().find("Skeletal") == std::string::npos);	// Only what the user sets.
		const LevelLoadResult loaded = LevelSerializer::FromJson(document);
		REQUIRE(loaded.pLevel);
		const AnimatorComponent& animator = loaded.pLevel->GetRegistry().Get<AnimatorComponent>(loaded.pLevel->FindEntity("Soldier"));
		CHECK(animator.animation == "Move");
		CHECK(animator.animationFiles == std::vector<std::string>{ "Extra.fbx" });
		CHECK(animator.speed == 1.5f);
		CHECK_FALSE(animator.loop);
		CHECK_FALSE(animator.playOnStart);
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Animations fade into each other", "[animation]")
{
	const TestRig rig;
	Test::ErrorLogCounter errors;
	Animations::Set(RigName, rig.MakeSet({ TestRig::MakeMove("Move", 4.f), TestRig::MakeMove("Back", -8.f), TestRig::MakeTurn() }));
	AnimatedLevel scene({ .animation = "Move" });
	scene.level.Start();
	scene.level.Update(0.f);
	scene.level.Update(0.5f);
	REQUIRE(scene.GetX() == Catch::Approx(1.f));

	SECTION("Both play on meanwhile")
	{
		CHECK(scene.Play("Back", { .fade = 1.f }));
		CHECK(AnimationSystem::GetAnimation(scene.GetContext(), scene.entity) == "Back");
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(1.f));	// Nothing jumps.
		CHECK(scene.Play("Back", { .fade = 1.f }));	// Does not start over.
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(0.f).margin(1e-5f));	// Half-way between 2 and -2.
		scene.level.UpdatePaused();
		CHECK(scene.GetX() == Catch::Approx(0.f).margin(1e-5f));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(-4.f));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(-6.f));
	}
	SECTION("The time of a fade does not depend on the speed")
	{
		scene.GetAnimator().speed = 0.f;
		CHECK(scene.Play("Back", { .fade = 1.f }));
		scene.level.Update(0.f);
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(0.5f));	// Between the first pose of Back and where Move stopped.
	}
	SECTION("A fade during a fade")
	{
		CHECK(scene.Play("Back", { .fade = 1.f }));
		scene.level.Update(0.f);
		scene.level.Update(0.25f);
		const float x = scene.GetX();
		CHECK(x > 0.f);
		CHECK(x < 1.5f);
		CHECK(scene.Play("Turn", { .fade = 1.f, .loop = false }));
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(x));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(x * 0.5f));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(0.f).margin(1e-5f));
		CHECK(scene.IsFinished());

		// Two in one frame: only the last one is seen.
		CHECK(scene.Play("Move"));
		CHECK(scene.Play("Back", { .fade = 1.f }));
		scene.level.Update(0.f);
		CHECK(scene.GetPose().matrices[1][3].x == Catch::Approx(-1.f));	// As at the end of Turn.
	}
	SECTION("Without a fade it changes at once, also during one")
	{
		CHECK(scene.Play("Turn", { .fade = 1.f }));
		scene.level.Update(0.f);
		scene.level.Update(0.5f);
		CHECK(scene.Play("Back"));
		scene.level.Update(0.f);
		CHECK(scene.GetX() == Catch::Approx(0.f).margin(1e-5f));
		scene.level.Update(0.5f);
		CHECK(scene.GetX() == Catch::Approx(-2.f));
	}
	SECTION("Not from the bind pose")
	{
		AnimatedLevel other({});
		other.level.Start();
		other.level.Update(0.f);
		CHECK(other.Play("Turn", { .fade = 1.f, .speed = -1.f }));
		other.level.Update(0.f);
		CHECK(other.GetPose().matrices[1][3].x == Catch::Approx(-1.f));
	}
	SECTION("The mesh gets another skeleton")
	{
		CHECK(scene.Play("Turn", { .fade = 1.f }));
		scene.level.Update(0.f);
		CHECK(scene.Play("Back", { .fade = 1.f }));	// From a pose with two joints.
		TestRig larger;
		larger.pSkeleton->joints.push_back(larger.pSkeleton->joints[1]);
		Animations::Set(RigName, larger.MakeSet({ TestRig::MakeMove("Back", -8.f) }));
		scene.level.Update(0.f);
		CHECK(scene.GetPose().matrices.size() == 3);
		CHECK(scene.GetX() == Catch::Approx(0.f).margin(1e-5f));
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Entities attached to a joint", "[animation]")
{
	const TestRig rig;
	Test::ErrorLogCounter errors;
	AnimatedLevel scene({ .animation = "Turn", .loop = false });
	Level& level = scene.level;
	ECS::Registry& registry = level.GetRegistry();
	registry.Get<TransformComponent>(scene.entity).position = { 10.f, 0.f, 0.f };
	registry.Get<TransformComponent>(scene.entity).scale = glm::vec3(2.f);
	const ECS::Entity lamp = level.CreateEntity("Lamp", scene.layer, scene.entity);
	registry.Add<JointAttachmentComponent>(lamp).joint = "tip";
	registry.Get<TransformComponent>(lamp).position = { 0.f, 0.5f, 0.f };
	const ECS::Entity flame = level.CreateEntity("Flame", scene.layer, lamp);
	registry.Get<TransformComponent>(flame).position = { 0.f, 0.5f, 0.f };
	const auto isAt = [&](ECS::Entity entity, const glm::vec3& position)
		{
			const glm::vec3 actual(registry.Get<WorldTransformComponent>(entity).matrix[3]);
			INFO(actual.x << ", " << actual.y << ", " << actual.z);
			CHECK(glm::distance(actual, position) < 1e-3f);
		};

	SECTION("With its children")
	{
		level.Update(0.f);	// While editing too.
		isAt(lamp, { 10.f, 3.f, 0.f });
		isAt(flame, { 10.f, 4.f, 0.f });
		level.Start();
		level.Update(0.f);
		level.Update(1.f);
		isAt(lamp, { 7.f, 0.f, 0.f });
		isAt(flame, { 6.f, 0.f, 0.f });
		TransformSystem::UpdateSubtree(registry, lamp);
		isAt(flame, { 6.f, 0.f, 0.f });
		CHECK(glm::vec3(TransformSystem::GetParentMatrix(registry, lamp)[3]).x == Catch::Approx(8.f));

		// Moved in the world, as by the gizmo.
		TransformSystem::SetWorldMatrix(registry, lamp, glm::translate(glm::mat4(1.f), glm::vec3(8.f, 6.f, 0.f)));
		isAt(lamp, { 8.f, 6.f, 0.f });
		const TransformComponent& transform = registry.Get<TransformComponent>(lamp);
		CHECK(transform.position.x == Catch::Approx(3.f));
		CHECK(transform.rotation.z == Catch::Approx(-90.f));
		CHECK(transform.scale.x == Catch::Approx(0.5f));
		level.Update(0.f);
		isAt(lamp, { 8.f, 6.f, 0.f });
	}
	SECTION("Without the joint it follows its parent")
	{
		registry.Get<JointAttachmentComponent>(lamp).joint = "NoSuchJoint";
		level.Update(0.f);
		level.Update(0.f);
		isAt(lamp, { 10.f, 1.f, 0.f });
		CHECK(errors.GetWarningCount() == 1);
		registry.Get<JointAttachmentComponent>(lamp).joint.clear();
		level.Update(0.f);
		isAt(lamp, { 10.f, 1.f, 0.f });

		registry.Get<JointAttachmentComponent>(lamp).joint = "tip";
		level.Update(0.f);
		isAt(lamp, { 10.f, 3.f, 0.f });
		registry.Remove<AnimatorComponent>(scene.entity);
		level.Update(0.f);
		isAt(lamp, { 10.f, 1.f, 0.f });
		level.SetParent(lamp, ECS::NullEntity);
		isAt(lamp, { 0.f, 0.5f, 0.f });
		CHECK(errors.GetWarningCount() == 1);
	}
	SECTION("In level files")
	{
		ComponentReflection::RegisterBuiltIns();
		const LevelLoadResult loaded = LevelSerializer::FromJson(LevelSerializer::ToJson(level));
		REQUIRE(loaded.pLevel);
		CHECK(loaded.pLevel->GetRegistry().Get<JointAttachmentComponent>(loaded.pLevel->FindEntity("Lamp")).joint == "tip");
	}
	SECTION("Physics draws the parent between two fixed updates")
	{
		registry.Get<TransformComponent>(scene.entity) = {};
		registry.Add<ColliderComponent>(scene.entity);
		RigidBodyComponent& body = registry.Add<RigidBodyComponent>(scene.entity);
		body.gravityScale = body.linearDamping = body.angularDamping = 0.f;
		body.linearVelocity = { 6.f, 0.f, 0.f };
		level.Start();
		level.FixedUpdate(1.f / 60.f);	// Before the first Update.
		isAt(lamp, { 0.1f, 1.5f, 0.f });
		level.FixedUpdate(1.f / 60.f);
		level.Update(0.f, 0.5f);
		isAt(lamp, { 0.2f, 1.5f, 0.f });
		const glm::vec3 drawn(GetRenderMatrix(registry, flame)[3]);
		CHECK(drawn.x == Catch::Approx(0.15f));
		CHECK(drawn.y == Catch::Approx(2.f));
	}
	SECTION("With a body of its own it moves by itself")
	{
		registry.Get<TransformComponent>(scene.entity) = {};
		registry.Add<ColliderComponent>(lamp).size = glm::vec3(0.1f);
		RigidBodyComponent& body = registry.Add<RigidBodyComponent>(lamp);
		body.gravityScale = body.linearDamping = body.angularDamping = 0.f;
		body.linearVelocity = { 0.f, 0.f, 6.f };
		level.Start();
		level.Update(0.f);
		for (int i = 0; i < 3; ++i)
			level.FixedUpdate(1.f / 60.f);
		isAt(lamp, { 0.f, 1.5f, 0.3f });
		CHECK(registry.Get<TransformComponent>(lamp).position.y == Catch::Approx(0.5f));	// Relative to the joint.
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("The soldier walks", "[animation]")
{
	Test::ErrorLogCounter errors;
	const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(SoldierFile);
	REQUIRE(pMesh);
	// The mesh and its animations are read apart, but have the same skeleton.
	const std::shared_ptr<const Skeleton> pSkeleton = Animations::Get(SoldierFile)->pSkeleton;
	REQUIRE(pSkeleton);
	REQUIRE(pSkeleton->joints.size() == pMesh->pSkeleton->joints.size());
	for (size_t i = 0; i < pSkeleton->joints.size(); ++i)
	{
		CHECK(pSkeleton->joints[i].name == pMesh->pSkeleton->joints[i].name);
		CHECK(pSkeleton->joints[i].inverseBind == pMesh->pSkeleton->joints[i].inverseBind);
	}

	AnimatedLevel scene({ .animation = "Walk_PortArms" }, SoldierFile);
	scene.level.Start();
	Bounds left, right;	// Of the feet.
	for (int i = 0; i < 70; ++i)
	{
		scene.level.Update(1.f / 60.f);
		left.Add(glm::vec3(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "foot.L")[3]));
		right.Add(glm::vec3(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "foot.R")[3]));
	}
	for (const Bounds& foot : { left, right })
	{
		CHECK(foot.max.z - foot.min.z > 0.2f);
		CHECK(foot.max.z - foot.min.z < 2.f);
		CHECK(foot.max.y - foot.min.y > 0.03f);
		CHECK(foot.min.y > -0.05f);
	}

	// He stops. No foot jumps on the way, also when he goes on before he stands still.
	glm::vec3 last(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "foot.L")[3]);
	float largestStep = 0.f;
	for (int i = 0; i < 60; ++i)
	{
		CHECK(scene.Play(i < 10 || i >= 30 ? "Idle_PortArms" : "Walk_PortArms", { .fade = 0.3f }));
		scene.level.Update(1.f / 60.f);
		const glm::vec3 foot(AnimationSystem::GetJointMatrix(scene.GetContext(), scene.entity, "foot.L")[3]);
		largestStep = std::max(largestStep, glm::distance(foot, last));
		last = foot;
	}
	CHECK(largestStep > 0.001f);
	CHECK(largestStep < 0.08f);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Layers play over the rest of the body", "[animation]")
{
	// The hips carry a spine with an arm, and a leg. In 'All' every joint goes along X, 1 per second, in 'Wave' along Y, 1 per
	// second. 'Short' is as Wave, for half a second.
	const char* const names[] = { "hips", "leg", "spine", "arm" };
	auto pSkeleton = std::make_shared<Skeleton>();
	pSkeleton->joints.resize(4);
	for (int i = 0; i < 4; ++i)
		pSkeleton->joints[i].name = names[i];
	pSkeleton->joints[1].parent = pSkeleton->joints[2].parent = 0;
	pSkeleton->joints[3].parent = 2;
	const auto makeClip = [&](const std::string& name, const glm::vec3& direction, float length)
		{
			AnimationClip clip;
			clip.name = name;
			clip.length = length;
			clip.poseCount = 2;
			clip.joints = { "hips", "leg", "spine", "arm" };
			clip.poses.resize(4, MakePose(glm::vec3(0.f)));
			clip.poses.resize(8, MakePose(direction * length));
			return clip;
		};
	auto pSet = std::make_shared<AnimationSet>();
	pSet->pSkeleton = pSkeleton;
	pSet->clips = { makeClip("All", { 1.f, 0.f, 0.f }, 100.f), makeClip("Wave", { 0.f, 1.f, 0.f }, 100.f), makeClip("Short", { 0.f, 1.f, 0.f }, 0.5f) };
	AnimationClip onlyArm = makeClip("OnlyArm", { 0.f, 0.f, 1.f }, 100.f);
	onlyArm.joints = { "arm" };
	onlyArm.poses = { MakePose({ 0.f, 0.f, 5.f }), MakePose({ 0.f, 0.f, 5.f }) };
	pSet->clips.push_back(onlyArm);
	Animations::Set("@TestBody", pSet);

	Test::ErrorLogCounter errors;
	AnimatedLevel scene({ .animation = "All", .layers = { "spine" } }, "@TestBody");
	Level& level = scene.level;
	level.Start();
	level.Update(0.f);
	level.Update(1.f);
	const auto isAt = [&](int joint, float x, float y)
		{
			const glm::vec3 position = scene.GetPose().joints[joint].pose.position;
			INFO(names[joint] << ": " << position.x << ", " << position.y);
			CHECK(glm::distance(glm::vec2(position), glm::vec2(x, y)) < 1e-4f);
		};
	const auto isFinished = [&](uint32 layer) { return AnimationSystem::IsFinished(scene.GetContext(), scene.entity, layer); };
	const auto getAnimation = [&](uint32 layer) { return AnimationSystem::GetAnimation(scene.GetContext(), scene.entity, layer); };
	const auto stop = [&](const AnimationStopParams& params) { AnimationSystem::Stop(scene.GetContext(), scene.entity, params); };
	for (int joint = 0; joint < 4; ++joint)
		isAt(joint, 1.f, 0.f);	// A layer that plays nothing does nothing.

	SECTION("Only its joints change")
	{
		CHECK(scene.Play("Wave", { .layer = 1 }));
		CHECK(getAnimation(0) == "All");
		CHECK(getAnimation(1) == "Wave");
		level.Update(0.f);
		level.Update(1.f);
		isAt(0, 2.f, 0.f);
		isAt(1, 2.f, 0.f);
		isAt(2, 0.f, 1.f);
		isAt(3, 0.f, 1.f);
		CHECK(scene.Play("Wave", { .layer = 1 }));	// Does not start over.
		level.Update(1.f);
		isAt(3, 0.f, 2.f);

		// Layer 0 fades below it, and the layer does not notice.
		CHECK(scene.Play("Wave", { .fade = 1.f }));
		level.Update(0.f);
		level.Update(0.5f);
		isAt(1, 1.75f, 0.25f);
		isAt(3, 0.f, 2.5f);

		// A joint that the animation does not move is that of the layer below.
		CHECK(scene.Play("OnlyArm", { .layer = 1 }));
		level.Update(0.f);
		CHECK(scene.GetPose().joints[2].pose.position == scene.GetPose().joints[1].pose.position);
		CHECK(scene.GetPose().joints[3].pose.position.z == 5.f);
	}
	SECTION("Fade in and out")
	{
		CHECK(scene.Play("Wave", { .layer = 1, .fade = 1.f }));
		level.Update(0.f);
		isAt(3, 1.f, 0.f);
		level.Update(0.5f);
		isAt(1, 1.5f, 0.f);
		isAt(3, 0.75f, 0.25f);	// Half-way between (1.5, 0) and (0, 0.5).
		level.Update(0.5f);
		isAt(3, 0.f, 1.f);
		stop({ .layer = 1, .fade = 1.f });
		CHECK(getAnimation(1).empty());
		level.Update(0.5f);
		isAt(1, 2.5f, 0.f);
		isAt(3, 1.25f, 0.75f);	// It plays on meanwhile.
		stop({ .layer = 1, .fade = 1.f });	// It does already.
		level.Update(0.5f);
		isAt(3, 3.f, 0.f);

		// Stopped while it fades in: from the pose of that moment.
		CHECK(scene.Play("Wave", { .layer = 1, .fade = 1.f }));
		level.Update(0.f);
		level.Update(0.5f);
		isAt(3, 1.75f, 0.25f);
		stop({ .layer = 1, .fade = 1.f });
		level.Update(0.f);
		isAt(3, 1.75f, 0.25f);
		stop({ .layer = 1 });	// Now at once.
		level.Update(0.f);
		isAt(3, 3.5f, 0.f);
	}
	SECTION("One that does not loop goes away by itself")
	{
		CHECK(scene.Play("Short", { .layer = 1, .fade = 0.2f, .loop = false }));
		level.Update(0.f);
		level.Update(0.4f);
		isAt(3, 0.f, 0.4f);
		CHECK_FALSE(isFinished(1));
		level.Update(0.1f);
		isAt(3, 0.f, 0.5f);
		CHECK(isFinished(1));
		CHECK_FALSE(isFinished(0));
		CHECK(getAnimation(1) == "Short");	// Played last.
		level.Update(0.1f);
		isAt(3, 0.8f, 0.25f);	// Half-way between (1.6, 0) and the last pose.
		level.Update(0.1f);
		isAt(3, 1.7f, 0.f);
		level.Update(1.f);
		CHECK(isFinished(1));

		CHECK(scene.Play("Short", { .layer = 1, .loop = false }));	// Again.
		CHECK_FALSE(isFinished(1));
		level.Update(0.f);
		level.Update(0.25f);
		isAt(3, 0.f, 0.25f);
		stop({ .layer = 1 });
		CHECK_FALSE(isFinished(1));

		// Two in one frame: only the last is seen, and it fades from what was there before.
		CHECK(scene.Play("Short", { .layer = 1, .fade = 1.f }));
		CHECK(scene.Play("Wave", { .layer = 1, .fade = 1.f }));
		level.Update(0.f);
		CHECK(scene.GetPose().joints[3].pose.position == scene.GetPose().joints[1].pose.position);
	}
	SECTION("The later layer wins, also over a part of the earlier one")
	{
		scene.GetAnimator().layers = { "spine", "arm", "spine" };
		CHECK(scene.Play("Wave", { .layer = 2 }));
		level.Update(0.f);
		level.Update(1.f);
		isAt(2, 2.f, 0.f);
		isAt(3, 0.f, 1.f);
		CHECK(scene.Play("OnlyArm", { .layer = 1 }));
		CHECK(scene.Play("Short", { .layer = 3 }));
		level.Update(0.f);
		level.Update(0.25f);
		isAt(2, 0.f, 0.25f);
		isAt(3, 0.f, 0.25f);
		stop({ .layer = 3 });
		level.Update(0.f);
		isAt(3, 0.f, 1.25f);
		stop({ .layer = 2 });
		level.Update(0.f);
		CHECK(scene.GetPose().joints[3].pose.position.z == 5.f);
	}
	SECTION("Names and numbers that do not exist")
	{
		scene.GetAnimator().layers = { "tail", "spine" };
		CHECK(scene.Play("Wave", { .layer = 1 }));
		level.Update(0.f);
		level.Update(1.f);
		isAt(3, 2.f, 0.f);
		CHECK(errors.GetWarningCount() == 1);
		CHECK(scene.Play("Wave", { .layer = 2 }));	// The numbers of the others stay.
		level.Update(0.f);
		level.Update(1.f);
		isAt(3, 0.f, 1.f);
		CHECK_FALSE(scene.Play("Wave", { .layer = 3 }));
		CHECK_FALSE(scene.Play("Wave", { .layer = 3 }));
		CHECK(errors.GetWarningCount() == 2);
		CHECK_FALSE(isFinished(3));
		CHECK(getAnimation(3).empty());
		stop({ .layer = 3 });
		CHECK_FALSE(scene.Play("NoSuchAnimation", { .layer = 2 }));
		level.Update(0.f);
		isAt(3, 0.f, 1.f);	// Goes on.
		scene.GetAnimator().layers = { "spine", "spine", "spine", "spine" };
		level.Update(0.f);
		CHECK(errors.GetWarningCount() == 4);
		CHECK_FALSE(scene.Play("Wave", { .layer = 4 }));
		scene.GetAnimator().layers.clear();
		level.Update(0.f);
		isAt(3, 3.f, 0.f);
	}
	SECTION("Stopping the whole body")
	{
		stop({ .fade = 1.f });
		level.Update(0.5f);
		isAt(3, 0.75f, 0.f);
		level.Update(0.5f);
		isAt(3, 0.f, 0.f);
		level.Update(1.f);
		isAt(3, 0.f, 0.f);	// The Animator's own animation does not come back.
	}
	SECTION("An attached entity follows a joint that a layer moves")
	{
		const ECS::Entity lamp = level.CreateEntity("Lamp", scene.layer, scene.entity);
		level.GetRegistry().Add<JointAttachmentComponent>(lamp).joint = "arm";
		CHECK(scene.Play("Wave", { .layer = 1 }));
		level.Update(0.f);
		level.Update(1.f);
		const glm::vec3 position(level.GetRegistry().Get<WorldTransformComponent>(lamp).matrix[3]);
		CHECK(glm::distance(position, glm::vec3(2.f, 2.f, 0.f)) < 1e-4f);	// The hips, and twice up.
	}
	SECTION("The files change while a layer plays")
	{
		CHECK(scene.Play("Wave", { .layer = 1 }));
		level.Update(0.f);
		level.Update(1.f);
		auto pLess = std::make_shared<AnimationSet>(*pSet);
		pLess->clips.erase(pLess->clips.begin() + 1);
		Animations::Set("@TestBody", pLess);
		level.Update(0.f);
		isAt(3, 2.f, 0.f);
		Animations::Set("@TestBody", std::make_shared<AnimationSet>(*pSet));
		level.Update(0.f);
		level.Update(0.f);
		CHECK(scene.GetPose().joints[3].pose.position.x == 0.f);

		// It still fades out as it was told to.
		CHECK(scene.Play("Short", { .layer = 1, .fade = 0.2f, .loop = false }));
		level.Update(0.f);
		level.Update(0.4f);
		Animations::Set("@TestBody", std::make_shared<AnimationSet>(*pSet));
		level.Update(0.1f);
		CHECK(isFinished(1));
		CHECK(scene.GetPose().joints[3].pose.position.x == 0.f);
		level.Update(0.1f);
		const float x = scene.GetPose().joints[3].pose.position.x;
		CHECK(x > 0.f);
		CHECK(x < scene.GetPose().joints[1].pose.position.x);
	}
	SECTION("In level files")
	{
		ComponentReflection::RegisterBuiltIns();
		const LevelLoadResult loaded = LevelSerializer::FromJson(LevelSerializer::ToJson(level));
		REQUIRE(loaded.pLevel);
		CHECK(loaded.pLevel->GetRegistry().Get<AnimatorComponent>(loaded.pLevel->FindEntity("Soldier")).layers == std::vector<std::string>{ "spine" });
	}
	CHECK(errors.GetCount() == 0);
	Animations::Set("@TestBody", nullptr);
}

TEST_CASE("Animations are previewed while a level is edited", "[animation]")
{
	const TestRig rig;
	Test::ErrorLogCounter errors;
	AnimatedLevel scene({ .animation = "Move", .playOnStart = false, .layers = { "tip" } });
	Level& level = scene.level;
	const ECS::SystemContext context{ level.GetRegistry(), 0.f, false, &level };
	const std::string before = LevelSerializer::ToJson(level).dump();
	level.Update(1.f);
	level.Update(1.f);
	CHECK(scene.GetX() == 0.f);
	CHECK_FALSE(AnimationSystem::IsPreviewing(level.GetRegistry(), scene.entity));

	// Also one that does not play on start.
	AnimationSystem::SetPreview(level, scene.entity, true);
	CHECK(AnimationSystem::IsPreviewing(level.GetRegistry(), scene.entity));
	level.Update(0.f);
	level.Update(0.5f);
	CHECK(scene.GetX() == Catch::Approx(1.f));
	CHECK(AnimationSystem::Play(context, scene.entity, "Turn", { .layer = 1 }));
	CHECK(AnimationSystem::GetAnimation(context, scene.entity, 1) == "Turn");
	level.Update(0.5f);
	CHECK(scene.GetX() == Catch::Approx(2.f));	// The layer did not start it over.

	// Another animation is chosen in Properties.
	scene.GetAnimator().animation = "Turn";
	level.Update(0.f);
	level.Update(0.5f);
	CHECK(AnimationSystem::GetAnimation(context, scene.entity) == "Turn");
	CHECK(scene.GetPose().joints[0].pose.position.x == 0.f);
	CHECK(scene.GetPose().matrices[1][3].x == Catch::Approx(-std::sqrt(0.5f)));
	scene.GetAnimator().animation = "Move";
	level.Update(0.f);
	level.Update(0.5f);
	CHECK(scene.GetX() == Catch::Approx(1.f));
	CHECK(LevelSerializer::ToJson(level).dump() == before);	// Nothing of it is saved.

	AnimationSystem::SetPreview(level, scene.entity, false);
	level.Update(0.5f);
	level.Update(0.5f);
	CHECK(scene.GetX() == 0.f);

	// The game starts over, and has no preview.
	AnimationSystem::SetPreview(level, scene.entity, true);
	level.Update(0.f);
	level.Update(0.5f);
	level.Start();
	level.Update(0.5f);
	CHECK_FALSE(AnimationSystem::IsPreviewing(level.GetRegistry(), scene.entity));
	CHECK(scene.GetX() == 0.f);
	AnimationSystem::SetPreview(level, scene.entity, true);
	CHECK_FALSE(AnimationSystem::IsPreviewing(level.GetRegistry(), scene.entity));

	// Without an Animator.
	const ECS::Entity other = level.CreateEntity("Other", scene.layer);
	AnimationSystem::SetPreview(level, other, true);
	CHECK_FALSE(AnimationSystem::IsPreviewing(level.GetRegistry(), other));
	CHECK(AnimationSystem::GetAnimationNames(level.GetRegistry(), other).empty());
	CHECK_FALSE(AnimationSystem::GetSkeleton(level.GetRegistry(), other));
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("The names of an entity's animations", "[animation]")
{
	const TestRig rig;
	auto pMore = std::make_shared<AnimationSet>();
	pMore->clips = { TestRig::MakeMove("Move", 8.f), TestRig::MakeMove("Run", 8.f) };
	Animations::Set("@MoreAnimations", pMore);
	AnimatedLevel scene({ .animation = "Move", .animationFiles = { "@MoreAnimations", "" } });
	CHECK(AnimationSystem::GetAnimationNames(scene.level.GetRegistry(), scene.entity) == std::vector<std::string>{ "Move", "Turn", "Run" });
	CHECK(AnimationSystem::GetSkeleton(scene.level.GetRegistry(), scene.entity) == rig.pSkeleton);
	Animations::Set("@MoreAnimations", nullptr);
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("animation.* remote commands", "[animation][remote]")
{
	using json = nlohmann::json;
	const TestRig rig;
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	Level* pLevel = &pScenes->NewLevel("Animated");
	const LayerId layer = pLevel->GetLayers().empty() ? pLevel->CreateLayer("Default") : pLevel->GetLayers().front().id;
	const ECS::Entity soldier = pLevel->CreateEntity("Soldier", layer);
	pLevel->GetRegistry().Add<MeshComponent>(soldier).mesh = RigName;
	AnimatorComponent& animator = pLevel->GetRegistry().Add<AnimatorComponent>(soldier);
	animator.animation = "Move";
	animator.layers = { "tip" };
	const uint64 id = pLevel->GetId(soldier);
	const uint64 other = pLevel->GetId(pLevel->CreateEntity("Other", layer));
	const auto run = [](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params, 100, []() {}); };

	pScenes->Update(0.f);
	json state = run("animation.state", json::object())["result"];
	REQUIRE(state["entities"].size() == 1);
	CHECK(state["entities"][0]["id"] == id);
	CHECK(state["entities"][0]["animations"] == json{ "Move", "Turn" });
	CHECK(state["entities"][0]["isPreviewing"] == false);
	CHECK(state["entities"][0]["layers"][0]["isRunning"] == false);
	state = run("animation.state", { {"entity", id}, {"joints", true} })["result"];
	REQUIRE(state["joints"].size() == 2);
	CHECK(state["joints"][1]["name"] == "tip");
	CHECK(state["joints"][1]["parent"] == "root");
	CHECK(state["joints"][1]["position"] == json{ 0.f, 1.f, 0.f });

	// A preview.
	state = run("animation.play", { {"entity", id}, {"animation", "Turn"}, {"layer", 1}, {"loop", false} })["result"];
	CHECK(state["isPreviewing"] == true);
	CHECK(state["layers"][0]["animation"] == "Move");
	CHECK(state["layers"][1]["animation"] == "Turn");
	CHECK(state["layers"][1]["joint"] == "tip");
	pScenes->Update(0.f);
	pScenes->Update(0.5f);
	state = run("animation.state", { {"entity", id} })["result"];
	CHECK(state["layers"][0]["time"] == 0.5f);
	CHECK(state["layers"][1]["time"] == 0.5f);
	state = run("animation.play", { {"entity", id}, {"layer", 1} })["result"];
	CHECK(state["layers"][1]["animation"] == "");
	CHECK(run("animation.play", { {"entity", id}, {"preview", false} })["result"]["isPreviewing"] == false);

	// Mistakes.
	CHECK(run("animation.play", { {"entity", id}, {"animation", "Fly"} }).contains("error"));
	CHECK(run("animation.play", { {"entity", id}, {"animation", "Turn"}, {"layer", 2} }).contains("error"));
	CHECK(run("animation.play", { {"entity", other}, {"animation", "Turn"} }).contains("error"));
	CHECK(run("animation.state", { {"entity", other} }).contains("error"));

	// The game.
	pScenes->StartPlaying();
	pScenes->Update(0.f);
	state = run("animation.play", { {"entity", id}, {"animation", "Turn"}, {"loop", false} })["result"];
	CHECK(state["isPreviewing"] == false);
	pScenes->Update(0.f);
	pScenes->Update(2.f);
	state = run("animation.state", { {"entity", id} })["result"];
	CHECK(state["layers"][0]["isFinished"] == true);
	CHECK(state["layers"][0]["isRunning"] == false);
	pScenes->Release();
}
#endif

TEST_CASE("Posed bounds and positions", "[animation]")
{
	const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(SoldierFile);
	const std::shared_ptr<const AnimationSet> pSet = Animations::Get(SoldierFile);
	REQUIRE(pMesh);
	REQUIRE(pSet);
	const AnimationClip* pAim = pSet->Find("Aim");
	REQUIRE(pAim);
	const std::vector<JointPose> pose = GetClipPose(*pMesh->pSkeleton, *pAim, 0);
	const std::vector<glm::mat4> matrices = pMesh->pSkeleton->GetModelMatrices(pose);
	const std::vector<glm::vec3> positions = pMesh->GetPosedPositions(matrices);
	CHECK(GetLargestDistance(positions, SkinPositions(*pMesh, pose)) < 1e-4f);
	const Bounds tight = GetBounds(positions), posed = GetPosedBounds(pMesh->jointBounds, matrices);
	CHECK(glm::all(glm::lessThanEqual(posed.min, tight.min + 1e-4f)));
	CHECK(glm::all(glm::greaterThanEqual(posed.max, tight.max - 1e-4f)));
	CHECK(posed.max.z > pMesh->boundsMax.z + 0.2f);	// The rifle points forward, out of the box of the bind pose.
	CHECK(GetPosedBounds({}, {}).IsEmpty());
}

TEST_CASE("The soldier aims and reloads while he walks", "[animation]")
{
	Test::ErrorLogCounter errors;
	AnimatedLevel scene({ .animation = "Walk_PortArms", .layers = { "spine_01" } }, SoldierFile);
	AnimatedLevel walker({ .animation = "Walk_PortArms" }, SoldierFile);
	scene.level.Start();
	walker.level.Start();
	const auto getJoint = [](AnimatedLevel& from, const char* pName) { return AnimationSystem::GetJointMatrix(from.GetContext(), from.entity, pName); };
	const auto update = [&](int frames)
		{
			for (int i = 0; i < frames; ++i)
			{
				scene.level.Update(1.f / 60.f);
				walker.level.Update(1.f / 60.f);
				CHECK(glm::distance(getJoint(scene, "foot.L")[3], getJoint(walker, "foot.L")[3]) < 1e-4f);	// The legs do not notice.
			}
		};
	update(20);
	const glm::vec3 carried(getJoint(scene, "weapon.R")[3]);
	CHECK(scene.Play("Aim", { .layer = 1, .fade = 0.2f }));
	update(30);
	// The rifle is at the shoulder, and points forward. The right eye is behind it.
	const glm::mat4 rifle = getJoint(scene, "weapon.R");
	CHECK(rifle[3].y > carried.y + 0.2f);
	CHECK(glm::normalize(glm::vec3(rifle[1])).z > 0.95f);
	const glm::vec3 eye = glm::vec3(glm::inverse(rifle) * getJoint(scene, "eye.R")[3]);
	CHECK(std::abs(eye.x) < 0.04f);
	CHECK(eye.y < -0.05f);

	CHECK(scene.Play("Reload", { .layer = 1, .fade = 0.2f, .loop = false }));
	update(30);
	CHECK(getJoint(scene, "weapon.R")[3].y < rifle[3].y - 0.2f);
	CHECK_FALSE(AnimationSystem::IsFinished(scene.GetContext(), scene.entity, 1));
	update(200);
	CHECK(AnimationSystem::IsFinished(scene.GetContext(), scene.entity, 1));
	CHECK(glm::distance(getJoint(scene, "weapon.R")[3], getJoint(walker, "weapon.R")[3]) < 1e-4f);
	CHECK(errors.GetCount() == 0);
}

namespace
{
	// How many normals and texture coordinates from the GPU, from 'offset' on, are not those calculated here. The soldier has a
	// few vertices without a normal: theirs stays zero.
	uint32 CountWrongAttributes(const MeshAsset& mesh, const std::vector<JointPose>& pose, const std::vector<MeshAttribute>& attributes, size_t offset)
	{
		std::vector<glm::mat4> matrices = mesh.pSkeleton->GetModelMatrices(pose);
		for (size_t i = 0; i < matrices.size(); ++i)
			matrices[i] = matrices[i] * mesh.pSkeleton->joints[i].inverseBind;
		uint32 wrong = 0;
		for (size_t i = 0; i < mesh.attributes.size(); ++i)
		{
			glm::mat3 matrix(0.f);
			for (uint32 k = 0; k < SkinVertex::MaxInfluences; ++k)
				matrix += glm::mat3(matrices[mesh.skin[i].joints[k]]) * ((float)mesh.skin[i].weights[k] / 255.f);
			const glm::vec3 normal = glm::transpose(glm::inverse(matrix)) * mesh.attributes[i].normal;
			const float length = glm::length(normal);
			const glm::vec3 expected = length > 0.f ? normal / length : glm::vec3(0.f);
			const MeshAttribute& attribute = attributes[offset + i];
			// Written so that a NaN is wrong.
			if (!(glm::distance(attribute.normal, expected) < 1e-2f) || attribute.uv != mesh.attributes[i].uv)
				++wrong;
		}
		return wrong;
	}

	// Draws a level with animated soldiers, and reads back what the GPU made of them.
	class SkinningScene
	{
	public:
		SkinningScene()
			: m_Level("Skinning")
		{
			REQUIRE(m_Renderer.Init(Format::RGBA8_UNORM));
			m_Layer = m_Level.CreateLayer("Layer");
		}
		~SkinningScene() { m_Renderer.Release(); }

		ECS::Entity AddSoldier(const glm::vec3& position, const std::string& animation = "")
		{
			const ECS::Entity entity = m_Level.CreateEntity("Soldier", m_Layer);
			m_Level.GetRegistry().Get<TransformComponent>(entity).position = position;
			m_Level.GetRegistry().Add<MeshComponent>(entity).mesh = SoldierFile;
			if (!animation.empty())
				m_Level.GetRegistry().Add<AnimatorComponent>(entity).animation = animation;
			return entity;
		}
		Level& GetLevel() { return m_Level; }
		const MeshRenderer& GetRenderer() const { return m_Renderer; }

		struct Frame
		{
			std::shared_ptr<const MeshDrawList> pList;
			std::vector<uint32> visible;		// Instances per batch, after culling.
			std::vector<glm::vec3> positions;	// Of all skinned meshes.
			std::vector<MeshAttribute> attributes;
			uint32 pixels = 0;					// That a mesh covers.
		};
		// A picture from the front, of what is within 2 units of (0, 1, 0).
		Frame Draw()
		{
			constexpr uint32 Size = 64;
			RHI::Device* pDevice = RHI::GetDevice();
			RenderGraph& graph = Renderer::Get()->GetGraph();
			const glm::mat4 viewProjection = glm::orthoRH_ZO(-2.f, 2.f, -1.f, 3.f, 100.f, 0.1f) * glm::translate(glm::vec3(0.f, 0.f, -50.f));
			Frame frame;
			frame.pList = m_Renderer.Extract(graph, m_Level, viewProjection);
			const MeshDrawList& list = *frame.pList;
			REQUIRE_FALSE(list.batches.empty());

			RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Skinning Target", Size, Size, Format::RGBA8_UNORM));
			const uint64 positionsOffset = 256 * Size;
			uint64 vertexCount = 0;
			for (const MeshDrawList::Batch& batch : list.batches)
			{
				if (batch.skinnedOffset != MeshDrawList::Batch::NotSkinned)
					vertexCount = std::max<uint64>(vertexCount, batch.skinnedOffset + batch.pMesh->vertexCount);
			}
			const uint64 attributesOffset = positionsOffset + vertexCount * sizeof(glm::vec3);
			const uint64 argsOffset = attributesOffset + vertexCount * sizeof(MeshAttribute);
			RHI::Ref<RHI::Buffer> pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Skinning Readback", argsOffset + list.batches.size() * 16));
			REQUIRE(pTarget);
			REQUIRE(pReadback);

			const RGTexture target = graph.Import(pTarget);
			graph.AddPass("Meshes", RGQueue::Graphics,
				[&](RGBuilder& builder)
				{
					builder.WriteRenderTarget(target);
					MeshRenderer::DeclareReads(builder, list);
				},
				[target, pList = frame.pList](RGContext& ctx)
				{
					ctx->ClearColor(ctx.Get(target));
					ctx->SetRenderTarget(&ctx.Get(target), nullptr);
					ctx->SetViewportAndScissor(0, 0, Size, Size);
					MeshRenderer::Draw(ctx, *pList);
				});
			graph.AddPass("Readback", RGQueue::Graphics,
				[&](RGBuilder& builder)
				{
					builder.Read(target, RHI::ResourceState::CopySource);
					builder.Read(list.args, RHI::ResourceState::CopySource);
					if (vertexCount > 0)
					{
						builder.Read(list.skinnedPositions, RHI::ResourceState::CopySource);
						builder.Read(list.skinnedAttributes, RHI::ResourceState::CopySource);
					}
					builder.Write(pReadback, RHI::ResourceState::CopyDest);
					builder.SideEffect();
				},
				[=, pList = frame.pList](RGContext& ctx)
				{
					ctx->ReadbackTexture(*pReadback, ctx.Get(target));
					ctx->CopyBufferRegion(*pReadback, argsOffset, ctx.Get(pList->args), 0, pList->batches.size() * 16);
					if (vertexCount > 0)
					{
						ctx->CopyBufferRegion(*pReadback, positionsOffset, ctx.Get(pList->skinnedPositions), 0, vertexCount * sizeof(glm::vec3));
						ctx->CopyBufferRegion(*pReadback, attributesOffset, ctx.Get(pList->skinnedAttributes), 0, vertexCount * sizeof(MeshAttribute));
					}
				});
			Renderer::Get()->SubmitFrame();
			Renderer::Get()->Flush();

			const uint8* pData = (const uint8*)pReadback->Map();
			REQUIRE(pData);
			for (uint32 y = 0; y < Size; ++y)
			{
				for (uint32 x = 0; x < Size; ++x)
					frame.pixels += pData[y * 256 + x * 4 + 3] == 255 ? 1 : 0; // The alpha.
			}
			const glm::vec3* pPositions = (const glm::vec3*)(pData + positionsOffset);
			frame.positions.assign(pPositions, pPositions + vertexCount);
			const MeshAttribute* pAttributes = (const MeshAttribute*)(pData + attributesOffset);
			frame.attributes.assign(pAttributes, pAttributes + vertexCount);
			for (size_t i = 0; i < list.batches.size(); ++i)
				frame.visible.push_back(((const uint32*)(pData + argsOffset))[i * 4 + 1]);
			pReadback->Unmap();
			return frame;
		}

	private:
		Level m_Level;
		LayerId m_Layer = InvalidLayerId;
		MeshRenderer m_Renderer;
	};
}

TEST_CASE("Animated meshes are skinned on the GPU", "[gpu][animation][mesh][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	{
		const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(SoldierFile);
		REQUIRE(pMesh);
		const uint32 vertexCount = pMesh->GetVertexCount();
		const size_t submeshCount = pMesh->submeshes.size();
		SkinningScene scene;
		Level& level = scene.GetLevel();
		ECS::Registry& registry = level.GetRegistry();

		SECTION("Two poses of one mesh, as on the CPU")
		{
			const ECS::Entity walking = scene.AddSoldier(glm::vec3(-0.8f, 0.f, 0.f), "Walk_PortArms");
			const ECS::Entity idle = scene.AddSoldier(glm::vec3(0.8f, 0.f, 0.f), "Idle_PortArms");
			level.Start();
			level.Update(0.f);
			level.Update(0.3f);
			scene.Draw();	// Loads the mesh.
			const SkinningScene::Frame frame = scene.Draw();
			CHECK(scene.GetRenderer().GetLastSkinnedMeshCount() == 2);
			REQUIRE(frame.pList->batches.size() == submeshCount * 2);
			REQUIRE(frame.positions.size() == vertexCount * 2);
			CHECK(frame.pixels > 100);

			// Either entity can come first.
			const auto getExpected = [&](ECS::Entity entity) { return SkinPositions(*pMesh, registry.Get<SkeletalPoseComponent>(entity).joints); };
			const std::vector<glm::vec3> first(frame.positions.begin(), frame.positions.begin() + vertexCount);
			const std::vector<glm::vec3> second(frame.positions.begin() + vertexCount, frame.positions.end());
			const std::vector<glm::vec3> expectedWalk = getExpected(walking), expectedIdle = getExpected(idle);
			CHECK(GetLargestDistance(expectedWalk, expectedIdle) > 0.1f);
			const bool isWalkFirst = GetLargestDistance(first, expectedWalk) < GetLargestDistance(first, expectedIdle);
			CHECK(GetLargestDistance(isWalkFirst ? first : second, expectedWalk) < 1e-3f);
			CHECK(GetLargestDistance(isWalkFirst ? second : first, expectedIdle) < 1e-3f);

			REQUIRE(frame.attributes.size() == vertexCount * 2);
			CHECK(CountWrongAttributes(*pMesh, registry.Get<SkeletalPoseComponent>(walking).joints, frame.attributes, isWalkFirst ? 0 : vertexCount) == 0);
			CHECK(CountWrongAttributes(*pMesh, registry.Get<SkeletalPoseComponent>(idle).joints, frame.attributes, isWalkFirst ? vertexCount : 0) == 0);
		}

		SECTION("The bind pose gives back the mesh")
		{
			scene.AddSoldier(glm::vec3(0.f), "Rest_APose");
			level.Update(0.f);
			scene.Draw();
			const SkinningScene::Frame frame = scene.Draw();
			CHECK(GetLargestDistance(frame.positions, pMesh->positions) < 1e-3f);
			CHECK(CountWrongAttributes(*pMesh, pMesh->pSkeleton->GetBindPose(), frame.attributes, 0) == 0);
		}

		SECTION("Only with an Animator")
		{
			const ECS::Entity plain = scene.AddSoldier(glm::vec3(0.f));
			level.Update(0.f);
			scene.Draw();
			Renderer::Get()->RequestGraphDump();
			SkinningScene::Frame frame = scene.Draw();
			CHECK(scene.GetRenderer().GetLastSkinnedMeshCount() == 0);
			CHECK(frame.pList->batches.size() == submeshCount);
			CHECK(frame.pixels > 100);
			nlohmann::json graph;
			REQUIRE(Renderer::Get()->GetLastGraph(graph) > 0);
			CHECK(graph.dump().find("Mesh Skinning") == std::string::npos);

			// Next to one that is not animated.
			scene.AddSoldier(glm::vec3(0.8f, 0.f, 0.f), "Walk_PortArms");
			level.Update(0.f);
			Renderer::Get()->RequestGraphDump();
			frame = scene.Draw();
			CHECK(scene.GetRenderer().GetLastSkinnedMeshCount() == 1);
			CHECK(frame.pList->batches.size() == submeshCount * 2);
			REQUIRE(Renderer::Get()->GetLastGraph(graph) > 0);
			CHECK(graph.dump().find("Mesh Skinning") != std::string::npos);
			registry.Get<MeshComponent>(plain).visible = false;
			CHECK(scene.Draw().pList->batches.size() == submeshCount);
		}

		SECTION("Culled by the pose")
		{
			// An animation that puts the soldier 20 units further along X.
			AnimationClip clip;
			clip.name = "Away";
			clip.length = 1.f;
			clip.poseCount = 1;
			clip.joints = { pMesh->pSkeleton->joints[0].name };
			clip.poses = { pMesh->pSkeleton->joints[0].bindPose };
			clip.poses[0].pose.position.x += 20.f;
			auto pSet = std::make_shared<AnimationSet>();
			pSet->clips.push_back(clip);
			Animations::Set("@TestAway", pSet);

			const ECS::Entity soldier = scene.AddSoldier(glm::vec3(-20.f, 0.f, 0.f), "Away");
			registry.Get<AnimatorComponent>(soldier).animationFiles = { "@TestAway" };
			level.Update(0.f);
			scene.Draw();
			SkinningScene::Frame frame = scene.Draw();
			CHECK(frame.visible == std::vector<uint32>(submeshCount, 1));	// Its bind pose is out of view.
			CHECK(frame.pixels > 100);
			registry.Get<TransformComponent>(soldier).position.x = 0.f;
			level.Update(0.f);
			frame = scene.Draw();
			CHECK(frame.visible == std::vector<uint32>(submeshCount, 0));	// Its bind pose is in view.
			CHECK(frame.pixels == 0);
			Animations::Set("@TestAway", nullptr);
		}
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
