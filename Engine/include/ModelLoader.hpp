#pragma once
/*
 * ModelLoader.hpp - loads a .gltf / .glb file into plain CPU data (uses cgltf + stb_image).
 *
 * WHAT IT IS
 *   Think of it as unpacking a box. You hand it a model file, and it gives you
 *   everything inside as ordinary arrays: vertices, indices, materials, images,
 *   and where each piece sits in the scene. It does NOT call Sokol or OpenGL,
 *   so you can construct it on any thread. Upload to the GPU on the main thread.
 *
 * QUICK START
 *   ModelLoader model("assets/House.glb");
 *   if (!model.Ok()) { // see model.Status() for why }
 *
 *   // 1) Upload geometry. One shared vertex buffer and one shared index buffer.
 *   sg_buffer_desc vb{}; vb.data = { model.Vertices().data(), model.VertexBytes() };
 *   sg_buffer_desc ib{}; ib.usage.index_buffer = true;
 *                        ib.data = { model.Indices().data(), model.IndexBytes() };
 *
 *   // 2) Pipeline needs: layout.buffers[0].stride = sizeof(Vertex),
 *   //    attrs: pos (FLOAT3) at offsetof(Vertex,pos), normal (FLOAT3) at
 *   //    offsetof(Vertex,normal), uv (FLOAT2) at offsetof(Vertex,uv),
 *   //    and index_type = SG_INDEXTYPE_UINT32.
 *
 *   // 3) Upload textures: loop model.Images() (see Image.hpp), then
 *   //    model.TakeImages() to free the RAM.
 *
 *   // 4) Draw. A model is made of INSTANCES -> MESHES -> SUBMESHES:
 *   for (const MeshInstance& inst : model.Instances()) {
 *       // inst.world = where this piece sits (16 floats, column-major).
 *       // With GLM: glm::make_mat4(inst.world). Apply uniforms BEFORE the draws.
 *       const MeshRange& mr = model.Meshes()[inst.mesh];
 *       for (uint32_t i = 0; i < mr.subMeshCount; ++i) {
 *           const SubMesh& s = model.SubMeshes()[mr.firstSubMesh + i];
 *           // s.material >= 0 -> model.Materials()[s.material]  (else use a default)
 *           sg_draw(s.firstIndex, s.indexCount, 1);
 *       }
 *   }
 *
 *   // 5) Camera helper: model.Center() and model.Radius() tell you where to look
 *   //    and how far to stand back.
 *
 * HOW THE DATA IS ORGANIZED
 *   Vertices()   all vertices of all meshes in ONE array (pos, normal, uv).
 *   Indices()    all triangles of all meshes in ONE array. Already offset, so they
 *                point into Vertices() correctly. Draw ranges come from SubMeshes().
 *   SubMeshes()  one entry = one draw call (a glTF "primitive"): an index range
 *                plus which material it uses.
 *   Meshes()     groups of submeshes (a glTF "mesh"). Index = the mesh id.
 *   Instances()  the scene nodes: "put mesh #N here with this matrix".
 *                The same mesh can appear many times with no duplicated data.
 *   Materials()  colors and which texture slots to use. Texture numbers are
 *                indices into Images(), or -1 for none.
 *   Images()     decoded textures, RGBA8. The srgb flag is set for you.
 *
 * CACHE
 *   The first load of "House.glb" writes "House.glb.cache" next to it (geometry,
 *   materials, instances, bounds. NOT pixels, so it stays small). Later loads read
 *   the cache instead of parsing glTF. It is ignored automatically if the model
 *   file changes or if kVersion in ModelLoader.cpp changes. Delete the .cache
 *   files any time. Pass useCache = false to never create them.
 *
 * NOT LOADED YET
 *   Animations, skinning, tangents, sampler settings (wrap/filter), mipmaps,
 *   KTX2/Basis textures, and "data:" URI images.
 *
 * THREADS
 *   Different ModelLoader objects can be built on different threads at the same
 *   time. A single object is not safe to touch from two threads at once.
 */
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include "Images.hpp"

struct cgltf_data;

/** One vertex, 32 bytes. Missing normals/uvs in the file are left as zeros. */
struct Vertex {
    float pos[3];
    float normal[3];
    float uv[2];
};

/** One draw call: a range of Indices() that share one material. */
struct SubMesh {
    uint32_t firstIndex;   ///< first index, pass to sg_draw as base_element
    uint32_t indexCount;   ///< number of indices, pass to sg_draw as num_elements
    int32_t  material;     ///< index into Materials(), or -1 = no material (use a default)
};

/** A group of submeshes. The array index of this struct is the "mesh id". */
struct MeshRange {
    uint32_t firstSubMesh; ///< first entry in SubMeshes()
    uint32_t subMeshCount; ///< how many entries (can be 0 if the mesh had no triangles)
    float bmin[3];         ///< smallest corner of the mesh's box (local space)
    float bmax[3];         ///< largest corner of the mesh's box (local space)
};

/** "Place mesh #mesh in the scene using this matrix." */
struct MeshInstance {
    uint32_t mesh;         ///< index into Meshes()
    float    world[16];    ///< 4x4 matrix, column-major. glm::make_mat4(world) reads it directly
};

/** Surface look (glTF metallic-roughness model). Texture fields are indices into Images(), -1 = none. */
struct Material {
    float   baseColor[4] = {1, 1, 1, 1};  ///< color multiplier (RGBA)
    float   emissive[3]  = {0, 0, 0};     ///< glow color
    float   metallic     = 1.0f;
    float   roughness    = 1.0f;
    float   alphaCutoff  = 0.5f;          ///< used when alphaMode == 1

    int32_t baseColorTex  = -1;           ///< color texture (sRGB)
    int32_t normalTex     = -1;           ///< normal map (linear)
    int32_t metalRoughTex = -1;           ///< roughness in G, metallic in B (linear)
    int32_t occlusionTex  = -1;           ///< ambient occlusion in R (linear)
    int32_t emissiveTex   = -1;           ///< glow texture (sRGB)

    uint8_t alphaMode   = 0;              ///< 0 = opaque, 1 = mask (cutout), 2 = blend (see-through)
    uint8_t doubleSided = 0;              ///< 1 = turn off back-face culling for this material
};

class ModelLoader {
public:
    /** Why a load did or did not work. */
    enum class Result {
        Empty,        ///< nothing loaded yet
        Ok,           ///< success
        ParseError,   ///< file missing or not valid glTF
        BufferError,  ///< the .bin / binary chunk could not be read
        NoMesh        ///< file is valid but contains no triangle meshes
    };

    /**
     * Load a model. Everything happens in this constructor, so there is no Read() call.
     * @param path        .glb or .gltf file path (external textures are found relative to it)
     * @param useCache    true = read/write "<path>.cache" to skip glTF parsing on later runs
     * @param loadImages  true = decode textures into Images(). Pass false if you only want
     *                    geometry (faster, and uses less RAM)
     * Always check Ok() afterwards.
     */
    explicit ModelLoader(const char* path, bool useCache = true, bool loadImages = true);

    // ---- geometry (upload these to the GPU) --------------------------------

    /** All vertices of the model, interleaved. Use stride sizeof(Vertex). */
    const std::vector<Vertex>&   Vertices()  const noexcept { return m_Vertices; }

    /** All indices (uint32). Use SG_INDEXTYPE_UINT32. Already offset into Vertices(). */
    const std::vector<uint32_t>& Indices()   const noexcept { return m_Indices; }

    /** Size of Vertices() in bytes, for sg_buffer_desc.data.size. */
    size_t VertexBytes() const noexcept { return m_Vertices.size() * sizeof(Vertex); }

    /** Size of Indices() in bytes, for sg_buffer_desc.data.size. */
    size_t IndexBytes()  const noexcept { return m_Indices.size() * sizeof(uint32_t); }

    // ---- scene structure (use these while drawing) -------------------------

    /** Draw calls. Loop these and call sg_draw(firstIndex, indexCount, 1). */
    const std::vector<SubMesh>&      SubMeshes() const noexcept { return m_SubMeshes; }

    /** Submesh groups. Index with MeshInstance::mesh. */
    const std::vector<MeshRange>&    Meshes()    const noexcept { return m_Meshes; }

    /** Where each mesh is placed. Loop these to draw the whole scene. */
    const std::vector<MeshInstance>& Instances() const noexcept { return m_Instances; }

    // ---- look and textures -------------------------------------------------

    /** Materials, indexed by SubMesh::material. */
    const std::vector<Material>&     Materials() const noexcept { return m_Materials; }

    /**
     * Decoded textures, indexed by the *Tex fields in Material. An image that failed to
     * decode is still in the list (so indices stay valid) but Ok() is false. Empty if
     * loadImages was false or after TakeImages().
     */
    const std::vector<Image>&        Images()    const noexcept { return m_Images; }

    /**
     * Hand the images over to you and clear them from the loader.
     * Call this after uploading to the GPU so the pixels stop using RAM:
     *     model.TakeImages();   // discarding the result frees the memory
     * Or keep them: std::vector<Image> mine = model.TakeImages();
     */
    std::vector<Image> TakeImages() noexcept { return std::move(m_Images); }

    // ---- size of the whole model (world space, after node transforms) ------

    /** Smallest corner of the model's box, as 3 floats (x, y, z). */
    const float* BoundsMin() const noexcept { return m_BMin; }

    /** Largest corner of the model's box, as 3 floats (x, y, z). */
    const float* BoundsMax() const noexcept { return m_BMax; }

    /** Middle of the model's box. Good as the camera's look-at target. */
    std::array<float, 3> Center() const noexcept {
        return { (m_BMin[0] + m_BMax[0]) * 0.5f,
                 (m_BMin[1] + m_BMax[1]) * 0.5f,
                 (m_BMin[2] + m_BMax[2]) * 0.5f };
    }

    /** Half the box's diagonal. Stand about 2 to 3 times this far away to see it all. */
    float Radius() const noexcept {
        float dx = m_BMax[0] - m_BMin[0];
        float dy = m_BMax[1] - m_BMin[1];
        float dz = m_BMax[2] - m_BMin[2];
        return 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    // ---- status ------------------------------------------------------------

    /** Detailed result of the load. */
    Result Status() const noexcept { return m_Status; }

    /** True if the model loaded and has at least one mesh. Check this first. */
    bool Ok() const noexcept { return m_Status == Result::Ok; }

    /** True if geometry came from the .cache file instead of parsing glTF. */
    bool FromCache() const noexcept { return m_FromCache; }

    /** The path you passed to the constructor. Handy as a key for an AssetManager. */
    const std::string& Path() const noexcept { return m_Path; }

private:
    bool ReadCache();
    void WriteCache() const;
    void Reset();
    cgltf_data* Open();
    void ReadGeometry(const cgltf_data* d);
    void ReadMaterials(const cgltf_data* d);
    void ReadInstances(const cgltf_data* d);
    void ReadImages(const cgltf_data* d);
    std::string CachePath() const { return m_Path + ".cache"; }

    std::string m_Path;
    Result m_Status = Result::Empty;
    bool   m_FromCache = false;

    std::vector<Vertex>       m_Vertices;
    std::vector<uint32_t>     m_Indices;
    std::vector<SubMesh>      m_SubMeshes;
    std::vector<MeshRange>    m_Meshes;
    std::vector<MeshInstance> m_Instances;
    std::vector<Material>     m_Materials;
    std::vector<Image>        m_Images;
    float m_BMin[3] = {0, 0, 0};
    float m_BMax[3] = {0, 0, 0};
};
