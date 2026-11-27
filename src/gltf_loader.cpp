#include "gltf_loader.h"

#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <cctype>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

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

// Downsample box filter 2x para limitar texturas pesadas a <= 1024px y acelerar carga
std::vector<uint8_t> DownsampleIfNeeded(const uint8_t* rgba, int& w, int& h, int maxDim = 1024) {
    std::vector<uint8_t> cur(rgba, rgba + static_cast<size_t>(w) * h * 4);
    while (w > maxDim || h > maxDim) {
        int nw = std::max(1, w / 2);
        int nh = std::max(1, h / 2);
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4);
        for (int y = 0; y < nh; ++y) {
            int sy = std::min(y * 2, h - 1);
            int sy1 = std::min(sy + 1, h - 1);
            for (int x = 0; x < nw; ++x) {
                int sx = std::min(x * 2, w - 1);
                int sx1 = std::min(sx + 1, w - 1);
                for (int c = 0; c < 4; ++c) {
                    int sum = cur[(sy * w + sx) * 4 + c]
                            + cur[(sy * w + sx1) * 4 + c]
                            + cur[(sy1 * w + sx) * 4 + c]
                            + cur[(sy1 * w + sx1) * 4 + c];
                    next[(y * nw + x) * 4 + c] = static_cast<uint8_t>(sum / 4);
                }
            }
        }
        cur.swap(next);
        w = nw;
        h = nh;
    }
    return cur;
}

ID3D11ShaderResourceView* CreateTextureFromMemory(ID3D11Device* dev, ID3D11DeviceContext* ctx, const uint8_t* bytes, size_t byteLen) {
    if (!bytes || byteLen == 0) return nullptr;
    int w = 0, h = 0, comp = 0;
    uint8_t* decoded = stbi_load_from_memory(bytes, static_cast<int>(byteLen), &w, &h, &comp, 4);
    if (!decoded || w <= 0 || h <= 0) {
        if (decoded) stbi_image_free(decoded);
        return nullptr;
    }
    std::vector<uint8_t> pixels = DownsampleIfNeeded(decoded, w, h, 1024);
    stbi_image_free(decoded);

    D3D11_TEXTURE2D_DESC td{};
    td.Width            = static_cast<UINT>(w);
    td.Height           = static_cast<UINT>(h);
    td.MipLevels        = 0;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags        = D3D11_RESOURCE_MISC_GENERATE_MIPS;

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex)) || !tex) return nullptr;

    ctx->UpdateSubresource(tex, 0, nullptr, pixels.data(), static_cast<UINT>(w) * 4, 0);

    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format                    = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MostDetailedMip = 0;
    sd.Texture2D.MipLevels       = static_cast<UINT>(-1);

    ID3D11ShaderResourceView* srv = nullptr;
    if (SUCCEEDED(dev->CreateShaderResourceView(tex, &sd, &srv)) && srv) {
        ctx->GenerateMips(srv);
    }
    tex->Release();
    return srv;
}

struct ClassifiedMat {
    int   texIndex    = -1;
    Vec4  baseColor   = {1.0f, 1.0f, 1.0f, 1.0f};
    Vec3  emissive    = {0.0f, 0.0f, 0.0f};
    float matId       = 10.0f;
    bool  paintable   = false;
    bool  doubleSided = false;
};

ClassifiedMat ClassifyMaterial(const cgltf_data* data, const cgltf_material* mat, const GltfLoadOptions& opts) {
    ClassifiedMat r;
    if (!mat) return r;

    r.doubleSided = (mat->double_sided != 0);
    std::string mname = ToLowerStr(mat->name);

    const float* bc = mat->pbr_metallic_roughness.base_color_factor;
    r.baseColor = {bc[0], bc[1], bc[2], bc[3]};
    float metallic = mat->pbr_metallic_roughness.metallic_factor;

    if (mat->has_pbr_metallic_roughness && mat->pbr_metallic_roughness.base_color_texture.texture &&
        mat->pbr_metallic_roughness.base_color_texture.texture->image) {
        cgltf_image* img = mat->pbr_metallic_roughness.base_color_texture.texture->image;
        r.texIndex = static_cast<int>(img - data->images);
    }

    r.emissive = {mat->emissive_factor[0], mat->emissive_factor[1], mat->emissive_factor[2]};
    float emMag = r.emissive.x + r.emissive.y + r.emissive.z;

    auto isName = [&](const char* sub) { return mname.find(sub) != std::string::npos; };

    bool isGlassName = isName("glass") || isName("windscreen") || isName("vidro") || isName("visor");

    // 1. Materiales emisivos HDR (luces de vehículos, farolas, semáforos)
    if (emMag > 0.15f) {
        r.matId = 7.0f;
        return r;
    }
    if (opts.isTrafficLight) {
        if (isName("ampel_rot")) {
            r.matId = 7.0f;
            r.emissive = {1.35f, 0.08f, 0.10f};
            r.baseColor = {1.0f, 0.15f, 0.15f, 1.0f};
            return r;
        }
        if (isName("ampel_gruen")) {
            r.matId = 7.0f;
            r.emissive = {0.10f, 1.30f, 0.38f};
            r.baseColor = {0.20f, 1.0f, 0.45f, 1.0f};
            return r;
        }
        if (isName("ampel_gelb")) {
            r.baseColor = {0.25f, 0.18f, 0.03f, 1.0f};
            r.matId = 10.0f;
            return r;
        }
    }
    if (opts.isStreetLamp && isName("flor_amarela")) {
        r.matId = 7.0f;
        r.emissive = {1.20f, 0.90f, 0.42f};
        r.baseColor = {1.0f, 0.88f, 0.58f, 1.0f};
        return r;
    }
    if (opts.isVehicle) {
        if (isName("headlight") || isName("light_emissive")) {
            r.matId = 7.0f;
            r.emissive = {1.35f, 1.28f, 1.05f};
            r.baseColor = {1.0f, 0.96f, 0.86f, 1.0f};
            return r;
        }
        if (isName("brakelight") || isName("taillight") || isName("reflector_bl") || isName("reflector_tl") || isName("reflector_rl")) {
            r.matId = 7.0f;
            r.emissive = {1.45f, 0.08f, 0.12f};
            r.baseColor = {1.0f, 0.12f, 0.14f, 1.0f};
            return r;
        }
        if (isName("signallight") || isName("turnlight") || isName("flor_amarela")) {
            r.matId = 7.0f;
            r.emissive = {1.15f, 0.85f, 0.38f};
            return r;
        }
        // En taxi y autobús del kit-cidade, 'vermelho' es solo el piloto trasero
        if ((isName("vermelho") && mname == "vermelho") && opts.paintableBody == false) {
            r.matId = 7.0f;
            r.emissive = {1.35f, 0.10f, 0.12f};
            return r;
        }
    }

    // 2. Cristales / ventanales oscuros con reflejo claro
    if (isGlassName && r.texIndex < 0) {
        r.matId = 9.0f;
        if (opts.isVehicle) {
            r.baseColor = {0.06f, 0.09f, 0.14f, 1.0f};
        }
        return r;
    }

    // 3. Carrocería / cromo Clearcoat de autos
    if (opts.isVehicle) {
        bool isBodyPaint = isName("mt_body") || isName("mt_mirrorcover") ||
                           isName("paint 1") || isName("paint 2") ||
                           mname == "body" ||
                           (opts.paintableBody && isName("vermelho"));
        if (isBodyPaint) {
            r.paintable = true;
            r.matId = 8.0f;
            return r;
        }
        if (isName("chrome") || isName("mirror") || isName("alloy") || isName("rim") || metallic > 0.65f) {
            r.matId = 8.0f;
            return r;
        }
    }

    // 4. PBR estándar con soporte de textura + reflejo urbano en ventanales (isBuilding)
    if (opts.isBuilding && isGlassName) {
        r.matId = 9.0f;
        return r;
    }

    r.matId = 10.0f;
    return r;
}

struct BatchKey {
    int  texIndex;
    bool paintable;
    bool doubleSided;
    int  emR, emG, emB;
    bool operator<(const BatchKey& o) const {
        return std::tie(texIndex, paintable, doubleSided, emR, emG, emB)
             < std::tie(o.texIndex, o.paintable, o.doubleSided, o.emR, o.emG, o.emB);
    }
};

struct RawTri {
    ModelVertex v[3];
};

void BuildBoneMatricesFromNodes(
    const std::vector<GltfSkelNode>& nodes,
    const std::vector<int>& jointNodes,
    const std::vector<Mat4>& invBindMatrices,
    const std::vector<Mat4>& localMats,
    std::vector<Mat4>& outJointGlobals,
    Mat4 outBones[96],
    const Mat4& postTransform
) {
    const size_t nc = nodes.size();
    std::vector<Mat4> globals(nc, Mat4::Identity());
    std::vector<uint8_t> done(nc, 0);

    auto evalNode = [&](auto& self, int idx) -> const Mat4& {
        if (done[idx]) return globals[idx];
        int p = nodes[idx].parent;
        if (p >= 0 && p < static_cast<int>(nc)) {
            globals[idx] = localMats[idx] * self(self, p);
        } else {
            globals[idx] = localMats[idx];
        }
        done[idx] = 1;
        return globals[idx];
    };

    for (size_t i = 0; i < nc; ++i) evalNode(evalNode, static_cast<int>(i));

    outJointGlobals = globals;
    size_t jc = std::min<size_t>(jointNodes.size(), 96);
    for (size_t j = 0; j < jc; ++j) {
        int ni = jointNodes[j];
        Mat4 g = (ni >= 0 && ni < static_cast<int>(nc)) ? globals[ni] : Mat4::Identity();
        outBones[j] = (invBindMatrices[j] * g) * postTransform;
    }
    for (size_t j = jc; j < 96; ++j) outBones[j] = postTransform;
}

Mat4 SampleLocalMat(const GltfSkelNode& nd) {
    return nd.hasMatrix ? nd.matrix : Mat4::FromTRS(nd.t, nd.r, nd.s);
}

void EvaluateClipLocals(const GltfModel& m, int clipIdx, float timeSec, std::vector<Mat4>& outLocals) {
    size_t nc = m.nodes.size();
    std::vector<Vec3> ts(nc);
    std::vector<Quat> rs(nc);
    std::vector<Vec3> ss(nc);
    outLocals.resize(nc);
    for (size_t i = 0; i < nc; ++i) {
        ts[i] = m.nodes[i].t;
        rs[i] = m.nodes[i].r;
        ss[i] = m.nodes[i].s;
        outLocals[i] = SampleLocalMat(m.nodes[i]);
    }
    if (clipIdx < 0 || clipIdx >= static_cast<int>(m.clips.size())) return;

    const GltfAnimClip& clip = m.clips[clipIdx];
    float t = (clip.duration > 1e-4f) ? fmodf(std::max(0.0f, timeSec), clip.duration) : 0.0f;

    std::vector<bool> animated(nc, false);
    for (const auto& ch : clip.channels) {
        if (ch.nodeIdx < 0 || ch.nodeIdx >= static_cast<int>(nc) || ch.times.empty()) continue;
        animated[ch.nodeIdx] = true;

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
            ts[ch.nodeIdx] = { a[0] + (b[0] - a[0]) * alpha, a[1] + (b[1] - a[1]) * alpha, a[2] + (b[2] - a[2]) * alpha };
        } else if (ch.path == 1) {
            const float* a = &ch.values[i0 * 4];
            const float* b = &ch.values[i1 * 4];
            Quat qa{a[0], a[1], a[2], a[3]};
            Quat qb{b[0], b[1], b[2], b[3]};
            rs[ch.nodeIdx] = Quat::Slerp(qa, qb, alpha);
        } else if (ch.path == 2) {
            const float* a = &ch.values[i0 * 3];
            const float* b = &ch.values[i1 * 3];
            ss[ch.nodeIdx] = { a[0] + (b[0] - a[0]) * alpha, a[1] + (b[1] - a[1]) * alpha, a[2] + (b[2] - a[2]) * alpha };
        }
    }

    for (size_t i = 0; i < nc; ++i) {
        if (animated[i]) {
            outLocals[i] = Mat4::FromTRS(ts[i], rs[i], ss[i]);
        }
    }
}

void UploadModelBatches(
    ID3D11Device* dev,
    const std::map<BatchKey, std::vector<RawTri>>& batches,
    GltfModel& out
) {
    std::vector<ModelVertex> verts;
    std::vector<UINT> indices;
    size_t totalTris = 0;
    for (const auto& kv : batches) totalTris += kv.second.size();
    verts.reserve(totalTris * 3);
    indices.reserve(totalTris * 3);

    for (const auto& kv : batches) {
        if (kv.second.empty()) continue;
        GltfSubMesh sub;
        sub.indexStart    = static_cast<UINT>(indices.size());
        sub.indexCount    = static_cast<UINT>(kv.second.size() * 3);
        sub.texIndex      = kv.first.texIndex;
        sub.paintable     = kv.first.paintable;
        sub.doubleSided   = kv.first.doubleSided;
        sub.emissiveColor = { kv.first.emR / 100.0f, kv.first.emG / 100.0f, kv.first.emB / 100.0f };

        for (const auto& tri : kv.second) {
            UINT base = static_cast<UINT>(verts.size());
            verts.push_back(tri.v[0]);
            verts.push_back(tri.v[1]);
            verts.push_back(tri.v[2]);
            indices.push_back(base + 0);
            indices.push_back(base + 1);
            indices.push_back(base + 2);
        }
        out.submeshes.push_back(sub);
    }

    out.triCount = static_cast<UINT>(totalTris);
    if (verts.empty() || indices.empty()) return;

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(ModelVertex));
    vbd.Usage     = D3D11_USAGE_DEFAULT;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{};
    vsd.pSysMem = verts.data();
    dev->CreateBuffer(&vbd, &vsd, &out.vb);

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(UINT));
    ibd.Usage     = D3D11_USAGE_DEFAULT;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{};
    isd.pSysMem = indices.data();
    dev->CreateBuffer(&ibd, &isd, &out.ib);
}

} // namespace

bool LoadGltfModel(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::string& path, const GltfLoadOptions& opts, GltfModel& out) {
    ReleaseGltfModel(out);

    cgltf_options copt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&copt, path.c_str(), &data) != cgltf_result_success || !data) {
        return false;
    }
    if (cgltf_load_buffers(&copt, data, path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }

    // 1. Cargar texturas embebidas
    out.textures.resize(data->images_count, nullptr);
    for (cgltf_size i = 0; i < data->images_count; ++i) {
        const cgltf_image& img = data->images[i];
        if (img.buffer_view && img.buffer_view->buffer && img.buffer_view->buffer->data) {
            const uint8_t* ptr = static_cast<const uint8_t*>(img.buffer_view->buffer->data) + img.buffer_view->offset;
            out.textures[i] = CreateTextureFromMemory(dev, ctx, ptr, img.buffer_view->size);
        }
    }

    // 2. Cargar esqueleto y animaciones si existen
    bool keepRuntimeSkin = (data->skins_count > 0 && !opts.bakeStaticRestSkin);
    out.hasSkin = keepRuntimeSkin;

    std::unordered_map<const cgltf_node*, int> nodePtrToIdx;
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        nodePtrToIdx[&data->nodes[i]] = static_cast<int>(i);
    }

    std::vector<int> skinJointBase(data->skins_count, 0);
    if (data->skins_count > 0) {
        out.nodes.resize(data->nodes_count);
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            const cgltf_node& cn = data->nodes[i];
            GltfSkelNode& sn = out.nodes[i];
            sn.parent = cn.parent ? nodePtrToIdx[cn.parent] : -1;
            sn.hasMatrix = (cn.has_matrix != 0);
            if (cn.has_matrix) {
                memcpy(&sn.matrix.m[0][0], cn.matrix, sizeof(float) * 16);
            }
            if (cn.has_translation) sn.t = {cn.translation[0], cn.translation[1], cn.translation[2]};
            if (cn.has_rotation)    sn.r = {cn.rotation[0], cn.rotation[1], cn.rotation[2], cn.rotation[3]};
            if (cn.has_scale)       sn.s = {cn.scale[0], cn.scale[1], cn.scale[2]};
        }

        // Combinar todos los skins en la paleta unificada (hasta 96 joints, p.ej. Soldier body+visor)
        for (cgltf_size s = 0; s < data->skins_count; ++s) {
            const cgltf_skin* sk = &data->skins[s];
            skinJointBase[s] = static_cast<int>(out.jointNodes.size());
            std::vector<float> ibmFloats(sk->joints_count * 16, 0.0f);
            if (sk->inverse_bind_matrices) {
                cgltf_accessor_unpack_floats(sk->inverse_bind_matrices, ibmFloats.data(), sk->joints_count * 16);
            }
            for (cgltf_size j = 0; j < sk->joints_count; ++j) {
                if (out.jointNodes.size() >= 96) break;
                int ni = sk->joints[j] ? nodePtrToIdx[sk->joints[j]] : -1;
                out.jointNodes.push_back(ni);
                Mat4 ibm = Mat4::Identity();
                if (sk->inverse_bind_matrices) {
                    memcpy(&ibm.m[0][0], &ibmFloats[j * 16], sizeof(float) * 16);
                }
                out.invBindMatrices.push_back(ibm);
            }
        }

        // Cargar clips de animación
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
                if (!ch.times.empty()) {
                    clip.duration = std::max(clip.duration, ch.times.back());
                }
                size_t comp = (ptype == 1) ? 4 : 3;
                ch.values.resize(cnt * comp);
                cgltf_accessor_unpack_floats(cc.sampler->output, ch.values.data(), cnt * comp);
                clip.channels.push_back(std::move(ch));
            }
            out.clips.push_back(std::move(clip));
        }
    }

    // Calcular matrices de pose de reposo si hornearemos skin estático (civilian_rpm.glb)
    Mat4 restBones[96];
    std::vector<Mat4> dummyGlobals;
    if (opts.bakeStaticRestSkin && data->skins_count > 0) {
        std::vector<Mat4> locals(out.nodes.size());
        for (size_t i = 0; i < out.nodes.size(); ++i) locals[i] = SampleLocalMat(out.nodes[i]);
        BuildBoneMatricesFromNodes(out.nodes, out.jointNodes, out.invBindMatrices, locals, dummyGlobals, restBones, Mat4::Identity());
    }

    std::map<BatchKey, std::vector<RawTri>> batches;
    std::vector<const cgltf_node*> stack;

    const cgltf_scene* sc = data->scene ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
    if (sc) {
        for (cgltf_size i = 0; i < sc->nodes_count; ++i) stack.push_back(sc->nodes[i]);
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; ++i) {
            if (!data->nodes[i].parent) stack.push_back(&data->nodes[i]);
        }
    }

    std::unordered_map<const cgltf_skin*, int> skinPtrToIdx;
    for (cgltf_size s = 0; s < data->skins_count; ++s) skinPtrToIdx[&data->skins[s]] = static_cast<int>(s);

    // 3. Recorrer jerarquía y extraer triángulos
    while (!stack.empty()) {
        const cgltf_node* node = stack.back();
        stack.pop_back();

        std::string nname = ToLowerStr(node->name);
        if (!opts.skipNodeSubstrings.empty() && ContainsAny(nname, opts.skipNodeSubstrings)) {
            continue;
        }
        for (cgltf_size ch = 0; ch < node->children_count; ++ch) {
            stack.push_back(node->children[ch]);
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
                if (!opts.skipMatSubstrings.empty() && ContainsAny(matL, opts.skipMatSubstrings)) {
                    continue;
                }
            }

            const cgltf_accessor* posAcc = nullptr;
            const cgltf_accessor* normAcc = nullptr;
            const cgltf_accessor* uvAcc = nullptr;
            const cgltf_accessor* colAcc = nullptr;
            const cgltf_accessor* jntAcc = nullptr;
            const cgltf_accessor* wgtAcc = nullptr;

            for (cgltf_size ai = 0; ai < prim.attributes_count; ++ai) {
                const cgltf_attribute& attr = prim.attributes[ai];
                if (attr.type == cgltf_attribute_type_position) posAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) normAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0) uvAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_color && attr.index == 0) colAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_joints && attr.index == 0) jntAcc = attr.data;
                else if (attr.type == cgltf_attribute_type_weights && attr.index == 0) wgtAcc = attr.data;
            }
            if (!posAcc || posAcc->count == 0) continue;

            ClassifiedMat cm = ClassifyMaterial(data, prim.material, opts);

            cgltf_size vc = posAcc->count;
            std::vector<float> posF(vc * 3, 0.0f);
            cgltf_accessor_unpack_floats(posAcc, posF.data(), vc * 3);

            std::vector<float> normF;
            if (normAcc && normAcc->count == vc) {
                normF.resize(vc * 3, 0.0f);
                cgltf_accessor_unpack_floats(normAcc, normF.data(), vc * 3);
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
                    float wsum = wgtF[vi*4+0] + wgtF[vi*4+1] + wgtF[vi*4+2] + wgtF[vi*4+3];
                    for (int k = 0; k < 4; ++k) {
                        uint32_t jj = tmp[k] + static_cast<uint32_t>(jBase);
                        jntU[vi * 4 + k] = (jj < 96) ? jj : 0;
                        if (wsum > 1e-5f) wgtF[vi * 4 + k] /= wsum;
                    }
                    if (wsum <= 1e-5f) {
                        wgtF[vi * 4 + 0] = 1.0f;
                    }
                }
            }

            std::vector<ModelVertex> pVerts(vc);
            for (cgltf_size vi = 0; vi < vc; ++vi) {
                ModelVertex& mv = pVerts[vi];
                Vec3 p{posF[vi * 3 + 0], posF[vi * 3 + 1], posF[vi * 3 + 2]};
                Vec3 n = normF.empty() ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{normF[vi * 3 + 0], normF[vi * 3 + 1], normF[vi * 3 + 2]};

                if (keepRuntimeSkin) {
                    // Mantener espacio glTF RH; VS aplicará Bones (que incluyen modelToLH!)
                    mv.pos = p;
                    mv.normal = n;
                    if (!jntU.empty()) {
                        for (int k = 0; k < 4; ++k) {
                            mv.joints[k]  = jntU[vi * 4 + k];
                            mv.weights[k] = wgtF[vi * 4 + k];
                        }
                    } else {
                        mv.weights[0] = 1.0f;
                    }
                } else if (opts.bakeStaticRestSkin && !jntU.empty()) {
                    // Hornear skinning en pose de reposo en CPU, luego convertir RH -> DX11 LH
                    Vec3 sp{0.0f, 0.0f, 0.0f};
                    Vec3 sn{0.0f, 0.0f, 0.0f};
                    for (int k = 0; k < 4; ++k) {
                        float w = wgtF[vi * 4 + k];
                        if (w > 0.0f) {
                            Vec3 qp = restBones[jntU[vi * 4 + k]].TransformPoint3(p);
                            Vec3 qn = restBones[jntU[vi * 4 + k]].TransformNormal(n);
                            sp = sp + qp * w;
                            sn = sn + qn * w;
                        }
                    }
                    mv.pos = {sp.x, sp.y, -sp.z};
                    mv.normal = Normalize({sn.x, sn.y, -sn.z});
                } else {
                    Vec3 wp = nodeWorld.TransformPoint3(p);
                    Vec3 wn = nodeWorld.TransformNormal(n);
                    mv.pos = {wp.x, wp.y, -wp.z};
                    mv.normal = Normalize({wn.x, wn.y, -wn.z});
                }

                mv.uv = uvF.empty() ? Vec2{0.0f, 0.0f} : Vec2{uvF[vi * 2 + 0], uvF[vi * 2 + 1]};
                Vec4 vcCol = colF.empty() ? Vec4{1.0f, 1.0f, 1.0f, 1.0f} : Vec4{colF[vi * 4 + 0], colF[vi * 4 + 1], colF[vi * 4 + 2], colF[vi * 4 + 3]};
                mv.color = {
                    cm.baseColor.x * vcCol.x,
                    cm.baseColor.y * vcCol.y,
                    cm.baseColor.z * vcCol.z,
                    cm.baseColor.w * vcCol.w
                };
                mv.matId = cm.matId;
            }

            BatchKey bk{
                cm.texIndex,
                cm.paintable,
                cm.doubleSided,
                static_cast<int>(cm.emissive.x * 100.0f + 0.5f),
                static_cast<int>(cm.emissive.y * 100.0f + 0.5f),
                static_cast<int>(cm.emissive.z * 100.0f + 0.5f)
            };
            auto& dst = batches[bk];

            cgltf_size ic = prim.indices ? prim.indices->count : vc;
            for (cgltf_size k = 0; k + 2 < ic; k += 3) {
                uint32_t i0 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 0)) : static_cast<uint32_t>(k + 0);
                uint32_t i1 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 1)) : static_cast<uint32_t>(k + 1);
                uint32_t i2 = prim.indices ? static_cast<uint32_t>(cgltf_accessor_read_index(prim.indices, k + 2)) : static_cast<uint32_t>(k + 2);
                if (i0 >= vc || i1 >= vc || i2 >= vc) continue;

                RawTri tri;
                if (flipWinding) {
                    tri.v[0] = pVerts[i0];
                    tri.v[1] = pVerts[i2];
                    tri.v[2] = pVerts[i1];
                } else {
                    tri.v[0] = pVerts[i0];
                    tri.v[1] = pVerts[i1];
                    tri.v[2] = pVerts[i2];
                }
                if (normF.empty()) {
                    Vec3 fn = Normalize(Cross(tri.v[1].pos - tri.v[0].pos, tri.v[2].pos - tri.v[0].pos));
                    if (Dot(fn, fn) < 1e-6f) fn = {0.0f, 1.0f, 0.0f};
                    tri.v[0].normal = tri.v[1].normal = tri.v[2].normal = fn;
                }
                dst.push_back(tri);
            }
        }
    }

    if (batches.empty()) {
        cgltf_free(data);
        return false;
    }

    // 4. Normalización de escala, centrado X/Z, apoyo exacto en suelo Y=0 y rotación baseYawOffset
    if (keepRuntimeSkin) {
        // Evaluar pose inicial (Idle o clip 0) sobre una muestra de vértices skinned para AABB preciso
        int refClip = FindGltfClip(out, "idle");
        if (refClip < 0 && !out.clips.empty()) refClip = 0;

        Mat4 refBones[96];
        std::vector<Mat4> locals;
        EvaluateClipLocals(out, refClip, 0.0f, locals);
        BuildBoneMatricesFromNodes(out.nodes, out.jointNodes, out.invBindMatrices, locals, dummyGlobals, refBones, Mat4::Identity());

        Vec3 bmin{1e9f, 1e9f, 1e9f}, bmax{-1e9f, -1e9f, -1e9f};
        for (const auto& kv : batches) {
            for (const auto& tri : kv.second) {
                for (int vi = 0; vi < 3; ++vi) {
                    const ModelVertex& mv = tri.v[vi];
                    Vec3 sp{0.0f, 0.0f, 0.0f};
                    for (int k = 0; k < 4; ++k) {
                        if (mv.weights[k] > 0.0f) {
                            sp = sp + refBones[mv.joints[k]].TransformPoint3(mv.pos) * mv.weights[k];
                        }
                    }
                    // Convertir a LH y rotar baseYawOffset temporalmente para calcular bounds reales
                    Vec3 lh = RotateY({sp.x, sp.y, -sp.z}, opts.baseYawOffset);
                    bmin.x = std::min(bmin.x, lh.x); bmin.y = std::min(bmin.y, lh.y); bmin.z = std::min(bmin.z, lh.z);
                    bmax.x = std::max(bmax.x, lh.x); bmax.y = std::max(bmax.y, lh.y); bmax.z = std::max(bmax.z, lh.z);
                }
            }
        }
        Vec3 rawSz{bmax.x - bmin.x, bmax.y - bmin.y, bmax.z - bmin.z};
        float scale = 1.0f;
        if (opts.targetSize > 0.0f) {
            if (opts.sizeAxis == 1 && rawSz.y > 1e-4f) scale = opts.targetSize / rawSz.y;
            else if (opts.sizeAxis == 2 && std::max(rawSz.x, rawSz.z) > 1e-4f) scale = opts.targetSize / std::max(rawSz.x, rawSz.z);
            else if (opts.sizeAxis == 0) scale = opts.targetSize;
        }
        float cx = (bmin.x + bmax.x) * 0.5f;
        float cz = (bmin.z + bmax.z) * 0.5f;
        out.modelToLH = Mat4::Scaling(1.0f, 1.0f, -1.0f)
                      * Mat4::RotationY(opts.baseYawOffset)
                      * Mat4::Scaling(scale, scale, scale)
                      * Mat4::Translation(-cx * scale, -bmin.y * scale, -cz * scale);
        out.boundsSize = rawSz * scale;
    } else {
        Vec3 bmin{1e9f, 1e9f, 1e9f}, bmax{-1e9f, -1e9f, -1e9f};
        for (const auto& kv : batches) {
            for (const auto& tri : kv.second) {
                for (int vi = 0; vi < 3; ++vi) {
                    Vec3 p = RotateY(tri.v[vi].pos, opts.baseYawOffset);
                    bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
                    bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
                }
            }
        }
        Vec3 rawSz{bmax.x - bmin.x, bmax.y - bmin.y, bmax.z - bmin.z};
        float scale = 1.0f;
        if (opts.targetSize > 0.0f) {
            if (opts.sizeAxis == 1 && rawSz.y > 1e-4f) scale = opts.targetSize / rawSz.y;
            else if (opts.sizeAxis == 2 && std::max(rawSz.x, rawSz.z) > 1e-4f) scale = opts.targetSize / std::max(rawSz.x, rawSz.z);
            else if (opts.sizeAxis == 0) scale = opts.targetSize;
        }
        float cx = (bmin.x + bmax.x) * 0.5f;
        float cz = (bmin.z + bmax.z) * 0.5f;

        for (auto& kv : batches) {
            for (auto& tri : kv.second) {
                for (int vi = 0; vi < 3; ++vi) {
                    Vec3 p = RotateY(tri.v[vi].pos, opts.baseYawOffset);
                    tri.v[vi].pos = {
                        (p.x - cx) * scale,
                        (p.y - bmin.y) * scale,
                        (p.z - cz) * scale
                    };
                    tri.v[vi].normal = Normalize(RotateY(tri.v[vi].normal, opts.baseYawOffset));
                }
            }
        }
        out.boundsSize = rawSz * scale;
    }

    UploadModelBatches(dev, batches, out);
    cgltf_free(data);

    out.loaded = (out.vb != nullptr && out.ib != nullptr && out.triCount > 0);
    return out.loaded;
}

int FindGltfClip(const GltfModel& m, const char* nameSubstr) {
    if (!nameSubstr || m.clips.empty()) return -1;
    std::string needle = ToLowerStr(nameSubstr);
    for (int i = 0; i < static_cast<int>(m.clips.size()); ++i) {
        std::string nm = ToLowerStr(m.clips[i].name.c_str());
        if (nm.find(needle) != std::string::npos) return i;
    }
    return -1;
}

void EvaluateGltfSkin(const GltfModel& m, int clipIdx, float timeSec, Mat4 outBones[96]) {
    if (!m.hasSkin || m.nodes.empty()) {
        for (int i = 0; i < 96; ++i) outBones[i] = Mat4::Identity();
        return;
    }
    std::vector<Mat4> locals;
    std::vector<Mat4> dummyGlobals;
    EvaluateClipLocals(m, clipIdx, timeSec, locals);
    BuildBoneMatricesFromNodes(m.nodes, m.jointNodes, m.invBindMatrices, locals, dummyGlobals, outBones, m.modelToLH);
}

void ReleaseGltfModel(GltfModel& m) {
    if (m.ib) { m.ib->Release(); m.ib = nullptr; }
    if (m.vb) { m.vb->Release(); m.vb = nullptr; }
    for (auto*& srv : m.textures) {
        if (srv) { srv->Release(); srv = nullptr; }
    }
    m.textures.clear();
    m.submeshes.clear();
    m.nodes.clear();
    m.jointNodes.clear();
    m.invBindMatrices.clear();
    m.clips.clear();
    m.loaded = false;
    m.triCount = 0;
}
