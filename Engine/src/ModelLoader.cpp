#include <cgltf.h>
#include "ModelLoader.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <type_traits>

static_assert(sizeof(Vertex) == 32);
static_assert(std::is_trivially_copyable_v<Vertex>);
static_assert(std::is_trivially_copyable_v<SubMesh>);
static_assert(std::is_trivially_copyable_v<MeshRange>);
static_assert(std::is_trivially_copyable_v<MeshInstance>);
static_assert(std::is_trivially_copyable_v<Material>);

namespace {
constexpr uint32_t kMagic   = 0x324C444D; // "MDL2"
constexpr uint32_t kVersion = 2;          // bump whenever any struct above changes

struct CacheHeader { uint32_t magic, version; uint64_t srcSize; int64_t srcTime; };

bool Stamp(const std::string& p, uint64_t& size, int64_t& time) {
    std::error_code ec;
    size = std::filesystem::file_size(p, ec);
    if (ec) return false;
    time = std::filesystem::last_write_time(p, ec).time_since_epoch().count();
    return !ec;
}

template <class T> void Put(FILE* f, const std::vector<T>& v) {
    uint32_t n = (uint32_t)v.size();
    std::fwrite(&n, sizeof n, 1, f);
    if (n) std::fwrite(v.data(), sizeof(T), n, f);
}
template <class T> bool Get(FILE* f, std::vector<T>& v) {
    uint32_t n = 0;
    if (std::fread(&n, sizeof n, 1, f) != 1 || n > (1u << 26)) return false;
    v.resize(n);
    return n == 0 || std::fread(v.data(), sizeof(T), n, f) == n;
}

int32_t TexImage(const cgltf_data* d, const cgltf_texture_view& tv) {
    return (tv.texture && tv.texture->image) ? (int32_t)cgltf_image_index(d, tv.texture->image) : -1;
}

std::string DirOf(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string() : p.substr(0, s + 1);
}
} // namespace

ModelLoader::ModelLoader(const char* path, bool useCache, bool loadImages) : m_Path(path) {
    const bool cached = useCache && ReadCache();

    // Open the file only if something is missing: no cache, or images wanted
    if (!cached || loadImages) {
        if (cgltf_data* data = Open()) {
            if (!cached) {
                ReadGeometry(data);
                ReadMaterials(data);
                ReadInstances(data);
            }
            if (loadImages) ReadImages(data);
            cgltf_free(data);
        }
    }
    if (!cached && useCache && Ok()) WriteCache();
}

void ModelLoader::Reset() {
    m_Vertices.clear(); m_Indices.clear(); m_SubMeshes.clear();
    m_Meshes.clear(); m_Instances.clear(); m_Materials.clear();
}

bool ModelLoader::ReadCache() {
    uint64_t size; int64_t time;
    if (!Stamp(m_Path, size, time)) return false;

    FILE* f = std::fopen(CachePath().c_str(), "rb");
    if (!f) return false;

    CacheHeader h{};
    bool good = std::fread(&h, sizeof h, 1, f) == 1 &&
                h.magic == kMagic && h.version == kVersion &&
                h.srcSize == size && h.srcTime == time &&
                Get(f, m_Vertices) && Get(f, m_Indices) && Get(f, m_SubMeshes) &&
                Get(f, m_Meshes) && Get(f, m_Instances) && Get(f, m_Materials) &&
                std::fread(m_BMin, sizeof m_BMin, 1, f) == 1 &&
                std::fread(m_BMax, sizeof m_BMax, 1, f) == 1;
    std::fclose(f);

    if (!good) { Reset(); return false; }
    m_Status = Result::Ok;
    m_FromCache = true;
    return true;
}

void ModelLoader::WriteCache() const {
    CacheHeader h{};
    h.magic = kMagic; h.version = kVersion;
    if (!Stamp(m_Path, h.srcSize, h.srcTime)) return;

    FILE* f = std::fopen(CachePath().c_str(), "wb");
    if (!f) return;
    std::fwrite(&h, sizeof h, 1, f);
    Put(f, m_Vertices); Put(f, m_Indices); Put(f, m_SubMeshes);
    Put(f, m_Meshes);   Put(f, m_Instances); Put(f, m_Materials);
    std::fwrite(m_BMin, sizeof m_BMin, 1, f);
    std::fwrite(m_BMax, sizeof m_BMax, 1, f);
    std::fclose(f);
}

cgltf_data* ModelLoader::Open() {
    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opts, m_Path.c_str(), &data) != cgltf_result_success) {
        if (!m_FromCache) m_Status = Result::ParseError;
        return nullptr;
    }
    if (cgltf_load_buffers(&opts, data, m_Path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        if (!m_FromCache) m_Status = Result::BufferError;
        return nullptr;
    }
    return data;
}

void ModelLoader::ReadGeometry(const cgltf_data* data) {
    size_t totalVerts = 0, totalIdx = 0, totalPrims = 0;
    for (size_t m = 0; m < data->meshes_count; ++m)
        for (size_t p = 0; p < data->meshes[m].primitives_count; ++p) {
            const cgltf_primitive& prim = data->meshes[m].primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;
            const cgltf_accessor* pos = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
            if (!pos) continue;
            totalVerts += pos->count;
            totalIdx   += prim.indices ? prim.indices->count : pos->count;
            ++totalPrims;
        }
    m_Vertices.reserve(totalVerts);
    m_Indices.reserve(totalIdx);
    m_SubMeshes.reserve(totalPrims);

    for (size_t m = 0; m < data->meshes_count; ++m) {
        MeshRange range{};
        range.firstSubMesh = (uint32_t)m_SubMeshes.size();
        for (int k = 0; k < 3; ++k) { range.bmin[k] = 1e30f; range.bmax[k] = -1e30f; }

        for (size_t p = 0; p < data->meshes[m].primitives_count; ++p) {
            const cgltf_primitive& prim = data->meshes[m].primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* pos = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
            const cgltf_accessor* nrm = cgltf_find_accessor(&prim, cgltf_attribute_type_normal,   0);
            const cgltf_accessor* uv  = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 0);
            if (!pos) continue;

            const uint32_t baseVertex = (uint32_t)m_Vertices.size();
            m_Vertices.resize(baseVertex + pos->count);   // zero-filled

            for (size_t i = 0; i < pos->count; ++i) {
                Vertex& v = m_Vertices[baseVertex + i];
                cgltf_accessor_read_float(pos, i, v.pos, 3);
                if (nrm) cgltf_accessor_read_float(nrm, i, v.normal, 3);
                if (uv)  cgltf_accessor_read_float(uv,  i, v.uv, 2);
                for (int k = 0; k < 3; ++k) {
                    range.bmin[k] = std::min(range.bmin[k], v.pos[k]);
                    range.bmax[k] = std::max(range.bmax[k], v.pos[k]);
                }
            }

            const uint32_t firstIndex = (uint32_t)m_Indices.size();
            uint32_t indexCount;
            if (prim.indices) {
                indexCount = (uint32_t)prim.indices->count;
                m_Indices.resize(firstIndex + indexCount);
                cgltf_accessor_unpack_indices(prim.indices, &m_Indices[firstIndex],
                                              sizeof(uint32_t), indexCount);
                for (uint32_t i = 0; i < indexCount; ++i) m_Indices[firstIndex + i] += baseVertex;
            } else {
                indexCount = (uint32_t)pos->count;
                m_Indices.resize(firstIndex + indexCount);
                for (uint32_t i = 0; i < indexCount; ++i) m_Indices[firstIndex + i] = baseVertex + i;
            }

            int32_t mat = prim.material ? (int32_t)cgltf_material_index(data, prim.material) : -1;
            m_SubMeshes.push_back({ firstIndex, indexCount, mat });
        }

        range.subMeshCount = (uint32_t)m_SubMeshes.size() - range.firstSubMesh;
        if (range.subMeshCount == 0)
            for (int k = 0; k < 3; ++k) range.bmin[k] = range.bmax[k] = 0.0f;
        m_Meshes.push_back(range);   // pushed even if empty, so indices match the file
    }
    m_Status = m_SubMeshes.empty() ? Result::NoMesh : Result::Ok;
}

void ModelLoader::ReadMaterials(const cgltf_data* data) {
    m_Materials.resize(data->materials_count);
    for (size_t i = 0; i < data->materials_count; ++i) {
        const cgltf_material& src = data->materials[i];
        Material& m = m_Materials[i];

        if (src.has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness& p = src.pbr_metallic_roughness;
            std::copy(p.base_color_factor, p.base_color_factor + 4, m.baseColor);
            m.metallic      = p.metallic_factor;
            m.roughness     = p.roughness_factor;
            m.baseColorTex  = TexImage(data, p.base_color_texture);
            m.metalRoughTex = TexImage(data, p.metallic_roughness_texture);
        }
        std::copy(src.emissive_factor, src.emissive_factor + 3, m.emissive);
        m.normalTex    = TexImage(data, src.normal_texture);
        m.occlusionTex = TexImage(data, src.occlusion_texture);
        m.emissiveTex  = TexImage(data, src.emissive_texture);
        m.alphaMode    = src.alpha_mode == cgltf_alpha_mode_mask  ? 1
                       : src.alpha_mode == cgltf_alpha_mode_blend ? 2 : 0;
        m.alphaCutoff  = src.alpha_cutoff;
        m.doubleSided  = src.double_sided ? 1 : 0;
    }
}

void ModelLoader::ReadInstances(const cgltf_data* data) {
    for (size_t n = 0; n < data->nodes_count; ++n) {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh) continue;
        MeshInstance inst{};
        inst.mesh = (uint32_t)cgltf_mesh_index(data, node.mesh);
        cgltf_node_transform_world(&node, inst.world);
        m_Instances.push_back(inst);
    }
    if (m_Instances.empty()) {   // meshes but no nodes: place each at the origin
        for (uint32_t m = 0; m < m_Meshes.size(); ++m) {
            MeshInstance inst{};
            inst.mesh = m;
            inst.world[0] = inst.world[5] = inst.world[10] = inst.world[15] = 1.0f;
            m_Instances.push_back(inst);
        }
    }

    // World-space bounds: push the 8 corners of each mesh box through its matrix
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    for (const MeshInstance& inst : m_Instances) {
        const MeshRange& r = m_Meshes[inst.mesh];
        if (r.subMeshCount == 0) continue;
        for (int c = 0; c < 8; ++c) {
            const float p[3] = { (c & 1) ? r.bmax[0] : r.bmin[0],
                                 (c & 2) ? r.bmax[1] : r.bmin[1],
                                 (c & 4) ? r.bmax[2] : r.bmin[2] };
            const float* w = inst.world;
            for (int k = 0; k < 3; ++k) {
                float v = w[k] * p[0] + w[4 + k] * p[1] + w[8 + k] * p[2] + w[12 + k];
                mn[k] = std::min(mn[k], v);
                mx[k] = std::max(mx[k], v);
            }
        }
    }
    for (int k = 0; k < 3; ++k) {
        m_BMin[k] = mn[k] <= mx[k] ? mn[k] : 0.0f;
        m_BMax[k] = mn[k] <= mx[k] ? mx[k] : 0.0f;
    }
}

void ModelLoader::ReadImages(const cgltf_data* data) {
    // Color maps are sRGB; normal/roughness/occlusion maps are plain numbers (linear)
    std::vector<char> srgb(data->images_count, 0);
    for (const Material& m : m_Materials) {
        if (m.baseColorTex >= 0) srgb[m.baseColorTex] = 1;
        if (m.emissiveTex  >= 0) srgb[m.emissiveTex]  = 1;
    }

    const std::string dir = DirOf(m_Path);
    m_Images.assign(data->images_count, Image{});

    for (size_t i = 0; i < data->images_count; ++i) {
        const cgltf_image& src = data->images[i];
        if (src.buffer_view) {                       // embedded in the .glb
            const uint8_t* base = (const uint8_t*)src.buffer_view->buffer->data + src.buffer_view->offset;
            m_Images[i] = Image::FromMemory(base, src.buffer_view->size, srgb[i] != 0);
        } else if (src.uri && std::strncmp(src.uri, "data:", 5) != 0) {   // separate file
            std::string uri = src.uri;
            cgltf_decode_uri(uri.data());            // turns %20 back into a space, etc.
            m_Images[i] = Image::FromFile((dir + uri.c_str()).c_str(), srgb[i] != 0);
        }
    }
}
