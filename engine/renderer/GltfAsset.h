#pragma once

#include "engine/core/Math.h"
#include "engine/renderer/VertexTypes.h"

#include <d3d11.h>
#include <string>
#include <vector>

namespace eng {

class TextureFactory;

struct GltfSubMesh {
    UINT        indexStart = 0;
    UINT        indexCount = 0;
    PbrMaterial material;
};

struct GltfSkelNode {
    std::string name;
    int         parent    = -1;
    bool        hasMatrix = false;
    Mat4        matrix    = Mat4::Identity();
    Vec3        t         = {0.0f, 0.0f, 0.0f};
    Quat        r         = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3        s         = {1.0f, 1.0f, 1.0f};
};

struct GltfAnimChannel {
    int                nodeIdx = -1;
    int                path    = 0; // 0 = translation, 1 = rotation, 2 = scale
    std::vector<float> times;
    std::vector<float> values;
};

struct GltfAnimClip {
    std::string                  name;
    float                        duration = 0.0f;
    std::vector<GltfAnimChannel> channels;
};

struct HumanoidRig {
    int  hips          = -1;
    int  spine         = -1;
    int  spine1        = -1;
    int  spine2        = -1;
    int  neck          = -1;
    int  head          = -1;
    int  leftUpLeg     = -1;
    int  leftLeg       = -1;
    int  rightUpLeg    = -1;
    int  rightLeg      = -1;
    int  leftArm       = -1;
    int  leftForeArm   = -1;
    int  rightArm      = -1;
    int  rightForeArm  = -1;
    bool valid         = false;
    int  mappedCount   = 0;
};

struct HumanPoseOverlay {
    float leanPitch       = 0.0f; // forward/back torso lean (rad)
    float bankRoll        = 0.0f; // lateral roll when turning fast (rad)
    float headYaw         = 0.0f; // look left/right relative to body (rad)
    float headPitch       = 0.0f; // look up/down (rad)
    float crouchFactor    = 0.0f; // 0..1 crouch posture
    float airborneFactor  = 0.0f; // 0..1 in air
    float verticalVel     = 0.0f; // m/s vertical for jump/fall pose
    float ragdollFactor   = 0.0f; // 0..1 dynamic tumble pose
    float ragdollPhase    = 0.0f;
    float breathPhase     = 0.0f;
    float procSpeed       = 0.0f; // ground speed m/s for clip-less procedural bipeds
    float procStridePhase = 0.0f;
};

struct WheelMesh {
    MeshBuffer               mesh;
    std::vector<GltfSubMesh> submeshes;
    Vec3                     pivot  = {0.0f, 0.0f, 0.0f};
    float                    radius = 0.35f;
    float                    width  = 0.25f;
    bool                     valid  = false;
};

struct GltfLoadOptions {
    float                    targetSize         = 0.0f; // > 0 normalizes axis to targetSize meters
    int                      sizeAxis           = 1;    // 0 = raw scale, 1 = Y height, 2 = max(X,Z)
    float                    baseYawOffset      = 0.0f; // Y rotation to align front to +Z
    bool                     isVehicle          = false;
    bool                     isBuilding         = false;
    bool                     isStreetLamp       = false;
    bool                     isTrafficLight     = false;
    bool                     paintableBody      = true;
    bool                     bakeStaticRestSkin = false;
    bool                     extractWheels      = false;
    int                      maxTextureDim      = 1024;
    std::vector<std::string> skipNodeSubstrings;
    std::vector<std::string> skipMatSubstrings;
};

class GltfAsset {
public:
    bool Load(
        ID3D11Device* dev,
        ID3D11DeviceContext* ctx,
        TextureFactory& texFactory,
        const std::string& path,
        const GltfLoadOptions& opts);
    void Release();

    int  FindClip(const char* nameSubstr) const;
    void EvaluateSkin(int clipIdx, float timeSec, Mat4 outBones[96]) const;
    void EvaluateBlendedSkin(int clipA, float timeA, int clipB, float timeB, float blendAlpha, Mat4 outBones[96]) const;
    void EvaluateHumanSkin(
        int clipIdle, float timeIdle,
        int clipWalk, float timeWalk,
        int clipRun,  float timeRun,
        float wWalk,  float wRun,
        const HumanPoseOverlay& overlay,
        Mat4 outBones[96]) const;

    MeshBuffer                         chassis;
    std::vector<GltfSubMesh>           submeshes;
    WheelMesh                          wheels[4]; // 0=FL, 1=FR, 2=RL, 3=RR
    std::vector<ID3D11ShaderResourceView*> ownedTextures;

    bool                               hasSkin   = false;
    Mat4                               modelToLH = Mat4::Identity();
    float                              modelScale = 1.0f;
    std::vector<GltfSkelNode>          nodes;
    std::vector<int>                   jointNodes;
    std::vector<Mat4>                  invBindMatrices;
    std::vector<GltfAnimClip>          clips;
    HumanoidRig                        humanRig;

    Vec3 boundsSize  = {0.0f, 0.0f, 0.0f};
    UINT triCount    = 0;
    int  normalTexCount   = 0;
    int  ormTexCount      = 0;
    int  emissiveTexCount = 0;
    int  wheelCount       = 0;
    bool loaded      = false;
};

} // namespace eng
