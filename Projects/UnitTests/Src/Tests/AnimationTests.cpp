#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Render/AnimationClip.h"
#include "Render/MeshAsset.h"
#include "Render/Skeleton.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <set>

/*
	Tests for skeletal animation: skin weights, skeletons, and what is loaded from FBX files. The WW1 soldier is the test file:
	four meshes on one skeleton, made in Blender, with the animations Idle, Walk and Rest.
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
		CHECK(pSet->clips.size() == 3);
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
