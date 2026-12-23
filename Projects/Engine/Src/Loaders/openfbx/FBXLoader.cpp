#include "PreCompiled.h"
#include "FBXLoader.h"

#include "Core/CorePlatform.h"

#pragma warning(push)
#pragma warning(disable: 4100) // ofbx.h is third-party code.
#include "Loaders/openfbx/ofbx.h"
#pragma warning(pop)
#include "Profiler/Profiler.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>

using namespace RS;

namespace
{
	struct SceneDeleter
	{
		void operator()(ofbx::IScene* pScene) const { pScene->destroy(); }
	};
	using ScenePtr = std::unique_ptr<ofbx::IScene, SceneDeleter>;

	// Null, and logged, if it cannot be read.
	ScenePtr LoadScene(const std::string& path, bool isInternalPath, bool withAnimations)
	{
		const CorePlatform::BinaryFile file = CorePlatform::LoadBinaryFile(Engine::GetDataFilePath(isInternalPath) + RS_MODEL_PATH + path);
		if (!file.pData)
			return nullptr; // Logged.

		// Ignoring certain nodes will only stop them from being processed not tokenised(i.e.they will still be in the tree)
		// IGNORE_BLEND_SHAPES is not used: it ignores skins too.
		ofbx::LoadFlags flags =
			ofbx::LoadFlags::IGNORE_CAMERAS |
			ofbx::LoadFlags::IGNORE_LIGHTS |
			ofbx::LoadFlags::IGNORE_POSES |
			ofbx::LoadFlags::IGNORE_VIDEOS;
		if (!withAnimations)
			flags = flags | ofbx::LoadFlags::IGNORE_ANIMATIONS;

		ScenePtr pScene(ofbx::load((const ofbx::u8*)file.pData.get(), (int)file.size, (ofbx::u16)flags));
		if (!pScene)
			RS_LOG_ERROR("FBXLoader: '{}' could not be read: {}", path, ofbx::getError());
		return pScene;
	}

	glm::dmat4 ToGlm(const ofbx::DMatrix& matrix)
	{
		return glm::make_mat4(matrix.m);
	}

	// From the file's space to meters with Y up.
	glm::dmat4 GetConversion(const ofbx::IScene& scene)
	{
		const ofbx::GlobalSettings& settings = *scene.getGlobalSettings();
		glm::dmat4 conversion = glm::scale(glm::dmat4(1.0), glm::dvec3(settings.UnitScaleFactor > 0.f ? settings.UnitScaleFactor * 0.01 : 0.01));
		if (settings.UpAxis == ofbx::UpVector_AxisZ)
			conversion = glm::rotate(conversion, glm::radians(-90.0), glm::dvec3(1.0, 0.0, 0.0));
		else if (settings.UpAxis == ofbx::UpVector_AxisX)
			conversion = glm::rotate(conversion, glm::radians(90.0), glm::dvec3(0.0, 0.0, 1.0));
		return conversion;
	}

	// The nodes of a file that are joints, each after its parent.
	struct JointNodes
	{
		std::vector<const ofbx::Object*> nodes;
		std::vector<uint32> parents;	// Skeleton::NoJoint for one without.
		std::unordered_map<const ofbx::Object*, uint32> indices;

		// The joint that the node hangs on, or is. NoJoint if there is none.
		uint32 FindNearest(const ofbx::Object* pNode) const
		{
			for (; pNode; pNode = pNode->getParent())
			{
				if (const auto it = indices.find(pNode); it != indices.end())
					return it->second;
			}
			return Skeleton::NoJoint;
		}
	};

	// Bones, what skins follow, everything above them, and the empty nodes below them, which are often places to hold things.
	JointNodes CollectJoints(const ofbx::IScene& scene)
	{
		std::vector<const ofbx::Object*> candidates;	// In the order of the file.
		const ofbx::Object* const* ppObjects = scene.getAllObjects();
		for (int i = 0; i < scene.getAllObjectCount(); ++i)
			candidates.push_back(ppObjects[i]);

		std::unordered_map<const ofbx::Object*, bool> isJoint;
		const auto addWithParents = [&](const ofbx::Object* pNode)
			{
				for (; pNode && pNode->getType() != ofbx::Object::Type::ROOT; pNode = pNode->getParent())
					isJoint[pNode] = true;
			};
		for (const ofbx::Object* pObject : candidates)
		{
			if (pObject->getType() == ofbx::Object::Type::LIMB_NODE)
				addWithParents(pObject);
			else if (pObject->getType() == ofbx::Object::Type::CLUSTER)
				addWithParents(static_cast<const ofbx::Cluster*>(pObject)->getLink());
		}
		std::vector<const ofbx::Object*> emptyNodes;
		for (const ofbx::Object* pObject : candidates)
		{
			if (pObject->getType() != ofbx::Object::Type::NULL_NODE || isJoint.contains(pObject))
				continue;
			for (const ofbx::Object* pParent = pObject->getParent(); pParent; pParent = pParent->getParent())
			{
				if (isJoint.contains(pParent))
				{
					emptyNodes.push_back(pObject);
					break;
				}
			}
		}
		for (const ofbx::Object* pNode : emptyNodes)
			addWithParents(pNode);

		// Parents first: a node is added once its parent is.
		JointNodes joints;
		const std::function<void(const ofbx::Object*)> add = [&](const ofbx::Object* pNode)
			{
				if (joints.indices.contains(pNode))
					return;
				uint32 parent = Skeleton::NoJoint;
				if (const ofbx::Object* pParent = pNode->getParent(); pParent && isJoint.contains(pParent))
				{
					add(pParent);
					parent = joints.indices[pParent];
				}
				joints.indices[pNode] = (uint32)joints.nodes.size();
				joints.nodes.push_back(pNode);
				joints.parents.push_back(parent);
			};
		for (const ofbx::Object* pObject : candidates)
		{
			if (isJoint.contains(pObject))
				add(pObject);
		}
		return joints;
	}

	bool HasSkin(const ofbx::IScene& scene)
	{
		for (int i = 0; i < scene.getMeshCount(); ++i)
		{
			const ofbx::Skin* pSkin = scene.getMesh(i)->getSkin();
			for (int cluster = 0; pSkin && cluster < pSkin->getClusterCount(); ++cluster)
			{
				if (pSkin->getCluster(cluster)->getLink())
					return true;
			}
		}
		return false;
	}

	// The joints of a file with a skin, and where its meshes are in the bind pose.
	struct SkinnedScene
	{
		glm::dmat4 conversion = glm::dmat4(1.0);
		JointNodes joints;
		std::vector<glm::dmat4> binds;	// From each joint to the model.

		SkinnedScene(const ofbx::IScene& scene, const std::string& path)
			: conversion(GetConversion(scene)), joints(CollectJoints(scene))
		{
			// Each cluster says where its joint was when the skin was made.
			std::vector<bool> isKnown(joints.nodes.size(), false);
			binds.resize(joints.nodes.size());
			bool differs = false;
			for (int i = 0; i < scene.getMeshCount(); ++i)
			{
				const ofbx::Skin* pSkin = scene.getMesh(i)->getSkin();
				for (int c = 0; pSkin && c < pSkin->getClusterCount(); ++c)
				{
					const ofbx::Cluster& cluster = *pSkin->getCluster(c);
					if (!cluster.getLink())
						continue;
					const uint32 joint = joints.indices.at(cluster.getLink());
					const glm::dmat4 bind = conversion * ToGlm(cluster.getTransformLinkMatrix());
					if (!isKnown[joint])
						binds[joint] = bind;
					else
						differs |= glm::distance(glm::dvec3(bind[3]), glm::dvec3(binds[joint][3])) > 0.001;
					isKnown[joint] = true;
				}
			}
			if (differs)
				RS_LOG_WARNING("FBXLoader: the meshes in '{}' were bound to the skeleton in different poses. The pose of the first one is used.", path);
			for (size_t joint = 0; joint < joints.nodes.size(); ++joint)
			{
				if (isKnown[joint])
					continue;
				const glm::dmat4 local = ToGlm(joints.nodes[joint]->getLocalTransform());
				binds[joint] = (joints.parents[joint] == Skeleton::NoJoint ? conversion : binds[joints.parents[joint]]) * local;
			}
		}

		std::shared_ptr<const Skeleton> MakeSkeleton() const
		{
			auto pSkeleton = std::make_shared<Skeleton>();
			for (size_t i = 0; i < joints.nodes.size(); ++i)
			{
				Skeleton::Joint joint;
				joint.name = joints.nodes[i]->name;
				joint.parent = joints.parents[i];
				joint.bindPose = DecomposeTransform(glm::mat4(joint.parent == Skeleton::NoJoint ? binds[i] : glm::inverse(binds[joint.parent]) * binds[i]));
				joint.inverseBind = glm::mat4(glm::inverse(binds[i]));
				pSkeleton->joints.push_back(std::move(joint));
			}
			return pSkeleton;
		}

		// From the vertices of 'mesh' to the model in the bind pose.
		glm::dmat4 GetMeshBind(const ofbx::Mesh& mesh) const
		{
			const glm::dmat4 geometric = ToGlm(mesh.getGeometricMatrix());
			const ofbx::Skin* pSkin = mesh.getSkin();
			for (int c = 0; pSkin && c < pSkin->getClusterCount(); ++c)
			{
				// Its Transform goes from the mesh to the joint.
				const ofbx::Cluster& cluster = *pSkin->getCluster(c);
				if (cluster.getLink())
					return conversion * ToGlm(cluster.getTransformLinkMatrix()) * ToGlm(cluster.getTransformMatrix()) * geometric;
			}
			// Without a skin it hangs on a joint, which may not be in its bind pose in the file.
			const glm::dmat4 world = ToGlm(mesh.getGlobalTransform());
			const uint32 joint = joints.FindNearest(&mesh);
			if (joint == Skeleton::NoJoint)
				return conversion * world * geometric;
			return binds[joint] * glm::inverse(ToGlm(joints.nodes[joint]->getGlobalTransform())) * world * geometric;
		}

		// Per control point of the mesh.
		std::vector<SkinVertex> MakeSkin(const ofbx::Mesh& mesh, int controlPointCount) const
		{
			std::vector<std::vector<std::pair<uint32, float>>> influences(controlPointCount);
			const ofbx::Skin* pSkin = mesh.getSkin();
			for (int c = 0; pSkin && c < pSkin->getClusterCount(); ++c)
			{
				const ofbx::Cluster& cluster = *pSkin->getCluster(c);
				const int count = std::min(cluster.getIndicesCount(), cluster.getWeightsCount());
				if (!cluster.getLink() || count == 0) // Its lists cannot be asked for when they are empty.
					continue;
				const uint32 joint = joints.indices.at(cluster.getLink());
				const int* pIndices = cluster.getIndices();
				const double* pWeights = cluster.getWeights();
				for (int i = 0; i < count; ++i)
				{
					if (pIndices[i] >= 0 && pIndices[i] < controlPointCount)
						influences[pIndices[i]].push_back({ joint, (float)pWeights[i] });
				}
			}
			const uint32 nearest = joints.FindNearest(&mesh);
			std::vector<SkinVertex> skin;
			skin.reserve(controlPointCount);
			for (std::vector<std::pair<uint32, float>>& vertex : influences)
			{
				if (vertex.empty())
					vertex.push_back({ nearest == Skeleton::NoJoint ? 0 : nearest, 1.f });
				skin.push_back(SkinVertex::Make(std::move(vertex)));
			}
			return skin;
		}
	};

	// A property of a node over time, for times that only go up. Straight lines between the keys.
	class Track
	{
	public:
		Track(const ofbx::AnimationLayer& layer, const ofbx::Object& node, const char* pProperty, const ofbx::DVec3& fallback)
			: m_Fallback(fallback)
		{
			const ofbx::AnimationCurveNode* pNode = layer.getCurveNode(node, pProperty);
			for (int i = 0; pNode && i < 3; ++i)
			{
				m_pCurves[i] = pNode->getCurve(i);
				if (m_pCurves[i] && m_pCurves[i]->getKeyCount() == 0) // Its keys cannot be asked for.
					m_pCurves[i] = nullptr;
			}
		}

		bool IsAnimated() const { return m_pCurves[0] || m_pCurves[1] || m_pCurves[2]; }

		void AddTimeRange(double& from, double& to) const
		{
			for (const ofbx::AnimationCurve* pCurve : m_pCurves)
			{
				if (!pCurve)
					continue;
				from = std::min(from, ofbx::fbxTimeToSeconds(pCurve->getKeyTime()[0]));
				to = std::max(to, ofbx::fbxTimeToSeconds(pCurve->getKeyTime()[pCurve->getKeyCount() - 1]));
			}
		}

		ofbx::DVec3 Sample(double seconds)
		{
			return { SampleCurve(0, seconds, m_Fallback.x), SampleCurve(1, seconds, m_Fallback.y), SampleCurve(2, seconds, m_Fallback.z) };
		}

	private:
		double SampleCurve(int axis, double seconds, double fallback)
		{
			const ofbx::AnimationCurve* pCurve = m_pCurves[axis];
			if (!pCurve)
				return fallback;
			const ofbx::i64* pTimes = pCurve->getKeyTime();
			const float* pValues = pCurve->getKeyValue();
			const int last = pCurve->getKeyCount() - 1;
			int& key = m_Keys[axis];
			while (key < last && ofbx::fbxTimeToSeconds(pTimes[key + 1]) <= seconds)
				++key;
			const double start = ofbx::fbxTimeToSeconds(pTimes[key]);
			if (key == last || seconds <= start)
				return pValues[key];
			const double t = (seconds - start) / (ofbx::fbxTimeToSeconds(pTimes[key + 1]) - start);
			return pValues[key] * (1.0 - t) + pValues[key + 1] * t;
		}

		const ofbx::AnimationCurve* m_pCurves[3] = {};
		int m_Keys[3] = {};		// The last one that is not after the time.
		ofbx::DVec3 m_Fallback;
	};

	AnimationClip MakeClip(const ofbx::AnimationStack& stack, const JointNodes& joints, const glm::dmat4& conversion, const std::string& path)
	{
		AnimationClip clip;
		clip.name = stack.name;
		const ofbx::AnimationLayer* pLayer = stack.getLayer(0);
		if (!pLayer)
			return clip;
		if (stack.getLayer(1))
			RS_LOG_WARNING("FBXLoader: animation '{}' in '{}' has several layers. Only the first is used.", clip.name, path);

		struct JointTracks { const ofbx::Object* pNode; bool isRoot; Track translation, rotation, scaling; };
		std::vector<JointTracks> tracks;
		double from = std::numeric_limits<double>::max(), to = std::numeric_limits<double>::lowest();
		for (size_t i = 0; i < joints.nodes.size(); ++i)
		{
			const ofbx::Object& node = *joints.nodes[i];
			JointTracks track{ &node, joints.parents[i] == Skeleton::NoJoint,
				Track(*pLayer, node, "Lcl Translation", node.getLocalTranslation()),
				Track(*pLayer, node, "Lcl Rotation", node.getLocalRotation()),
				Track(*pLayer, node, "Lcl Scaling", node.getLocalScaling()) };
			if (!track.translation.IsAnimated() && !track.rotation.IsAnimated() && !track.scaling.IsAnimated())
				continue;
			track.translation.AddTimeRange(from, to);
			track.rotation.AddTimeRange(from, to);
			track.scaling.AddTimeRange(from, to);
			clip.joints.push_back(node.name);
			tracks.push_back(std::move(track));
		}
		if (tracks.empty())
			return clip;

		const double length = to - from;
		clip.length = (float)length;
		clip.poseCount = (uint32)std::lround(length * AnimationClip::PosesPerSecond) + 1;
		if (length > 0.0)
			clip.poseCount = std::max(clip.poseCount, 2u);
		clip.poses.resize((size_t)clip.poseCount * tracks.size());
		for (size_t joint = 0; joint < tracks.size(); ++joint)
		{
			JointTracks& track = tracks[joint];
			for (uint32 i = 0; i < clip.poseCount; ++i)
			{
				const double time = clip.poseCount > 1 ? from + length * i / (clip.poseCount - 1) : from;
				glm::dmat4 local = ToGlm(track.pNode->evalLocal(track.translation.Sample(time), track.rotation.Sample(time), track.scaling.Sample(time)));
				if (track.isRoot)
					local = conversion * local;
				JointPose& pose = clip.poses[i * tracks.size() + joint];
				pose = DecomposeTransform(glm::mat4(local));
				// The same rotation has two quaternions. Neighbours that are close can be blended without a check.
				if (i > 0 && glm::dot(pose.pose.rotation, clip.poses[(i - 1) * tracks.size() + joint].pose.rotation) < 0.f)
					pose.pose.rotation = -pose.pose.rotation;
			}
		}
		return clip;
	}
}

Mesh* RS::FBXLoader::Load(const std::string& path, bool isInternalPath)
{
	RS_PROFILE_SCOPE_G("Assets", "Load FBX", 0);
	const ScenePtr pScene = LoadScene(path, isInternalPath, false);
	if (!pScene)
		return nullptr;

	int meshCount = pScene->getMeshCount();
	if (meshCount <= 0)
	{
		RS_LOG_ERROR("FBXLoader: there is no mesh in '{}'.", path);
		return nullptr;
	}

	Mesh* pMesh = new Mesh();
	std::optional<SkinnedScene> skinned;
	if (HasSkin(*pScene))
	{
		skinned.emplace(*pScene, path);
		if (skinned->joints.nodes.size() <= Skeleton::MaxJoints)
			pMesh->pSkeleton = skinned->MakeSkeleton();
		else
			RS_LOG_WARNING("FBXLoader: '{}' has {} joints, but there can be {}. It is loaded without its skeleton.", path, skinned->joints.nodes.size(), Skeleton::MaxJoints);
	}

	// The triangles of each material, from every mesh in the file. Without materials: one part without a name.
	std::vector<const ofbx::Material*> materials;
	std::vector<std::vector<Vertex>> vertices;
	std::vector<std::vector<SkinVertex>> skins;	// The same, with a skeleton.
	for (int meshIndex = 0; meshIndex < meshCount; ++meshIndex)
	{
		const ofbx::Mesh& mesh = *pScene->getMesh(meshIndex);
		const ofbx::GeometryData& geom = mesh.getGeometryData();
		const ofbx::Vec3Attributes positions = geom.getPositions();
		const ofbx::Vec3Attributes normals = geom.getNormals();
		const ofbx::Vec2Attributes uvs = geom.getUVs();

		glm::dmat4 bind(1.0);
		glm::dmat3 normalBind(1.0);
		std::vector<SkinVertex> skin;
		if (skinned)
		{
			bind = skinned->GetMeshBind(mesh);
			normalBind = glm::transpose(glm::inverse(glm::dmat3(bind)));
			if (pMesh->pSkeleton)
				skin = skinned->MakeSkin(mesh, positions.values_count);
		}

		// A partition has the polygons of one of the mesh's materials. They can have more than three corners.
		std::vector<int> triangles;
		for (int partitionIndex = 0; partitionIndex < geom.getPartitionCount(); ++partitionIndex)
		{
			const ofbx::GeometryPartition& partition = geom.getPartition(partitionIndex);
			if (partition.polygon_count == 0)
				continue;
			const ofbx::Material* pMaterial = partitionIndex < mesh.getMaterialCount() ? mesh.getMaterial(partitionIndex) : nullptr;
			const size_t part = std::find(materials.begin(), materials.end(), pMaterial) - materials.begin();
			if (part == materials.size())
			{
				materials.push_back(pMaterial);
				vertices.emplace_back();
				skins.emplace_back();
			}

			for (int polygonIndex = 0; polygonIndex < partition.polygon_count; ++polygonIndex)
			{
				const ofbx::GeometryPartition::Polygon& polygon = partition.polygons[polygonIndex];
				if (polygon.vertex_count < 3)
					continue;
				triangles.resize(3 * (size_t)(polygon.vertex_count - 2));
				const int indexCount = ofbx::triangulate(geom, polygon, triangles.data());
				for (int i = 0; i < indexCount; ++i)
				{
					const int index = triangles[i];
					Vertex vertex;
					ofbx::Vec3 position = positions.get(index);
					if (skinned)
					{
						const glm::vec3 converted(bind * glm::dvec4(position.x, position.y, position.z, 1.0));
						position = { converted.x, converted.y, converted.z };
					}
					vertex.position.SetData(&position.x);
					if (normals.values)
					{
						ofbx::Vec3 normal = normals.get(index);
						if (skinned)
						{
							const glm::dvec3 turned = normalBind * glm::dvec3(normal.x, normal.y, normal.z);
							const double length = glm::length(turned);
							const glm::vec3 converted(length > 0.0 ? turned / length : turned);
							normal = { converted.x, converted.y, converted.z };
						}
						vertex.normal.SetData(&normal.x);
					}
					if (uvs.values)
					{
						const ofbx::Vec2 uv = uvs.get(index);
						vertex.uv.SetData(&uv.x);
					}
					vertices[part].push_back(vertex);
					if (pMesh->pSkeleton)
						skins[part].push_back(skin[positions.indices ? positions.indices[index] : index]);
				}
			}
		}
	}

	for (size_t part = 0; part < materials.size(); ++part)
	{
		if (vertices[part].empty())
			continue;
		pMesh->parts.push_back({ materials[part] ? materials[part]->name : "", (uint32)pMesh->vertices.size(), (uint32)vertices[part].size() });
		pMesh->vertices.insert(pMesh->vertices.end(), vertices[part].begin(), vertices[part].end());
		pMesh->skin.insert(pMesh->skin.end(), skins[part].begin(), skins[part].end());
	}
	return pMesh;
}

std::shared_ptr<AnimationSet> RS::FBXLoader::LoadAnimations(const std::string& path, bool isInternalPath)
{
	RS_PROFILE_SCOPE_G("Assets", "Load Animations", 0);
	const ScenePtr pScene = LoadScene(path, isInternalPath, true);
	if (!pScene)
		return nullptr;

	const JointNodes joints = CollectJoints(*pScene);
	const glm::dmat4 conversion = GetConversion(*pScene);
	auto pSet = std::make_shared<AnimationSet>();
	if (HasSkin(*pScene) && joints.nodes.size() <= Skeleton::MaxJoints)
		pSet->pSkeleton = SkinnedScene(*pScene, path).MakeSkeleton();
	for (int i = 0; i < pScene->getAnimationStackCount(); ++i)
	{
		AnimationClip clip = MakeClip(*pScene->getAnimationStack(i), joints, conversion, path);
		if (clip.poseCount > 0)
			pSet->clips.push_back(std::move(clip));
	}

	// "Armature|Walk" is called "Walk", unless another one would be too.
	const auto getShortName = [](const std::string& name) { return name.substr(name.find_last_of('|') + 1); };
	std::map<std::string, int> counts;
	for (const AnimationClip& clip : pSet->clips)
		++counts[getShortName(clip.name)];
	for (AnimationClip& clip : pSet->clips)
	{
		const std::string shortName = getShortName(clip.name);
		if (!shortName.empty() && counts[shortName] == 1)
			clip.name = shortName;
	}
	return pSet;
}
