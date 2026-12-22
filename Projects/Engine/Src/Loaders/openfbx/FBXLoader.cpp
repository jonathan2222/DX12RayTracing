#include "PreCompiled.h"
#include "FBXLoader.h"

#include "Core/CorePlatform.h"

#pragma warning(push)
#pragma warning(disable: 4100) // ofbx.h is third-party code.
#include "Loaders/openfbx/ofbx.h"
#pragma warning(pop)
#include "Profiler/Profiler.h"

using namespace RS;

Mesh* RS::FBXLoader::Load(const std::string& path, bool isInternalPath)
{
	RS_PROFILE_SCOPE_G("Assets", "Load FBX", 0);
	std::string modelPath = Engine::GetDataFilePath(isInternalPath) + RS_MODEL_PATH + path;

	Mesh* pMesh = new Mesh();

	CorePlatform::BinaryFile pFile = CorePlatform::LoadBinaryFile(modelPath);

	// Ignoring certain nodes will only stop them from being processed not tokenised(i.e.they will still be in the tree)
	ofbx::LoadFlags flags =
//		ofbx::LoadFlags::IGNORE_MODELS |
		ofbx::LoadFlags::IGNORE_BLEND_SHAPES |
		ofbx::LoadFlags::IGNORE_CAMERAS |
		ofbx::LoadFlags::IGNORE_LIGHTS |
//		ofbx::LoadFlags::IGNORE_TEXTURES |
		ofbx::LoadFlags::IGNORE_SKIN |
		ofbx::LoadFlags::IGNORE_BONES |
		ofbx::LoadFlags::IGNORE_PIVOTS |
//		ofbx::LoadFlags::IGNORE_MATERIALS |
		ofbx::LoadFlags::IGNORE_POSES |
		ofbx::LoadFlags::IGNORE_VIDEOS |
		ofbx::LoadFlags::IGNORE_LIMBS |
//		ofbx::LoadFlags::IGNORE_MESHES |
		ofbx::LoadFlags::IGNORE_ANIMATIONS;

	ofbx::IScene* pScene = nullptr;

	pScene = ofbx::load((const ofbx::u8*)pFile.pData.get(), (int)pFile.size, (ofbx::u16)flags);

	if (!pScene)
	{
		LOG_ERROR("[FBXLoader::Loade] Error: {}", ofbx::getError());
		delete pMesh;
		return nullptr;
	}

	// Fill mesh from scene.

	int meshCount = pScene->getMeshCount();
	if (meshCount <= 0)
	{
		LOG_ERROR("[FBXLoader::Loade] Error: No mesh was found in the file! File: {}", path.c_str());
		delete pMesh;
		return nullptr;
	}

	// The triangles of each material, from every mesh in the file. Without materials: one part without a name.
	std::vector<const ofbx::Material*> materials;
	std::vector<std::vector<Vertex>> vertices;
	for (int meshIndex = 0; meshIndex < meshCount; ++meshIndex)
	{
		const ofbx::Mesh& mesh = *pScene->getMesh(meshIndex);
		const ofbx::GeometryData& geom = mesh.getGeometryData();
		const ofbx::Vec3Attributes positions = geom.getPositions();
		const ofbx::Vec3Attributes normals = geom.getNormals();
		const ofbx::Vec2Attributes uvs = geom.getUVs();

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
					const ofbx::Vec3 position = positions.get(index);
					vertex.position.SetData(&position.x);
					if (normals.values)
					{
						const ofbx::Vec3 normal = normals.get(index);
						vertex.normal.SetData(&normal.x);
					}
					if (uvs.values)
					{
						const ofbx::Vec2 uv = uvs.get(index);
						vertex.uv.SetData(&uv.x);
					}
					vertices[part].push_back(vertex);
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
	}
	pScene->destroy();
	return pMesh;
}
