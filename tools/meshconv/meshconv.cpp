// meshconv - converts FBX/OBJ/etc. via Assimp into the NoUnityTiny .nmesh
// binary + .nmesh.json sidecar consumed by the builder and runtime.
//
// Axis convention: output is Unity-style left-handed (x negated relative to
// the FBX right-handed data, triangle winding flipped, quaternion y/z
// negated). Units are converted to meters using the FBX unit scale factor.
//
// .nmesh binary layout (little endian):
//   u32 magic 'NMS1'  u32 meshCount
//   per mesh:
//     u32 nameLen, name bytes
//     u32 vertexCount, u32 indexCount, u32 flags (1=normals 2=tangents 4=uv0
//         8=uv1 16=colors 32=bones)
//     f32 pos[3*v]; [f32 nrm[3*v]]; [f32 tan[4*v]]; [f32 uv0[2*v]];
//     [f32 uv1[2*v]]; [f32 col[4*v]]; [u16 boneIdx[4*v], f32 boneW[4*v]]
//     u32 idx[indexCount]
//     u32 boneCount; per bone: u32 nodeNameLen, name, f32 offset[16] (column major)
//   u32 animCount
//   per anim:
//     u32 nameLen, name; f32 duration (seconds); u32 channelCount
//     per channel: u32 nodeNameLen, name;
//        u32 npos; f32 (t,x,y,z)*npos
//        u32 nrot; f32 (t,x,y,z,w)*nrot
//        u32 nscl; f32 (t,x,y,z)*nscl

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

int main(int argc, char** argv){
    if (argc < 4){ fprintf(stderr,"usage: meshconv in.fbx out.nmesh out.nmesh.json [globalScale]\n"); return 1; }
    float globalScale = argc > 4 ? (float)atof(argv[4]) : 1.0f;

    Assimp::Importer imp;
    imp.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS, false);
    imp.SetPropertyInteger(AI_CONFIG_PP_LBW_MAX_WEIGHTS, 4);
    const aiScene* sc = imp.ReadFile(argv[1],
        aiProcess_Triangulate | aiProcess_CalcTangentSpace |
        aiProcess_GenSmoothNormals | aiProcess_LimitBoneWeights |
        aiProcess_SortByPType);
    if (!sc){ fprintf(stderr,"assimp: %s\n", imp.GetErrorString()); return 1; }

    // Unit scale: FBX stores cm by default; Unity converts to meters.
    float unitScale = 1.0f;
    if (sc->mMetaData){
        double d = 0; float f = 0;
        if (sc->mMetaData->Get("UnitScaleFactor", d) && d != 0) unitScale = (float)(d * 0.01);
        else if (sc->mMetaData->Get("UnitScaleFactor", f) && f != 0) unitScale = f * 0.01f;
    }
    gScale = unitScale * globalScale;

    out = fopen(argv[2], "wb");
    if (!out){ perror("open out"); return 1; }

    fwrite("NMS1", 4, 1, out);
    wU32(sc->mNumMeshes);
    for (unsigned mi = 0; mi < sc->mNumMeshes; mi++){
        const aiMesh* m = sc->mMeshes[mi];
        std::string name = m->mName.C_Str();
        wStr(name);
        uint32_t flags = 0;
        if (m->HasNormals()) flags |= 1;
        if (m->HasTangentsAndBitangents()) flags |= 2;
        if (m->HasTextureCoords(0)) flags |= 4;
        if (m->HasTextureCoords(1)) flags |= 8;
        if (m->HasVertexColors(0)) flags |= 16;
        if (m->HasBones()) flags |= 32;
        uint32_t nv = m->mNumVertices, ni = m->mNumFaces * 3;
        wU32(nv); wU32(ni); wU32(flags);
        for (unsigned i = 0; i < nv; i++){ // x negated: RH -> LH
            wF32(-m->mVertices[i].x * gScale); wF32(m->mVertices[i].y * gScale); wF32(m->mVertices[i].z * gScale);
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
        for (unsigned f = 0; f < m->mNumFaces; f++){ // winding flipped for LH
            const aiFace& fa = m->mFaces[f];
            wU32(fa.mIndices[0]); wU32(fa.mIndices[2]); wU32(fa.mIndices[1]);
        }
        wU32(m->HasBones() ? m->mNumBones : 0);
        for (unsigned b = 0; m->HasBones() && b < m->mNumBones; b++){
            const aiBone* bo = m->mBones[b];
            wStr(bo->mName.C_Str());
            // offset matrix: mirror about YZ plane on both sides, scale translation
            aiMatrix4x4 M = bo->mOffsetMatrix;
            // B' = S * F * B * F * S^-1 where F=diag(-1,1,1,1), S=uniform scale.
            float e[16] = { M.a1, M.a2, M.a3, M.a4,
                            M.b1, M.b2, M.b3, M.b4,
                            M.c1, M.c2, M.c3, M.c4,
                            0, 0, 0, 1 };
            // apply F on both sides: negate row0 and col0 (their intersection negates twice)
            e[1] = -e[1]; e[2] = -e[2]; e[3] = -e[3];
            e[4] = -e[4]; e[8] = -e[8];
            // translation column scaled to meters
            e[3] *= gScale; e[7] *= gScale; e[11] *= gScale;
            // write column-major
            float cm[16] = { e[0],e[4],e[8],0,  e[1],e[5],e[9],0,  e[2],e[6],e[10],0,  e[3],e[7],e[11],1 };
            fwrite(cm, 4, 16, out);
        }
    }

    // animations (node channels only; mesh anims unsupported)
    double fallbackTps = 30.0;
    wU32(sc->mNumAnimations);
    for (unsigned ai = 0; ai < sc->mNumAnimations; ai++){
        const aiAnimation* a = sc->mAnimations[ai];
        double tps = a->mTicksPerSecond > 0 ? a->mTicksPerSecond : fallbackTps;
        wStr(a->mName.C_Str());
        wF32((float)(a->mDuration / tps));
        wU32(a->mNumChannels);
        for (unsigned c = 0; c < a->mNumChannels; c++){
            const aiNodeAnim* ch = a->mChannels[c];
            wStr(ch->mNodeName.C_Str());
            wU32(ch->mNumPositionKeys);
            for (unsigned k = 0; k < ch->mNumPositionKeys; k++){
                wF32((float)(ch->mPositionKeys[k].mTime / tps));
                aiVector3D v = ch->mPositionKeys[k].mValue;
                wF32(-v.x * gScale); wF32(v.y * gScale); wF32(v.z * gScale);
            }
            wU32(ch->mNumRotationKeys);
            for (unsigned k = 0; k < ch->mNumRotationKeys; k++){
                wF32((float)(ch->mRotationKeys[k].mTime / tps));
                aiQuaternion q = ch->mRotationKeys[k].mValue;
                wF32(q.x); wF32(-q.y); wF32(-q.z); wF32(q.w);
            }
            wU32(ch->mNumScalingKeys);
            for (unsigned k = 0; k < ch->mNumScalingKeys; k++){
                wF32((float)(ch->mScalingKeys[k].mTime / tps));
                aiVector3D v = ch->mScalingKeys[k].mValue;
                wF32(v.x); wF32(v.y); wF32(v.z);
            }
        }
    }
    fclose(out);

    // sidecar JSON: node hierarchy + mesh/material tables for the builder
    json j;
    j["unitScale"] = gScale;
    json nodes = json::array();
    // flatten node tree, breadth-first-ish via recursion, parent index refs
    struct Rec {
        json* nodes; float scale;
        void walk(const aiNode* n, int parent){
            json e;
            e["name"] = n->mName.C_Str();
            e["parent"] = parent;
            aiVector3D t, s; aiQuaternion r;
            n->mTransformation.Decompose(s, r, t);
            bool isRoot = parent < 0;
            float posScale = scale;
            e["pos"] = { -t.x * posScale, t.y * posScale, t.z * posScale };
            e["rot"] = { r.x, -r.y, -r.z, r.w };
            e["scale"] = { s.x, s.y, s.z };
            (void)isRoot;
            json ms = json::array();
            for (unsigned i = 0; i < n->mNumMeshes; i++) ms.push_back(n->mMeshes[i]);
            e["meshes"] = ms;
            int self = (int)nodes->size();
            nodes->push_back(e);
            for (unsigned i = 0; i < n->mNumChildren; i++) walk(n->mChildren[i], self);
        }
        json* nodesPtrHack;
    } rec{ &nodes, gScale };
    rec.walk(sc->mRootNode, -1);
    j["nodes"] = nodes;

    json meshes = json::array();
    for (unsigned mi = 0; mi < sc->mNumMeshes; mi++){
        const aiMesh* m = sc->mMeshes[mi];
        json e;
        e["name"] = m->mName.C_Str();
        e["material"] = mi < sc->mNumMeshes ? (int)m->mMaterialIndex : -1;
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
