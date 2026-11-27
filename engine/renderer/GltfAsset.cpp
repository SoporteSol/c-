#include "engine/renderer/GltfAsset.h"
#include "engine/renderer/TextureFactory.h"
#include "engine/core/Log.h"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

namespace eng {

namespace {

std::string ToLowerStr(const char* s) {
    if (!s) return {};
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool ContainsAny(const std::string& hay, const std::vector<std::string>& needles) {
    for (const auto& n : needles) {
        std::string nl = ToLowerStr(n.c_str());
        if (!nl.empty() && hay.find(nl) != std::string::npos) return true;
    }
    return false;
}

int DetectWheelCorner(const std::string& nodeLower) {
    auto endsWith = [&](const char* suf) {
        size_t sl = strlen(suf);
        return nodeLower.size() >= sl && nodeLower.compare(nodeLower.size() - sl, sl, suf) == 0;
    };
    if (nodeLower.find("steering") != std::string::npos) return -1;
    if (endsWith("_fl") || nodeLower == "wheelfl" || nodeLower == "wheelfrontl" || nodeLower == "wheel_front_l") return 0;
    if (endsWith("_fr") || nodeLower == "wheelfr" || nodeLower == "wheelfrontr" || nodeLower == "wheel_front_r") return 1;
    if (endsWith("_rl") || nodeLower == "wheelrl" || nodeLower == "wheelrearl"  || nodeLower == "wheel_rear_l")  return 2;
    if (endsWith("_rr") || nodeLower == "wheelrr" || nodeLower == "wheelrearr"  || nodeLower == "wheel_rear_r")  return 3;
    return -1;
}

void PopulateHumanoidRig(const std::vector<GltfSkelNode>& nodes, HumanoidRig& rig) {
    rig = {};
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        std::string nl = ToLowerStr(nodes[i].name.c_str());
        auto stripPrefix = [&](const char* pfx) {
            size_t len = strlen(pfx);
            if (nl.rfind(pfx, 0) == 0) nl = nl.substr(len);
        };
        stripPrefix("mixamorig:");
        stripPrefix("skeleton_");

        if (nl == "hips" || nl == "pelvis" || nl == "torso_joint_1") rig.hips = i;
        else if (nl == "spine" || nl == "torso_joint_2") rig.spine = i;
        else if (nl == "spine1" || nl == "torso_joint_3") rig.spine1 = i;
        else if (nl == "spine2" || nl == "chest") rig.spine2 = i;
        else if (nl == "neck" || nl == "neck_joint_1") rig.neck = i;
        else if (nl == "head" || nl == "neck_joint_2") rig.head = i;
        else if (nl == "leftupleg" || nl == "leg_joint_l_1") rig.leftUpLeg = i;
        else if (nl == "leftleg" || nl == "leg_joint_l_2") rig.leftLeg = i;
        else if (nl == "rightupleg" || nl == "leg_joint_r_1") rig.rightUpLeg = i;
        else if (nl == "rightleg" || nl == "leg_joint_r_2") rig.rightLeg = i;
        else if (nl == "leftarm" || nl == "arm_joint_l" || nl == "arm_joint_l__2_") rig.leftArm = i;
        else if (nl == "leftforearm" || nl == "arm_joint_l__3_") rig.leftForeArm = i;
        else if (nl == "rightarm" || nl == "arm_joint_r") rig.rightArm = i;
        else if (nl == "rightforearm" || nl == "arm_joint_r__2_") rig.rightForeArm = i;
    }

    int* fields[] = {
        &rig.hips, &rig.spine, &rig.spine1, &rig.spine2, &rig.neck, &rig.head,
        &rig.leftUpLeg, &rig.leftLeg, &rig.rightUpLeg, &rig.rightLeg,
        &rig.leftArm, &rig.leftForeArm, &rig.rightArm, &rig.rightForeArm
    };
    for (int* f : fields) {
        if (*f >= 0) ++rig.mappedCount;
    }
    rig.valid = (rig.mappedCount >= 4);
}

struct ClassifiedGltfMat {
    int      texAlbedo   = -1;
    int      texNormal   = -1;
    int      texOrm      = -1;
    int      texEmissive = -1;
    Vec4     baseColor   = {1.0f, 1.0f, 1.0f, 1.0f};
    Vec3     emissive    = {0.0f, 0.0f, 0.0f};
    float    metallic    = 0.0f;
    float    roughness   = 0.55f;
    float    clearcoat   = 0.0f;
    uint32_t flags       = 0;
    bool     paintable   = false;
    bool     doubleSided = false;
};

int ImageIdx(const cgltf_data* data, const cgltf_texture_view& tv) {
    if (!tv.texture || !tv.texture->image) return -1;
    return static_cast<int>(tv.texture->image - data->images);
}

ClassifiedGltfMat ClassifyGltfMat(const cgltf_data* data, const cgltf_material* mat, const GltfLoadOptions& opts) {
    ClassifiedGltfMat r;
    if (!mat) return r;

    r.doubleSided = (mat->double_sided != 0);
    std::string mname = ToLowerStr(mat->name);
    auto isName = [&](const char* sub) { return mname.find(sub) != std::string::npos; };

    if (mat->has_pbr_metallic_roughness) {
        const float* bc = mat->pbr_metallic_roughness.base_color_factor;
        r.baseColor = {bc[0], bc[1], bc[2], bc[3]};
        r.metallic  = Clamp(mat->pbr_metallic_roughness.metallic_factor, 0.0f, 1.0f);
        r.roughness = Clamp(mat->pbr_metallic_roughness.roughness_factor, 0.04f, 0.98f);
        r.texAlbedo = ImageIdx(data, mat->pbr_metallic_roughness.base_color_texture);
        r.texOrm    = ImageIdx(data, mat->pbr_metallic_roughness.metallic_roughness_texture);
    }
    r.texNormal   = ImageIdx(data, mat->normal_texture);
    r.texEmissive = ImageIdx(data, mat->emissive_texture);
    r.emissive    = {mat->emissive_factor[0], mat->emissive_factor[1], mat->emissive_factor[2]};
    float emMag   = r.emissive.x + r.emissive.y + r.emissive.z;

    if (r.texAlbedo >= 0)   r.flags |= MAT_HAS_ALBEDO_TEX;
    if (r.texNormal >= 0)   r.flags |= MAT_HAS_NORMAL_TEX;
    if (r.texOrm >= 0)      r.flags |= MAT_HAS_ORM_TEX;
    if (r.texEmissive >= 0) r.flags |= MAT_HAS_EMISSIVE_TEX;

    if (opts.isTrafficLight) {
        if (isName("ampel_rot")) {
            r.emissive = {1.8f, 0.12f, 0.14f};
            r.baseColor = {1.0f, 0.18f, 0.18f, 1.0f};
            return r;
        }
        if (isName("ampel_gruen")) {
            r.emissive = {0.14f, 1.75f, 0.45f};
            r.baseColor = {0.20f, 1.0f, 0.48f, 1.0f};
            return r;
        }
        if (isName("ampel_gelb")) {
            r.baseColor = {0.25f, 0.18f, 0.03f, 1.0f};
            return r;
        }
    }

    if (opts.isStreetLamp && isName("flor_amarela")) {
        r.emissive = {1.85f, 1.38f, 0.65f};
        r.baseColor = {1.0f, 0.90f, 0.62f, 1.0f};
        return r;
    }

    bool isGlass = isName("glass") || isName("windscreen") || isName("vidro") || isName("visor");

    if (opts.isVehicle) {
        if (isName("headlight") || isName("light_emissive")) {
            r.emissive = {2.2f, 2.05f, 1.65f};
            r.baseColor = {1.0f, 0.97f, 0.90f, 1.0f};
            return r;
        }
        if (isName("brakelight") || isName("taillight") || isName("reflector_bl") || isName("reflector_tl") || isName("reflector_rl")) {
            r.emissive = {2.4f, 0.12f, 0.16f};
            r.baseColor = {1.0f, 0.14f, 0.14f, 1.0f};
            return r;
        }
        if (isName("signallight") || isName("turnlight") || isName("flor_amarela")) {
            r.emissive = {1.6f, 1.05f, 0.35f};
            return r;
        }
        if ((mname == "vermelho") && !opts.paintableBody) {
            r.emissive = {2.0f, 0.12f, 0.14f};
            return r;
        }
    }

    if (emMag > 0.15f) return r;

    if (isGlass && r.texAlbedo < 0) {
        r.flags |= MAT_GLASS;
        if (opts.isVehicle) r.baseColor = {0.06f, 0.09f, 0.14f, 1.0f};
        return r;
    }

    if (opts.isVehicle) {
        bool isBodyPaint = isName("mt_body") || isName("mt_mirrorcover") ||
                           isName("paint 1") || isName("paint 2") ||
                           mname == "body" || (opts.paintableBody && isName("vermelho"));
        if (isBodyPaint) {
            r.paintable = true;
            r.flags |= MAT_CAR_PAINT;
            r.clearcoat = 1.0f;
            r.metallic = 0.24f;
            r.roughness = 0.22f;
            return r;
        }
        if (isName("chrome") || isName("mirror") || isName("alloy") || isName("rim")) {
            r.metallic = 0.95f;
            r.roughness = 0.18f;
            r.clearcoat = 0.5f;
            return r;
        }
        if (isName("tyre") || isName("tire") || isName("rubber")) {
            r.metallic = 0.02f;
            r.roughness = 0.85f;
            return r;
        }
    }

    if (opts.isBuilding && isGlass) {
        r.flags |= MAT_GLASS;
    }
    return r;
}

struct BatchKey {
    int      texAlbedo;
    int      texNormal;
    int      texOrm;
    int      texEmissive;
    uint32_t flags;
    bool     paintable;
    bool     doubleSided;
    int      emR, emG, emB;
    int      metQ, rghQ, ccQ;

    bool operator<(const BatchKey& o) const {
        return std::tie(texAlbedo, texNormal, texOrm, texEmissive, flags, paintable, doubleSided, emR, emG, emB, metQ, rghQ, ccQ)
             < std::tie(o.texAlbedo, o.texNormal, o.texOrm, o.texEmissive, o.flags, o.paintable, o.doubleSided, o.emR, o.emG, o.emB, o.metQ, o.rghQ, o.ccQ);
    }
};

struct RawTri {
    PbrVertex v[3];
};

Mat4 SampleLocalMat(const GltfSkelNode& nd) {
    return nd.hasMatrix ? nd.matrix : Mat4::FromTRS(nd.t, nd.r, nd.s);
}

struct PoseSample {
    Vec3 t;
    Quat r;
    Vec3 s;
    bool animated = false;
};

void SampleClipPose(const GltfAsset& m, int clipIdx, float timeSec, std::vector<PoseSample>& outPose) {
    size_t nc = m.nodes.size();
    outPose.resize(nc);
    for (size_t i = 0; i < nc; ++i) {
        outPose[i].t = m.nodes[i].t;
        outPose[i].r = m.nodes[i].r;
        outPose[i].s = m.nodes[i].s;
        outPose[i].animated = false;
    }
    if (clipIdx < 0 || clipIdx >= static_cast<int>(m.clips.size())) return;

    const GltfAnimClip& clip = m.clips[clipIdx];
    float t = (clip.duration > 1e-4f) ? fmodf(std::max(0.0f, timeSec), clip.duration) : 0.0f;

    for (const auto& ch : clip.channels) {
        if (ch.nodeIdx < 0 || ch.nodeIdx >= static_cast<int>(nc) || ch.times.empty()) continue;
        outPose[ch.nodeIdx].animated = true;

        size_t nKeys = ch.times.size();
        size_t i0 = 0, i1 = 0;
        float alpha = 0.0f;
        if (nKeys == 1 || t <= ch.times.front()) {
            i0 = i1 = 0;
        } else if (t >= ch.times.back()) {
            i0 = i1 = nKeys - 1;
        } else {
            auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
            i1 = static_cast<size_t>(std::distance(ch.times.begin(), it));
            i0 = i1 - 1;
            float dt = ch.times[i1] - ch.times[i0];
            alpha = (dt > 1e-6f) ? ((t - ch.times[i0]) / dt) : 0.0f;
        }

        if (ch.path == 0) {
            const float* a = &ch.values[i0 * 3];
            const float* b = &ch.values[i1 * 3];
            outPose[ch.nodeIdx].t = {Lerp(a[0], b[0], alpha), Lerp(a[1], b[1], alpha), Lerp(a[2], b[2], alpha)};
        } else if (ch.path == 1) {
            const float* a = &ch.values[i0 * 4];
            const float* b = &ch.values[i1 * 4];
            outPose[ch.nodeIdx].r = Quat::Slerp({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]}, alpha);
        } else if (ch.path == 2) {
            const float* a = &ch.values[i0 * 3];
            const float* b = &ch.values[i1 * 3];
            outPose[ch.nodeIdx].s = {Lerp(a[0], b[0], alpha), Lerp(a[1], b[1], alpha), Lerp(a[2], b[2], alpha)};
        }
    }
}

void BuildBoneMatrices(
    const std::vector<GltfSkelNode>& nodes,
    const std::vector<int>& jointNodes,
    const std::vector<Mat4>& invBindMatrices,
    const std::vector<Mat4>& localMats,
    Mat4 outBones[96],
    const Mat4& postTransform)
{
    const size_t nc = nodes.size();
    std::vector<Mat4> globals(nc, Mat4::Identity());
    std::vector<uint8_t> done(nc, 0);

    auto evalNode = [&](auto& self, int idx) -> const Mat4& {
        if (done[idx]) return globals[idx];
        int p = nodes[idx].parent;
        globals[idx] = (p >= 0 && p < static_cast<int>(nc)) ? (localMats[idx] * self(self, p)) : localMats[idx];
        done[idx] = 1;
        return globals[idx];
    };

    for (size_t i = 0; i < nc; ++i) evalNode(evalNode, static_cast<int>(i));

    size_t jc = std::min<size_t>(jointNodes.size(), 96);
    for (size_t j = 0; j < jc; ++j) {
        int ni = jointNodes[j];
        Mat4 g = (ni >= 0 && ni < static_cast<int>(nc)) ? globals[ni] : Mat4::Identity();
        outBones[j] = (invBindMatrices[j] * g) * postTransform;
    }
    for (size_t j = jc; j < 96; ++j) outBones[j] = postTransform;
}

void ComputeTriTangent(RawTri& tri) {
    Vec3 e1 = tri.v[1].pos - tri.v[0].pos;
    Vec3 e2 = tri.v[2].pos - tri.v[0].pos;
    float du1 = tri.v[1].uv.x - tri.v[0].uv.x;
    float dv1 = tri.v[1].uv.y - tri.v[0].uv.y;
    float du2 = tri.v[2].uv.x - tri.v[0].uv.x;
    float dv2 = tri.v[2].uv.y - tri.v[0].uv.y;
    float det = du1 * dv2 - du2 * dv1;

    Vec3 tDir{1.0f, 0.0f, 0.0f};
    if (fabsf(det) > 1e-8f) {
        float r = 1.0f / det;
        tDir = Normalize({
            (e1.x * dv2 - e2.x * dv1) * r,
            (e1.y * dv2 - e2.y * dv1) * r,
            (e1.z * dv2 - e2.z * dv1) * r
        });
    } else {
        Vec3 n = tri.v[0].normal;
        Vec3 up = (fabsf(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        tDir = Normalize(Cross(up, n));
    }

    for (int i = 0; i < 3; ++i) {
        Vec3 n = tri.v[i].normal;
        Vec3 ortho = Normalize(tDir - n * Dot(n, tDir));
        if (LengthSq(ortho) < 1e-6f) {
            Vec3 up = (fabsf(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
            ortho = Normalize(Cross(up, n));
        }
        tri.v[i].tangent = {ortho.x, ortho.y, ortho.z, 1.0f};
    }
}

void UploadBatches(
    ID3D11Device* dev,
    const TextureFactory& texFactory,
    const std::vector<ID3D11ShaderResourceView*>& ownedTex,
    const std::map<BatchKey, std::vector<RawTri>>& batches,
    MeshBuffer& outMesh,
    std::vector<GltfSubMesh>& outSubs,
    UINT& outTriCount)
{
    std::vector<PbrVertex> verts;
    std::vector<UINT> indices;
    size_t totalTris = 0;
    for (const auto& kv : batches) totalTris += kv.second.size();
    if (totalTris == 0) return;

    verts.reserve(totalTris * 3);
    indices.reserve(totalTris * 3);

    auto pickTex = [&](int idx, ID3D11ShaderResourceView* fallback) {
        if (idx >= 0 && idx < static_cast<int>(ownedTex.size()) && ownedTex[idx]) return ownedTex[idx];
        return fallback;
    };

    for (const auto& kv : batches) {
        if (kv.second.empty()) continue;
        GltfSubMesh sub;
        sub.indexStart = static_cast<UINT>(indices.size());
        sub.indexCount = static_cast<UINT>(kv.second.size() * 3);
        sub.material.albedo   = pickTex(kv.first.texAlbedo, texFactory.DefaultWhite());
        sub.material.normal   = pickTex(kv.first.texNormal, texFactory.DefaultNormal());
        sub.material.orm      = pickTex(kv.first.texOrm, texFactory.DefaultORM());
        sub.material.emissive = pickTex(kv.first.texEmissive, texFactory.DefaultBlack());
        sub.material.flags    = kv.first.flags;
        if (!ownedTex.empty()) {
            if (kv.first.texAlbedo >= 0 && !ownedTex[kv.first.texAlbedo]) sub.material.flags &= ~MAT_HAS_ALBEDO_TEX;
            if (kv.first.texNormal >= 0 && !ownedTex[kv.first.texNormal]) sub.material.flags &= ~MAT_HAS_NORMAL_TEX;
            if (kv.first.texOrm >= 0 && !ownedTex[kv.first.texOrm])       sub.material.flags &= ~MAT_HAS_ORM_TEX;
            if (kv.first.texEmissive >= 0 && !ownedTex[kv.first.texEmissive]) sub.material.flags &= ~MAT_HAS_EMISSIVE_TEX;
        }
        sub.material.paintable     = kv.first.paintable;
        sub.material.doubleSided   = kv.first.doubleSided;
        sub.material.emissiveColor = {kv.first.emR / 100.0f, kv.first.emG / 100.0f, kv.first.emB / 100.0f};
        sub.material.metallic      = kv.first.metQ / 100.0f;
        sub.material.roughness     = kv.first.rghQ / 100.0f;
        sub.material.clearcoat     = kv.first.ccQ / 100.0f;

        for (const auto& tri : kv.second) {
            UINT base = static_cast<UINT>(verts.size());
            verts.push_back(tri.v[0]);
            verts.push_back(tri.v[1]);
            verts.push_back(tri.v[2]);
            indices.push_back(base + 0);
            indices.push_back(base + 1);
            indices.push_back(base + 2);
        }
        outSubs.push_back(sub);
    }

    outTriCount += static_cast<UINT>(totalTris);

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(PbrVertex));
    vbd.Usage     = D3D11_USAGE_DEFAULT;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{};
    vsd.pSysMem = verts.data();
    dev->CreateBuffer(&vbd, &vsd, &outMesh.vb);

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(UINT));
    ibd.Usage     = D3D11_USAGE_DEFAULT;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{};
    isd.pSysMem = indices.data();
    dev->CreateBuffer(&ibd, &isd, &outMesh.ib);
    outMesh.indexCount = static_cast<UINT>(indices.size());
}

} // namespace

bool GltfAsset::Load(
    ID3D11Device* dev,
    ID3D11DeviceContext*,
    TextureFactory& texFactory,
    const std::string& path,
    const GltfLoadOptions& opts)
{
    Release();

    cgltf_options copt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&copt, path.c_str(), &data) != cgltf_result_success || !data) {
        Log::Warn("Failed to parse glTF: %s", path.c_str());
        return false;
    }
    if (cgltf_load_buffers(&copt, data, path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        Log::Warn("Failed to load glTF buffers: %s", path.c_str());
        return false;
    }

    ownedTextures.resize(data->images_count, nullptr);
    for (cgltf_size i = 0; i < data->images_count; ++i) {
        const cgltf_image& img = data->images[i];
        if (img.buffer_view && img.buffer_view->buffer && img.buffer_view->buffer->data) {
            const uint8_t* ptr = static_cast<const uint8_t*>(img.buffer_view->buffer->data) + img.buffer_view->offset;
            ownedTextures[i] = texFactory.CreateFromEncodedMemory(ptr, img.buffer_view->size, opts.maxTextureDim);
        }
    }

    bool keepRuntimeSkin = (data->skins_count > 0 && !opts.bakeStaticRestSkin);
    hasSkin = keepRuntimeSkin;

    std::unordered_map<const cgltf_node*, int> nodePtrToIdx;
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        nodePtrToIdx[&data->nodes[i]] = static_cast<int>(i);
    }

    std::vector<int> skinJointBase(data->skins_count, 0);
    if (data->skins_count > 0) {
        nodes.resize(data->nodes_count);
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            const cgltf_node& cn = data->nodes[i];
            GltfSkelNode& sn = nodes[i];
            sn.name = cn.name ? cn.name : "";
            sn.parent = cn.parent ? nodePtrToIdx[cn.parent] : -1;
            sn.hasMatrix = (cn.has_matrix != 0);
            if (cn.has_matrix) memcpy(&sn.matrix.m[0][0], cn.matrix, sizeof(float) * 16);
            if (cn.has_translation) sn.t = {cn.translation[0], cn.translation[1], cn.translation[2]};
            if (cn.has_rotation)    sn.r = {cn.rotation[0], cn.rotation[1], cn.rotation[2], cn.rotation[3]};
            if (cn.has_scale)       sn.s = {cn.scale[0], cn.scale[1], cn.scale[2]};
        }
        PopulateHumanoidRig(nodes, humanRig);

        for (cgltf_size s = 0; s < data->skins_count; ++s) {
            const cgltf_skin* sk = &data->skins[s];
            skinJointBase[s] = static_cast<int>(jointNodes.size());
            std::vector<float> ibmFloats(sk->joints_count * 16, 0.0f);
            if (sk->inverse_bind_matrices) {
                cgltf_accessor_unpack_floats(sk->inverse_bind_matrices, ibmFloats.data(), sk->joints_count * 16);
            }
            for (cgltf_size j = 0; j < sk->joints_count; ++j) {
                if (jointNodes.size() >= 96) break;
                int ni = sk->joints[j] ? nodePtrToIdx[sk->joints[j]] : -1;
                jointNodes.push_back(ni);
                Mat4 ibm = Mat4::Identity();
                if (sk->inverse_bind_matrices) memcpy(&ibm.m[0][0], &ibmFloats[j * 16], sizeof(float) * 16);
                invBindMatrices.push_back(ibm);
            }
        }

        for (cgltf_size a = 0; a < data->animations_count; ++a) {
            const cgltf_animation& ca = data->animations[a];
            GltfAnimClip clip;
            clip.name = ca.name ? ca.name : "anim";
            for (cgltf_size c = 0; c < ca.channels_count; ++c) {
                const cgltf_animation_channel& cc = ca.channels[c];
                if (!cc.target_node || !cc.sampler || !cc.sampler->input || !cc.sampler->output) continue;
                int ptype = -1;
                if (cc.target_path == cgltf_animation_path_type_translation) ptype = 0;
                else if (cc.target_path == cgltf_animation_path_type_rotation) ptype = 1;
                else if (cc.target_path == cgltf_animation_path_type_scale) ptype = 2;
                else continue;

                GltfAnimChannel ch;
                ch.nodeIdx = nodePtrToIdx[cc.target_node];
                ch.path    = ptype;
                cgltf_size cnt = cc.sampler->input->count;
                ch.times.resize(cnt);
                cgltf_accessor_unpack_floats(cc.sampler->input, ch.times.data(), cnt);
                if (!ch.times.empty()) clip.duration = std::max(clip.duration, ch.times.back());
                size_t comp = (ptype == 1) ? 4 : 3;
                ch.values.resize(cnt * comp);
                cgltf_accessor_unpack_floats(cc.sampler->output, ch.values.data(), cnt * comp);
                clip.channels.push_back(std::move(ch));
            }
            clips.push_back(std::move(clip));
        }
    }

    Mat4 restBones[96];
    if (opts.bakeStaticRestSkin && data->skins_count > 0) {
        std::vector<Mat4> locals(nodes.size());
        for (size_t i = 0; i < nodes.size(); ++i) locals[i] = SampleLocalMat(nodes[i]);
        BuildBoneMatrices(nodes, jointNodes, invBindMatrices, locals, restBones, Mat4::Identity());
    }

    std::map<BatchKey, std::vector<RawTri>> chassisBatches;
    std::map<BatchKey, std::vector<RawTri>> wheelBatches[4];

    struct StackItem {
        const cgltf_node* node = nullptr;
        int               wheelIdx = -1;
    };
    std::vector<StackItem> stack;
    const cgltf_scene* sc = data->scene ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
    if (sc) {
        for (cgltf_size i = 0; i < sc->nodes_count; ++i) stack.push_back({sc->nodes[i], -1});
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            if (!data->nodes[i].parent) stack.push_back({&data->nodes[i], -1});
        }
    }

    std::unordered_map<const cgltf_skin*, int> skinPtrToIdx;
    for (cgltf_size s = 0; s < data->skins_count; ++s) skinPtrToIdx[&data->skins[s]] = static_cast<int>(s);

    std::unordered_map<int, uint8_t> seenNorm, seenOrm, seenEm;

    while (!stack.empty()) {
        StackItem item = stack.back();
        stack.pop_back();
        const cgltf_node* node = item.node;

        std::string nname = ToLowerStr(node->name);
        if (!opts.skipNodeSubstrings.empty() && ContainsAny(nname, opts.skipNodeSubstrings)) continue;

        int wIdx = item.wheelIdx;
        if (opts.extractWheels && !keepRuntimeSkin && wIdx < 0) {
            wIdx = DetectWheelCorner(nname);
        }
        for (cgltf_size ch = 0; ch < node->children_count; ++ch) {
            stack.push_back({node->children[ch], wIdx});
        }

        if (!node->mesh) continue;

        Mat4 nodeWorld = Mat4::Identity();
        if (!keepRuntimeSkin && !(opts.bakeStaticRestSkin && node->skin)) {
            float wm[16]{};
            cgltf_node_transform_world(node, wm);
            memcpy(&nodeWorld.m[0][0], wm, sizeof(float) * 16);
        }
        bool flipWinding = (keepRuntimeSkin || (opts.bakeStaticRestSkin && node->skin))
            ? true
            : (nodeWorld.Determinant3x3() >= 0.0f);

        int jBase = (node->skin && skinPtrToIdx.count(node->skin)) ? skinJointBase[skinPtrToIdx[node->skin]] : 0;

        for (cgltf_size pi = 0; pi < node->mesh->primitives_count; ++pi) {
            const cgltf_primitive& prim = node->mesh->primitives[pi];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            if (prim.material) {
                std::string matL = ToLowerStr(prim.material->name);
                if (!opts.skipMatSubstrings.empty() && ContainsAny(matL, opts.skipMatSubstrings)) continue;
            }

            const cgltf_accessor* posAcc  = nullptr;
            const cgltf_accessor* normAcc = nullptr;
            const cgltf_accessor* tangAcc = nullptr;
            const cgltf_accessor* uvAcc   = nullptr;
            const cgltf_accessor* colAcc  = nullptr;
            const cgltf_accessor* jntAcc  = nullptr;
            const cgltf_accessor* wgtAcc  = nullptr;

            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& attr = prim.attributes[ai];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) normAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_tangent) tangAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_color && attr.index == 0) colAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_joints && attr.index == 0) jntAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_weights && attr.index == 0) wgtAcc = attr.data;
            }
            if (!posAcc || posAcc->count == 0) continue;

            ClassifiedGltfMat cm = ClassifyGltfMat(data, prim.material, opts);
            if (cm.texNormal >= 0)   seenNorm[cm.texNormal] = 1;
            if (cm.texOrm >= 0)      seenOrm[cm.texOrm] = 1;
            if (cm.texEmissive >= 0) seenEm[cm.texEmissive] = 1;

            cgltf_size vc = posAcc->count;
            std::vector<float> posF(vc * 3, 0.0f);
            cgltf_accessor_unpack_floats(posAcc, posF.data(), vc * 3);

            std::vector<float> normF;
            if (normAcc && normAcc->count == vc) {
                normF.resize(vc * 3, 0.0f);
                cgltf_accessor_unpack_floats(normAcc, normF.data(), vc * 3);
            }
            std::vector<float> tangF;
            if (tangAcc && tangAcc->count == vc) {
                tangF.resize(vc * 4, 0.0f);
                cgltf_accessor_unpack_floats(tangAcc, tangF.data(), vc * 4);
            }
            std::vector<float> uvF;
            if (uvAcc && uvAcc->count == vc) {
                uvF.resize(vc * 2, 0.0f);
                cgltf_accessor_unpack_floats(uvAcc, uvF.data(), vc * 2);
            }
            std::vector<float> colF;
            if (colAcc && colAcc->count == vc) {
                colF.resize(vc * 4, 1.0f);
                cgltf_accessor_unpack_floats(colAcc, colF.data(), vc * 4);
            }

            std::vector<uint32_t> jntU;
            std::vector<float> wgtF;
            if ((keepRuntimeSkin || (opts.bakeStaticRestSkin && node->skin)) && jntAcc && wgtAcc) {
                jntU.resize(vc * 4, 0);
                wgtF.resize(vc * 4, 0.0f);
                cgltf_accessor_unpack_floats(wgtAcc, wgtF.data(), vc * 4);
                for (cgltf_size vi = 0; vi < vc; ++vi) {
                    cgltf_uint tmp[4]{};
                    cgltf_accessor_read_uint(jntAcc, vi, tmp, 4);
                    float wsum = wgtF[vi * 4 + 0] + wgtF[vi * 4 + 1] + wgtF[vi * 4 + 2] + wgtF[vi * 4 + 3];
                    for (int k = 0; k < 4; ++k) {
                        uint32_t jj = tmp[k] + static_cast<uint32_t>(jBase);
                        jntU[vi * 4 + k] = (jj < 96) ? jj : 0;
                        if (wsum > 1e-5f) wgtF[vi * 4 + k] /= wsum;
                    }
                    if (wsum <= 1e-5f) wgtF[vi * 4 + 0] = 1.0f;
                }
            }

            std::vector<PbrVertex> pVerts(vc);
            for (cgltf_size vi = 0; vi < vc; ++vi) {
                PbrVertex& mv = pVerts[vi];
                Vec3 p{posF[vi * 3 + 0], posF[vi * 3 + 1], posF[vi * 3 + 2]};
                Vec3 n = normF.empty() ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{normF[vi * 3 + 0], normF[vi * 3 + 1], normF[vi * 3 + 2]};
                Vec4 t = tangF.empty() ? Vec4{1.0f, 0.0f, 0.0f, 1.0f} : Vec4{tangF[vi * 4 + 0], tangF[vi * 4 + 1], tangF[vi * 4 + 2], tangF[vi * 4 + 3]};

                if (keepRuntimeSkin) {
                    mv.pos = p;
                    mv.normal = n;
                    mv.tangent = t;
                    if (!jntU.empty()) {
                        for (int k = 0; k < 4; ++k) {
                            mv.joints[k] = jntU[vi * 4 + k];
                            mv.weights[k] = wgtF[vi * 4 + k];
                        }
                    } else {
                        mv.weights[0] = 1.0f;
                    }
                } else if (opts.bakeStaticRestSkin && !jntU.empty()) {
                    Vec3 sp{0.0f, 0.0f, 0.0f}, sn{0.0f, 0.0f, 0.0f};
                    for (int k = 0; k < 4; ++k) {
                        float w = wgtF[vi * 4 + k];
                        if (w > 0.0f) {
                            sp += restBones[jntU[vi * 4 + k]].TransformPoint3(p) * w;
                            sn += restBones[jntU[vi * 4 + k]].TransformNormal(n) * w;
                        }
                    }
                    mv.pos = {sp.x, sp.y, -sp.z};
                    mv.normal = Normalize({sn.x, sn.y, -sn.z});
                } else {
                    Vec3 wp = nodeWorld.TransformPoint3(p);
                    Vec3 wn = nodeWorld.TransformNormal(n);
                    Vec3 wt = nodeWorld.TransformNormal({t.x, t.y, t.z});
                    mv.pos = {wp.x, wp.y, -wp.z};
                    mv.normal = Normalize({wn.x, wn.y, -wn.z});
                    mv.tangent = {wt.x, wt.y, -wt.z, -t.w};
                }

                mv.uv = uvF.empty() ? Vec2{0.0f, 0.0f} : Vec2{uvF[vi * 2 + 0], uvF[vi * 2 + 1]};
                Vec4 vcCol = colF.empty() ? Vec4{1.0f, 1.0f, 1.0f, 1.0f} : Vec4{colF[vi * 4 + 0], colF[vi * 4 + 1], colF[vi * 4 + 2], colF[vi * 4 + 3]};
                mv.color = {
                    cm.baseColor.x * vcCol.x,
                    cm.baseColor.y * vcCol.y,
                    cm.baseColor.z * vcCol.z,
                    cm.baseColor.w * vcCol.w
                };
            }

            uint32_t mFlags = cm.flags | (keepRuntimeSkin ? MAT_SKINNED : 0u);
            BatchKey bk{
                cm.texAlbedo, cm.texNormal, cm.texOrm, cm.texEmissive, mFlags,
                cm.paintable, cm.doubleSided,
                static_cast<int>(cm.emissive.x * 100.0f + 0.5f),
                static_cast<int>(cm.emissive.y * 100.0f + 0.5f),
                static_cast<int>(cm.emissive.z * 100.0f + 0.5f),
                static_cast<int>(cm.metallic * 100.0f + 0.5f),
                static_cast<int>(cm.roughness * 100.0f + 0.5f),
                static_cast<int>(cm.clearcoat * 100.0f + 0.5f)
            };

            auto& dst = (wIdx >= 0 && wIdx < 4) ? wheelBatches[wIdx][bk] : chassisBatches[bk];
            cgltf_size ic = prim.indices ? prim.indices->count : vc;
            for (cgltf_size k = 0; k + 2 < ic; k += 3) {
                uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 0)) : static_cast<uint32_t>(k + 0);
                uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 1)) : static_cast<uint32_t>(k + 1);
                uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 2)) : static_cast<uint32_t>(k + 2);
                if (i0 >= vc || i1 >= vc || i2 >= vc) continue;

                RawTri tri;
                if (flipWinding) {
                    tri.v[0] = pVerts[i0]; tri.v[1] = pVerts[i2]; tri.v[2] = pVerts[i1];
                } else {
                    tri.v[0] = pVerts[i0]; tri.v[1] = pVerts[i1]; tri.v[2] = pVerts[i2];
                }
                if (normF.empty()) {
                    Vec3 fn = Normalize(Cross(tri.v[1].pos - tri.v[0].pos, tri.v[2].pos - tri.v[0].pos));
                    if (Dot(fn, fn) < 1e-6f) fn = {0.0f, 1.0f, 0.0f};
                    tri.v[0].normal = tri.v[1].normal = tri.v[2].normal = fn;
                }
                if (tangF.empty()) ComputeTriTangent(tri);
                dst.push_back(tri);
            }
        }
    }

    if (chassisBatches.empty()) {
        cgltf_free(data);
        return false;
    }

    if (keepRuntimeSkin) {
        int refClip = FindClip("idle");
        if (refClip < 0 && !clips.empty()) refClip = 0;

        Mat4 refBones[96];
        std::vector<PoseSample> pose;
        SampleClipPose(*this, refClip, 0.0f, pose);
        std::vector<Mat4> locals(nodes.size());
        for (size_t i = 0; i < nodes.size(); ++i) {
            locals[i] = pose[i].animated ? Mat4::FromTRS(pose[i].t, pose[i].r, pose[i].s) : SampleLocalMat(nodes[i]);
        }
        BuildBoneMatrices(nodes, jointNodes, invBindMatrices, locals, refBones, Mat4::Identity());

        Vec3 bmin{1e9f, 1e9f, 1e9f}, bmax{-1e9f, -1e9f, -1e9f};
        for (const auto& kv : chassisBatches) {
            for (const auto& tri : kv.second) {
                for (int vi = 0; vi < 3; ++vi) {
                    const PbrVertex& mv = tri.v[vi];
                    Vec3 sp{0.0f, 0.0f, 0.0f};
                    for (int k = 0; k < 4; ++k) {
                        if (mv.weights[k] > 0.0f) sp += refBones[mv.joints[k]].TransformPoint3(mv.pos) * mv.weights[k];
                    }
                    Vec3 lh = RotateY({sp.x, sp.y, -sp.z}, opts.baseYawOffset);
                    bmin.x = std::min(bmin.x, lh.x); bmin.y = std::min(bmin.y, lh.y); bmin.z = std::min(bmin.z, lh.z);
                    bmax.x = std::max(bmax.x, lh.x); bmax.y = std::max(bmax.y, lh.y); bmax.z = std::max(bmax.z, lh.z);
                }
            }
        }
        Vec3 rawSz = bmax - bmin;
        float scale = 1.0f;
        if (opts.targetSize > 0.0f) {
            if (opts.sizeAxis == 1 && rawSz.y > 1e-4f) scale = opts.targetSize / rawSz.y;
            else if (opts.sizeAxis == 2 && std::max(rawSz.x, rawSz.z) > 1e-4f) scale = opts.targetSize / std::max(rawSz.x, rawSz.z);
            else if (opts.sizeAxis == 0) scale = opts.targetSize;
        }
        modelScale = scale;
        float cx = (bmin.x + bmax.x) * 0.5f;
        float cz = (bmin.z + bmax.z) * 0.5f;
        modelToLH = Mat4::Scaling(1.0f, 1.0f, -1.0f)
                  * Mat4::RotationY(opts.baseYawOffset)
                  * Mat4::Scaling(scale, scale, scale)
                  * Mat4::Translation(-cx * scale, -bmin.y * scale, -cz * scale);
        boundsSize = rawSz * scale;
    } else {
        Vec3 bmin{1e9f, 1e9f, 1e9f}, bmax{-1e9f, -1e9f, -1e9f};
        auto accumBounds = [&](const std::map<BatchKey, std::vector<RawTri>>& mapRef) {
            for (const auto& kv : mapRef) {
                for (const auto& tri : kv.second) {
                    for (int vi = 0; vi < 3; ++vi) {
                        Vec3 p = RotateY(tri.v[vi].pos, opts.baseYawOffset);
                        bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
                        bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
                    }
                }
            }
        };
        accumBounds(chassisBatches);
        for (int c = 0; c < 4; ++c) accumBounds(wheelBatches[c]);

        Vec3 rawSz = bmax - bmin;
        float scale = 1.0f;
        if (opts.targetSize > 0.0f) {
            if (opts.sizeAxis == 1 && rawSz.y > 1e-4f) scale = opts.targetSize / rawSz.y;
            else if (opts.sizeAxis == 2 && std::max(rawSz.x, rawSz.z) > 1e-4f) scale = opts.targetSize / std::max(rawSz.x, rawSz.z);
            else if (opts.sizeAxis == 0) scale = opts.targetSize;
        }
        modelScale = scale;
        float cx = (bmin.x + bmax.x) * 0.5f;
        float cz = (bmin.z + bmax.z) * 0.5f;

        auto normalizeMap = [&](std::map<BatchKey, std::vector<RawTri>>& mapRef) {
            for (auto& kv : mapRef) {
                for (auto& tri : kv.second) {
                    for (int vi = 0; vi < 3; ++vi) {
                        Vec3 p = RotateY(tri.v[vi].pos, opts.baseYawOffset);
                        tri.v[vi].pos = {(p.x - cx) * scale, (p.y - bmin.y) * scale, (p.z - cz) * scale};
                        tri.v[vi].normal = Normalize(RotateY(tri.v[vi].normal, opts.baseYawOffset));
                        Vec3 tn = Normalize(RotateY({tri.v[vi].tangent.x, tri.v[vi].tangent.y, tri.v[vi].tangent.z}, opts.baseYawOffset));
                        tri.v[vi].tangent = {tn.x, tn.y, tn.z, tri.v[vi].tangent.w};
                    }
                }
            }
        };
        normalizeMap(chassisBatches);
        boundsSize = rawSz * scale;

        for (int c = 0; c < 4; ++c) {
            if (wheelBatches[c].empty()) continue;
            normalizeMap(wheelBatches[c]);

            Vec3 wmin{1e9f, 1e9f, 1e9f}, wmax{-1e9f, -1e9f, -1e9f};
            for (const auto& kv : wheelBatches[c]) {
                for (const auto& tri : kv.second) {
                    for (int vi = 0; vi < 3; ++vi) {
                        const Vec3& wp = tri.v[vi].pos;
                        wmin.x = std::min(wmin.x, wp.x); wmin.y = std::min(wmin.y, wp.y); wmin.z = std::min(wmin.z, wp.z);
                        wmax.x = std::max(wmax.x, wp.x); wmax.y = std::max(wmax.y, wp.y); wmax.z = std::max(wmax.z, wp.z);
                    }
                }
            }
            Vec3 pivot = (wmin + wmax) * 0.5f;
            wheels[c].pivot  = pivot;
            wheels[c].radius = std::max(0.22f, (wmax.y - wmin.y) * 0.5f);
            wheels[c].width  = std::max(0.18f, wmax.x - wmin.x);
            for (auto& kv : wheelBatches[c]) {
                for (auto& tri : kv.second) {
                    for (int vi = 0; vi < 3; ++vi) tri.v[vi].pos -= pivot;
                }
            }
        }
    }

    normalTexCount = static_cast<int>(seenNorm.size());
    ormTexCount = static_cast<int>(seenOrm.size());
    emissiveTexCount = static_cast<int>(seenEm.size());

    UploadBatches(dev, texFactory, ownedTextures, chassisBatches, chassis, submeshes, triCount);
    for (int c = 0; c < 4; ++c) {
        if (!wheelBatches[c].empty()) {
            UploadBatches(dev, texFactory, ownedTextures, wheelBatches[c], wheels[c].mesh, wheels[c].submeshes, triCount);
            wheels[c].valid = (wheels[c].mesh.vb != nullptr && wheels[c].mesh.indexCount > 0);
            if (wheels[c].valid) ++wheelCount;
        }
    }

    if (wheelCount == 4) {
        int target[4]{};
        bool used[4]{};
        bool ok = true;
        for (int c = 0; c < 4; ++c) {
            int dst = (wheels[c].pivot.z >= 0.0f ? 0 : 2) + (wheels[c].pivot.x >= 0.0f ? 1 : 0);
            if (used[dst]) { ok = false; break; }
            used[dst] = true;
            target[dst] = c;
        }
        if (ok) {
            WheelMesh sorted[4];
            for (int d = 0; d < 4; ++d) sorted[d] = std::move(wheels[target[d]]);
            for (int d = 0; d < 4; ++d) wheels[d] = std::move(sorted[d]);
        }
    }

    cgltf_free(data);
    loaded = (chassis.vb != nullptr && chassis.ib != nullptr && triCount > 0);
    return loaded;
}

int GltfAsset::FindClip(const char* nameSubstr) const {
    if (!nameSubstr || clips.empty()) return -1;
    std::string needle = ToLowerStr(nameSubstr);
    for (int i = 0; i < static_cast<int>(clips.size()); ++i) {
        if (ToLowerStr(clips[i].name.c_str()).find(needle) != std::string::npos) return i;
    }
    return -1;
}

void GltfAsset::EvaluateSkin(int clipIdx, float timeSec, Mat4 outBones[96]) const {
    EvaluateBlendedSkin(clipIdx, timeSec, -1, 0.0f, 0.0f, outBones);
}

void GltfAsset::EvaluateBlendedSkin(int clipA, float timeA, int clipB, float timeB, float blendAlpha, Mat4 outBones[96]) const {
    if (!hasSkin || nodes.empty()) {
        for (int i = 0; i < 96; ++i) outBones[i] = Mat4::Identity();
        return;
    }

    std::vector<PoseSample> poseA;
    SampleClipPose(*this, clipA, timeA, poseA);
    std::vector<Mat4> locals(nodes.size());

    float a = Clamp(blendAlpha, 0.0f, 1.0f);
    if (clipB >= 0 && a > 0.005f) {
        std::vector<PoseSample> poseB;
        SampleClipPose(*this, clipB, timeB, poseB);
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (poseA[i].animated || poseB[i].animated) {
                Vec3 t = Lerp(poseA[i].t, poseB[i].t, a);
                Quat r = Quat::Slerp(poseA[i].r, poseB[i].r, a);
                Vec3 s = Lerp(poseA[i].s, poseB[i].s, a);
                locals[i] = Mat4::FromTRS(t, r, s);
            } else {
                locals[i] = SampleLocalMat(nodes[i]);
            }
        }
    } else {
        for (size_t i = 0; i < nodes.size(); ++i) {
            locals[i] = poseA[i].animated ? Mat4::FromTRS(poseA[i].t, poseA[i].r, poseA[i].s) : SampleLocalMat(nodes[i]);
        }
    }

    BuildBoneMatrices(nodes, jointNodes, invBindMatrices, locals, outBones, modelToLH);
}

void GltfAsset::EvaluateHumanSkin(
    int clipIdle, float timeIdle,
    int clipWalk, float timeWalk,
    int clipRun,  float timeRun,
    float wWalk,  float wRun,
    const HumanPoseOverlay& overlay,
    Mat4 outBones[96]) const
{
    if (!hasSkin || nodes.empty()) {
        for (int i = 0; i < 96; ++i) outBones[i] = Mat4::Identity();
        return;
    }

    size_t nc = nodes.size();
    std::vector<PoseSample> pose;

    if (!clips.empty()) {
        wWalk = Clamp(wWalk, 0.0f, 1.0f);
        wRun  = Clamp(wRun,  0.0f, 1.0f);
        if (wWalk + wRun > 1.0f) {
            float inv = 1.0f / (wWalk + wRun);
            wWalk *= inv; wRun *= inv;
        }
        float wIdle = std::max(0.0f, 1.0f - wWalk - wRun);

        // Fallback when only 1 clip exists (e.g., cesium_man.glb walk only): blend rest pose <-> clip by wWalk+wRun
        if (clipIdle < 0 && clipWalk >= 0) {
            SampleClipPose(*this, clipWalk, timeWalk, pose);
            float activeW = Clamp(wWalk + wRun, 0.0f, 1.0f);
            if (activeW < 0.995f) {
                for (size_t i = 0; i < nc; ++i) {
                    if (pose[i].animated) {
                        pose[i].t = Lerp(nodes[i].t, pose[i].t, activeW);
                        pose[i].r = Quat::Slerp(nodes[i].r, pose[i].r, activeW);
                        pose[i].s = Lerp(nodes[i].s, pose[i].s, activeW);
                    }
                }
            }
        } else {
            SampleClipPose(*this, clipIdle >= 0 ? clipIdle : 0, timeIdle, pose);
            if (wWalk > 0.01f && clipWalk >= 0 && clipWalk != clipIdle) {
                std::vector<PoseSample> pw;
                SampleClipPose(*this, clipWalk, timeWalk, pw);
                float alpha = wWalk / std::max(0.01f, wIdle + wWalk);
                for (size_t i = 0; i < nc; ++i) {
                    if (pose[i].animated || pw[i].animated) {
                        pose[i].t = Lerp(pose[i].t, pw[i].t, alpha);
                        pose[i].r = Quat::Slerp(pose[i].r, pw[i].r, alpha);
                        pose[i].s = Lerp(pose[i].s, pw[i].s, alpha);
                        pose[i].animated = true;
                    }
                }
            }
            if (wRun > 0.01f && clipRun >= 0) {
                std::vector<PoseSample> pr;
                SampleClipPose(*this, clipRun, timeRun, pr);
                for (size_t i = 0; i < nc; ++i) {
                    if (pose[i].animated || pr[i].animated) {
                        pose[i].t = Lerp(pose[i].t, pr[i].t, wRun);
                        pose[i].r = Quat::Slerp(pose[i].r, pr[i].r, wRun);
                        pose[i].s = Lerp(pose[i].s, pr[i].s, wRun);
                        pose[i].animated = true;
                    }
                }
            }
        }
    } else {
        // Procedural human gait for clip-less skeletons (e.g. civilian_rpm.glb)
        SampleClipPose(*this, -1, 0.0f, pose);
        float ph = overlay.procStridePhase;
        float gaitAmp = Clamp(overlay.procSpeed / 3.8f, 0.0f, 1.0f);
        float legSwing = sinf(ph) * 0.58f * gaitAmp;
        float kneeL = std::max(0.0f, -cosf(ph)) * 0.72f * gaitAmp;
        float kneeR = std::max(0.0f,  cosf(ph)) * 0.72f * gaitAmp;

        auto rotBoneX = [&](int idx, float ang) {
            if (idx >= 0 && idx < static_cast<int>(nc)) {
                pose[idx].r = pose[idx].r * Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, ang);
                pose[idx].animated = true;
            }
        };
        rotBoneX(humanRig.leftUpLeg,   legSwing);
        rotBoneX(humanRig.rightUpLeg, -legSwing);
        rotBoneX(humanRig.leftLeg,    -kneeL - 0.06f);
        rotBoneX(humanRig.rightLeg,   -kneeR - 0.06f);
        rotBoneX(humanRig.leftArm,    -legSwing * 0.65f);
        rotBoneX(humanRig.rightArm,    legSwing * 0.65f);
        if (humanRig.hips >= 0) {
            pose[humanRig.hips].t.y += fabsf(cosf(ph)) * 0.032f * gaitAmp;
            pose[humanRig.hips].animated = true;
        }
    }

    // Physical biomechanical overlays (spine lean/bank, crouch knee bend, breathing, head tracking, airborne & ragdoll)
    if (humanRig.valid) {
        auto addLocalEuler = [&](int idx, float rx, float ry, float rz) {
            if (idx < 0 || idx >= static_cast<int>(nc)) return;
            Quat qx = Quat::FromAxisAngle({1.0f, 0.0f, 0.0f}, rx);
            Quat qy = Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, ry);
            Quat qz = Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, rz);
            pose[idx].r = Quat::Normalize(pose[idx].r * (qy * qx * qz));
            pose[idx].animated = true;
        };

        float crouch = Clamp(overlay.crouchFactor, 0.0f, 1.0f);
        float air    = Clamp(overlay.airborneFactor, 0.0f, 1.0f);
        float rag    = Clamp(overlay.ragdollFactor, 0.0f, 1.0f);
        float breath = sinf(overlay.breathPhase * 2.1f) * 0.022f;

        float totalPitch = overlay.leanPitch + crouch * 0.36f + air * Clamp(-overlay.verticalVel * 0.035f, -0.18f, 0.28f) + breath;
        float totalRoll  = overlay.bankRoll;
        addLocalEuler(humanRig.spine,  totalPitch * 0.36f, 0.0f, totalRoll * 0.35f);
        addLocalEuler(humanRig.spine1, totalPitch * 0.34f, 0.0f, totalRoll * 0.35f);
        addLocalEuler(humanRig.spine2, totalPitch * 0.30f, 0.0f, totalRoll * 0.30f);

        addLocalEuler(humanRig.neck, overlay.headPitch * 0.40f, overlay.headYaw * 0.40f, 0.0f);
        addLocalEuler(humanRig.head, overlay.headPitch * 0.60f, overlay.headYaw * 0.60f, 0.0f);

        if (crouch > 0.02f || air > 0.05f) {
            float flex = crouch * 0.75f + air * 0.35f;
            addLocalEuler(humanRig.leftUpLeg,   flex * 0.85f, 0.0f, 0.0f);
            addLocalEuler(humanRig.rightUpLeg,  flex * 0.85f, 0.0f, 0.0f);
            addLocalEuler(humanRig.leftLeg,    -flex * 1.45f, 0.0f, 0.0f);
            addLocalEuler(humanRig.rightLeg,   -flex * 1.45f, 0.0f, 0.0f);
        }

        if (rag > 0.01f) {
            float rp = overlay.ragdollPhase;
            addLocalEuler(humanRig.spine,       sinf(rp * 3.1f) * 0.35f * rag, cosf(rp * 2.4f) * 0.25f * rag, sinf(rp * 2.7f) * 0.30f * rag);
            addLocalEuler(humanRig.head,        cosf(rp * 4.2f) * 0.38f * rag, sinf(rp * 3.7f) * 0.42f * rag, 0.0f);
            addLocalEuler(humanRig.leftArm,     sinf(rp * 4.8f) * 0.85f * rag, 0.0f, -0.55f * rag);
            addLocalEuler(humanRig.rightArm,    cosf(rp * 4.4f) * 0.85f * rag, 0.0f,  0.55f * rag);
            addLocalEuler(humanRig.leftUpLeg,   cosf(rp * 3.6f) * 0.70f * rag, 0.0f,  0.18f * rag);
            addLocalEuler(humanRig.rightUpLeg,  sinf(rp * 3.9f) * 0.70f * rag, 0.0f, -0.18f * rag);
            addLocalEuler(humanRig.leftLeg,    -fabsf(sinf(rp * 3.5f)) * 0.95f * rag, 0.0f, 0.0f);
            addLocalEuler(humanRig.rightLeg,   -fabsf(cosf(rp * 3.8f)) * 0.95f * rag, 0.0f, 0.0f);
        }
    }

    std::vector<Mat4> locals(nc);
    for (size_t i = 0; i < nc; ++i) {
        locals[i] = pose[i].animated ? Mat4::FromTRS(pose[i].t, pose[i].r, pose[i].s) : SampleLocalMat(nodes[i]);
    }
    BuildBoneMatrices(nodes, jointNodes, invBindMatrices, locals, outBones, modelToLH);
}

void GltfAsset::Release() {
    chassis.Release();
    for (auto& w : wheels) {
        w.mesh.Release();
        w.submeshes.clear();
        w.valid = false;
    }
    for (auto*& srv : ownedTextures) {
        if (srv) { srv->Release(); srv = nullptr; }
    }
    ownedTextures.clear();
    submeshes.clear();
    nodes.clear();
    jointNodes.clear();
    invBindMatrices.clear();
    clips.clear();
    humanRig = {};
    triCount = 0;
    wheelCount = 0;
    loaded = false;
}

} // namespace eng
