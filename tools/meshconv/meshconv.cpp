// meshconv - converts FBX/OBJ/etc. via Assimp into the NoUnityTiny .nmesh
// binary + .nmesh.json sidecar consumed by the builder and runtime.
//
// Unity-style import semantics:
//  - axis conversion RH->LH: x negated, triangle winding flipped, quaternion
//    y/z negated; units converted to meters via the FBX unit scale.
//  - FBX rotation pivots are baked the way Unity bakes them: each node's
//    origin is moved to its rotation pivot (position += pivot, vertices -=
//    pivot, children positions -= parent pivot). This keeps game code that
//    overwrites a node's local rotation spinning around the visually correct
//    point, exactly like in Unity.
//  - animation channels that assimp attaches to $AssimpFbx$ partial nodes
//    are remapped onto their real node.
//
// .nmesh binary layout: see loadNMesh in runtime/src/scene.cpp.

#include <assimp/Importer.hpp>
#include <assimp/scene.h>
#include <assimp/postprocess.h>
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <map>

using json = nlohmann::json;

static FILE* out;
static void wU32(uint32_t v){ fwrite(&v,4,1,out); }
static void wF32(float v){ fwrite(&v,4,1,out); }
static void wStr(const std::string& s){ wU32((uint32_t)s.size()); fwrite(s.data(),1,s.size(),out); }

static float gScale = 1.0f;

struct RealNode {
    std::string name;
    int parent = -1;
    aiMatrix4x4 local;        // unity-style local (pivot-baked), FBX units/axes
    aiVector3D pivot{0,0,0};  // rotation pivot in the node's original space
    aiVector3D preT{0,0,0};   // composed pre-rotation translation (T+Roff+Rp)
    aiMatrix4x4 preRot;       // PreRotation matrix
    std::vector<unsigned> meshes;
};

static bool isPartial(const char* n, std::string* base = nullptr, std::string* part = nullptr){
    const char* p = strstr(n, "_$AssimpFbx$_");
    if (!p) return false;
    if (base) *base = std::string(n, p - n);
    if (part) *part = std::string(p + 13);
    return true;
}

static std::vector<RealNode> gNodes;

static void walk(const aiNode* n, int parentReal, aiMatrix4x4 pending,
                 aiVector3D pendingPivot, bool havePivot, aiMatrix4x4 pendingPreRot,
                 const aiVector3D& parentPivot){
    std::string base, part;
    if (isPartial(n->mName.C_Str(), &base, &part)){
        aiMatrix4x4 acc = pending * n->mTransformation;
        aiVector3D piv = pendingPivot;
        bool hp = havePivot;
        aiMatrix4x4 pre = pendingPreRot;
        if (part == "RotationPivot" && !hp){
            aiVector3D s, t; aiQuaternion r;
            n->mTransformation.Decompose(s, r, t);
            piv = t; hp = true;
        }
        if (part == "PreRotation") pre = n->mTransformation;
        for (unsigned i = 0; i < n->mNumChildren; i++)
            walk(n->mChildren[i], parentReal, acc, piv, hp, pre, parentPivot);
        return;
    }
    // real node
    RealNode rn;
    rn.name = n->mName.C_Str();
    rn.parent = parentReal;
    rn.pivot = havePivot ? pendingPivot : aiVector3D{0,0,0};
    rn.preRot = pendingPreRot;
    aiMatrix4x4 full = pending * n->mTransformation;
    // unityLocal = translate(-parentPivot) * full * translate(+ownPivot)
    aiMatrix4x4 tp; aiMatrix4x4::Translation(rn.pivot, tp);
    aiMatrix4x4 tpp; aiMatrix4x4::Translation(-parentPivot, tpp);
    rn.local = tpp * full * tp;
    for (unsigned i = 0; i < n->mNumMeshes; i++) rn.meshes.push_back(n->mMeshes[i]);
    int self = (int)gNodes.size();
    gNodes.push_back(rn);
    aiMatrix4x4 id;
    for (unsigned i = 0; i < n->mNumChildren; i++)
        walk(n->mChildren[i], self, id, {0,0,0}, false, aiMatrix4x4(), rn.pivot);
}

int main(int argc, char** argv){
    if (argc < 4){ fprintf(stderr,"usage: meshconv in.fbx out.nmesh out.nmesh.json [globalScale]\n"); return 1; }
    float globalScale = argc > 4 ? (float)atof(argv[4]) : 1.0f;

    Assimp::Importer imp;
    imp.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, true);
    imp.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 4);
    const aiScene* sc = imp.ReadFile(argv[1],
        aiProcess_Triangulate | aiProcess_CalcTangentSpace |
        aiProcess_GenSmoothNormals | aiProcess_LimitBoneWeights |
        aiProcess_SortByPType);
    if (!sc){ fprintf(stderr,"assimp: %s\n", imp.GetErrorString()); return 1; }

    float unitScale = 1.0f;
    if (sc->mMetaData){
        double d = 0; float f = 0;
        if (sc->mMetaData->Get("UnitScaleFactor", d) && d != 0) unitScale = (float)(d * 0.01);
        else if (sc->mMetaData->Get("UnitScaleFactor", f) && f != 0) unitScale = f * 0.01f;
    }
    gScale = unitScale * globalScale;

    gNodes.clear();
    walk(sc->mRootNode, -1, aiMatrix4x4(), {0,0,0}, false, aiMatrix4x4(), {0,0,0});

    // pivot of the node owning each mesh (for vertex re-origin)
    std::vector<aiVector3D> meshPivot(sc->mNumMeshes, {0,0,0});
    for (auto& rn : gNodes)
        for (unsigned mi : rn.meshes) meshPivot[mi] = rn.pivot;

    out = fopen(argv[2], "wb");
    if (!out){ perror("open out"); return 1; }

    fwrite("NMS1", 4, 1, out);
    wU32(sc->mNumMeshes);
    for (unsigned mi = 0; mi < sc->mNumMeshes; mi++){
        const aiMesh* m = sc->mMeshes[mi];
        const aiVector3D piv = meshPivot[mi];
        wStr(m->mName.C_Str());
        uint32_t flags = 0;
        if (m->HasNormals()) flags |= 1;
        if (m->HasTangentsAndBitangents()) flags |= 2;
        if (m->HasTextureCoords(0)) flags |= 4;
        if (m->HasTextureCoords(1)) flags |= 8;
        if (m->HasVertexColors(0)) flags |= 16;
        if (m->HasBones()) flags |= 32;
        uint32_t nv = m->mNumVertices, ni = m->mNumFaces * 3;
        wU32(nv); wU32(ni); wU32(flags);
        for (unsigned i = 0; i < nv; i++){
            aiVector3D v = m->mVertices[i] - piv;
            wF32(-v.x * gScale); wF32(v.y * gScale); wF32(v.z * gScale);
        }
        if (flags & 1) for (unsigned i = 0; i < nv; i++){
            wF32(-m->mNormals[i].x); wF32(m->mNormals[i].y); wF32(m->mNormals[i].z);
        }
        if (flags & 2) for (unsigned i = 0; i < nv; i++){
            wF32(-m->mTangents[i].x); wF32(m->mTangents[i].y); wF32(m->mTangents[i].z); wF32(1.0f);
        }
        if (flags & 4) for (unsigned i = 0; i < nv; i++){
            wF32(m->mTextureCoords[0][i].x); wF32(m->mTextureCoords[0][i].y);
        }
        if (flags & 8) for (unsigned i = 0; i < nv; i++){
            wF32(m->mTextureCoords[1][i].x); wF32(m->mTextureCoords[1][i].y);
        }
        if (flags & 16) for (unsigned i = 0; i < nv; i++){
            aiColor4D c = m->mColors[0][i]; wF32(c.r); wF32(c.g); wF32(c.b); wF32(c.a);
        }
        if (flags & 32){
            std::vector<uint16_t> bi(nv * 4, 0);
            std::vector<float> bw(nv * 4, 0.f);
            std::vector<int> cnt(nv, 0);
            for (unsigned b = 0; b < m->mNumBones; b++){
                for (unsigned w = 0; w < m->mBones[b]->mNumWeights; w++){
                    const aiVertexWeight& vw = m->mBones[b]->mWeights[w];
                    int c = cnt[vw.mVertexId];
                    if (c < 4){ bi[vw.mVertexId*4+c] = (uint16_t)b; bw[vw.mVertexId*4+c] = vw.mWeight; cnt[vw.mVertexId]++; }
                }
            }
            fwrite(bi.data(), 2, bi.size(), out);
            fwrite(bw.data(), 4, bw.size(), out);
        }
        for (unsigned f = 0; f < m->mNumFaces; f++){
            const aiFace& fa = m->mFaces[f];
            wU32(fa.mIndices[0]); wU32(fa.mIndices[2]); wU32(fa.mIndices[1]);
        }
        wU32(m->HasBones() ? m->mNumBones : 0);
        for (unsigned b = 0; m->HasBones() && b < m->mNumBones; b++){
            const aiBone* bo = m->mBones[b];
            wStr(bo->mName.C_Str());
            // offset (bind) matrix: account for vertex re-origin (v' = v - piv),
            // then mirror about YZ plane on both sides and scale translation.
            aiMatrix4x4 M = bo->mOffsetMatrix;
            aiMatrix4x4 tp; aiMatrix4x4::Translation(piv, tp);
            M = M * tp; // offset now maps re-origined verts into bone space
            float e[16] = { M.a1, M.a2, M.a3, M.a4,
                            M.b1, M.b2, M.b3, M.b4,
                            M.c1, M.c2, M.c3, M.c4,
                            0, 0, 0, 1 };
            e[1] = -e[1]; e[2] = -e[2]; e[3] = -e[3];
            e[4] = -e[4]; e[8] = -e[8];
            e[3] *= gScale; e[7] *= gScale; e[11] *= gScale;
            float cm[16] = { e[0],e[4],e[8],0,  e[1],e[5],e[9],0,  e[2],e[6],e[10],0,  e[3],e[7],e[11],1 };
            fwrite(cm, 4, 16, out);
        }
    }

    // ---- animations: remap partial-node channels onto real nodes
    struct OutKeyV { float t; float x,y,z; };
    struct OutKeyQ { float t; float x,y,z,w; };
    struct OutChannel {
        std::vector<OutKeyV> pos, scl;
        std::vector<OutKeyQ> rot;
    };
    // static info per real node for remapping offsets
    std::map<std::string, const RealNode*> nodeByName;
    for (auto& rn : gNodes) if (!nodeByName.count(rn.name)) nodeByName[rn.name] = &rn;

    double fallbackTps = 30.0;
    wU32(sc->mNumAnimations);
    for (unsigned ai = 0; ai < sc->mNumAnimations; ai++){
        const aiAnimation* a = sc->mAnimations[ai];
        double tps = a->mTicksPerSecond > 0 ? a->mTicksPerSecond : fallbackTps;
        std::map<std::string, OutChannel> chans;
        for (unsigned c = 0; c < a->mNumChannels; c++){
            const aiNodeAnim* ch = a->mChannels[c];
            std::string base = ch->mNodeName.C_Str(), part;
            bool partial = isPartial(ch->mNodeName.C_Str(), &base, &part);
            const RealNode* rn = nodeByName.count(base) ? nodeByName[base] : nullptr;
            OutChannel& oc = chans[base];
            // Translation keys: unityPos = key + pivot - parentPivot (relative
            // to how the static local was rebuilt). Static preT baked in local
            // already; keyed translation replaces T, so add (pivot-parentPivot).
            aiVector3D tOfs{0,0,0};
            if (rn){
                tOfs = rn->pivot;
                if (rn->parent >= 0) tOfs -= gNodes[rn->parent].pivot;
            }
            if (!partial || part == "Translation"){
                for (unsigned k = 0; k < ch->mNumPositionKeys; k++){
                    aiVector3D v = ch->mPositionKeys[k].mValue;
                    if (partial) v += tOfs;
                    oc.pos.push_back({(float)(ch->mPositionKeys[k].mTime/tps),
                                      -v.x*gScale, v.y*gScale, v.z*gScale});
                }
            }
            if (!partial || part == "Rotation"){
                for (unsigned k = 0; k < ch->mNumRotationKeys; k++){
                    aiQuaternion q = ch->mRotationKeys[k].mValue;
                    if (partial && rn){
                        aiMatrix3x3 pre3(rn->preRot);
                        aiQuaternion pq(pre3);
                        q = pq * q;
                    }
                    oc.rot.push_back({(float)(ch->mRotationKeys[k].mTime/tps),
                                      q.x, -q.y, -q.z, q.w});
                }
            }
            if (!partial || part == "Scaling"){
                for (unsigned k = 0; k < ch->mNumScalingKeys; k++){
                    aiVector3D v = ch->mScalingKeys[k].mValue;
                    oc.scl.push_back({(float)(ch->mScalingKeys[k].mTime/tps),
                                      v.x, v.y, v.z});
                }
            }
        }
        wStr(a->mName.C_Str());
        wF32((float)(a->mDuration / tps));
        wU32((uint32_t)chans.size());
        for (auto& [name, oc] : chans){
            wStr(name);
            wU32((uint32_t)oc.pos.size());
            for (auto& k : oc.pos){ wF32(k.t); wF32(k.x); wF32(k.y); wF32(k.z); }
            wU32((uint32_t)oc.rot.size());
            for (auto& k : oc.rot){ wF32(k.t); wF32(k.x); wF32(k.y); wF32(k.z); wF32(k.w); }
            wU32((uint32_t)oc.scl.size());
            for (auto& k : oc.scl){ wF32(k.t); wF32(k.x); wF32(k.y); wF32(k.z); }
        }
    }
    fclose(out);

    // ---- sidecar JSON
    json j;
    j["unitScale"] = gScale;
    json nodes = json::array();
    for (auto& rn : gNodes){
        json e;
        e["name"] = rn.name;
        e["parent"] = rn.parent;
        aiVector3D t, s; aiQuaternion r;
        rn.local.Decompose(s, r, t);
        e["pos"] = { -t.x * gScale, t.y * gScale, t.z * gScale };
        e["rot"] = { r.x, -r.y, -r.z, r.w };
        e["scale"] = { s.x, s.y, s.z };
        json ms = json::array();
        for (unsigned mi : rn.meshes) ms.push_back(mi);
        e["meshes"] = ms;
        nodes.push_back(e);
    }
    j["nodes"] = nodes;

    json meshes = json::array();
    for (unsigned mi = 0; mi < sc->mNumMeshes; mi++){
        const aiMesh* m = sc->mMeshes[mi];
        json e;
        e["name"] = m->mName.C_Str();
        e["material"] = (int)m->mMaterialIndex;
        e["bones"] = m->HasBones() ? (int)m->mNumBones : 0;
        e["verts"] = m->mNumVertices;
        meshes.push_back(e);
    }
    j["meshes"] = meshes;

    json mats = json::array();
    for (unsigned i = 0; i < sc->mNumMaterials; i++){
        aiString nm;
        sc->mMaterials[i]->Get(AI_MATKEY_NAME, nm);
        json e; e["name"] = nm.C_Str();
        aiColor4D col;
        if (sc->mMaterials[i]->Get(AI_MATKEY_COLOR_DIFFUSE, col) == AI_SUCCESS)
            e["diffuse"] = { col.r, col.g, col.b, col.a };
        aiString tex;
        if (sc->mMaterials[i]->GetTexture(aiTextureType_DIFFUSE, 0, &tex) == AI_SUCCESS)
            e["diffuseTex"] = tex.C_Str();
        mats.push_back(e);
    }
    j["materials"] = mats;

    json anims = json::array();
    for (unsigned ai = 0; ai < sc->mNumAnimations; ai++){
        const aiAnimation* a = sc->mAnimations[ai];
        double tps = a->mTicksPerSecond > 0 ? a->mTicksPerSecond : fallbackTps;
        json e; e["name"] = a->mName.C_Str(); e["duration"] = a->mDuration / tps;
        anims.push_back(e);
    }
    j["anims"] = anims;

    FILE* jf = fopen(argv[3], "wb");
    if (!jf){ perror("open json"); return 1; }
    std::string s = j.dump(1);
    fwrite(s.data(), 1, s.size(), jf);
    fclose(jf);
    return 0;
}
