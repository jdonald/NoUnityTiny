#!/usr/bin/env python3
"""NoUnityTiny builder: converts a Unity project into a runnable bundle for
the NoUnityTiny player, without Unity.

Usage:
    build.py <UnityProjectDir> [-o outdir] [--scene NAME ...]

Output layout:
    <outdir>/data/scenes/<Scene>.json
    <outdir>/data/models/<guid>.nmesh (+ .json sidecar)
    <outdir>/data/textures/<guid>.png
    <outdir>/data/fonts/<guid>.ttf
    <outdir>/data/app.json            (scene list, project name)
"""
import argparse
import copy
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import uyaml
import guiddb
import materials as materials_mod
import anims as anims_mod
import textures as textures_mod
from fileid import imported_file_id

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MESHCONV = os.path.join(ROOT, 'tools', 'meshconv', 'meshconv')

BUILTIN_EXTRA_GUID = '0000000000000000e000000000000000'
BUILTIN_DEFAULT_GUID = '0000000000000000f000000000000000'
BUILTIN_MESHES = {10202: 'Cube', 10206: 'Cylinder', 10207: 'Sphere',
                  10208: 'Capsule', 10209: 'Plane', 10210: 'Quad'}

# well-known package MonoBehaviour GUIDs (packages aren't in the project)
SUBSCENE_GUID = '45a335734b1572644a6a5d09d87adc65'

KNOWN_SCRIPT_GUIDS = {
    'f4688fdb7df04437aeb418b961361dc5': 'TextMeshProUGUI',
    '9541d86e2fd84c1d9990edf0852d74ab': 'TextMeshPro',
    '275b171dc5ec4993882348bdf72a6a27': 'TinyAnimationAuthoring',
    'b275e5f92732148048d7b77e264ac30e': 'PhysicsShapeAuthoring',
    'ccea9ea98e38942e0b0938c27ed1903e': 'PhysicsBodyAuthoring',
}

TRANSFORM_CLASSES = (4, 224)  # Transform, RectTransform


def log(*a):
    print('[build]', *a)


def warn(*a):
    print('[build:warn]', *a, file=sys.stderr)


# ---------------------------------------------------------------------------
# property-path modification application (prefab overrides)

def apply_property(body, path, value, obj_ref):
    """Apply a single PrefabInstance modification to a raw YAML dict."""
    parts = re.split(r'\.(?![^\[]*\])', path)
    # normalize Array access:  m_Materials.Array.data[3]
    tokens = []
    for p in parts:
        m = re.match(r'^(.*?)\.?Array$', p)
        tokens.append(p)
    cur = body
    i = 0
    toks = path.split('.')
    while i < len(toks):
        t = toks[i]
        last = (i == len(toks) - 1)
        m = re.match(r'^data\[(\d+)\]$', t)
        if t == 'Array':
            i += 1
            continue
        if m:
            idx = int(m.group(1))
            if not isinstance(cur, list):
                return False
            while len(cur) <= idx:
                cur.append({})
            if last:
                cur[idx] = obj_ref if obj_ref is not None else value
                return True
            cur = cur[idx]
            i += 1
            continue
        if last:
            if isinstance(cur, dict):
                existing = cur.get(t)
                if isinstance(existing, dict) and set(existing.keys()) & {'fileID'} and obj_ref is not None:
                    cur[t] = obj_ref
                elif obj_ref is not None and (existing is None or isinstance(existing, dict)):
                    cur[t] = obj_ref
                else:
                    cur[t] = value
                return True
            return False
        if isinstance(cur, dict):
            if t not in cur or cur[t] is None or not isinstance(cur[t], (dict, list)):
                cur[t] = {}
            cur = cur[t]
        else:
            return False
        i += 1
    return False


# ---------------------------------------------------------------------------

class DocSpace:
    """A set of Unity docs with unique integer ids; prefab expansion merges
    everything into one space with remapping."""

    def __init__(self):
        self.docs = {}       # id -> UDoc
        self.next_id = -1000

    def alloc(self):
        self.next_id -= 1
        return self.next_id

    def add(self, doc, did=None):
        if did is None:
            did = doc.file_id
        self.docs[did] = doc
        return did


class Builder:
    def __init__(self, project_dir, out_dir):
        self.project = os.path.abspath(project_dir)
        self.out = os.path.abspath(out_dir)
        self.data = os.path.join(self.out, 'data')
        os.makedirs(self.data, exist_ok=True)
        self.db = guiddb.GuidDB(self.project)
        log(f'guid db: {len(self.db.guid_to_path)} assets')
        # global asset tables (shared across scenes)
        self.textures = []
        self.tex_index = {}
        self.models = []
        self.model_index = {}
        self.model_sidecars = {}
        self.fonts = []
        self.font_index = {}
        self.anims = []
        self.anim_index = {}
        self.controller_cache = {}

    # ---------------- asset conversion ----------------

    def model_for(self, guid):
        if guid in self.model_index:
            return self.model_index[guid]
        src = self.db.path(guid)
        if not src:
            warn('model guid not found', guid)
            return -1
        meta = self.db.meta(guid) or {}
        mi = (meta.get('ModelImporter') or {})
        global_scale = ((mi.get('meshes') or {}).get('globalScale', 1)) or 1
        os.makedirs(os.path.join(self.data, 'models'), exist_ok=True)
        dst = os.path.join(self.data, 'models', guid + '.nmesh')
        side = dst + '.json'
        if not os.path.exists(side) or os.path.getmtime(side) < os.path.getmtime(src):
            r = subprocess.run([MESHCONV, src, dst, side, str(global_scale)],
                               capture_output=True, text=True)
            if r.returncode != 0:
                warn('meshconv failed for', src, r.stderr[-400:])
                return -1
        with open(side) as f:
            sidecar = json.load(f)
        idx = len(self.models)
        self.models.append({'id': guid, 'file': 'models/' + guid + '.nmesh'})
        self.model_index[guid] = idx
        self.model_sidecars[guid] = sidecar
        return idx

    def texture_for(self, guid):
        if guid in self.tex_index:
            return self.tex_index[guid]
        src = self.db.path(guid)
        if not src or os.path.splitext(src)[1].lower() not in guiddb.TEXTURE_EXTS:
            return -1
        try:
            desc = textures_mod.convert(src, os.path.join(self.data, 'textures'),
                                        guid, self.db.meta(guid))
        except Exception as e:  # noqa
            warn('texture convert failed', src, e)
            return -1
        idx = len(self.textures)
        self.textures.append(desc)
        self.tex_index[guid] = idx
        return idx

    def font_for(self, guid):
        """guid may point at a ttf/otf or a TMP font .asset referencing one."""
        if guid in self.font_index:
            return self.font_index[guid]
        src = self.db.path(guid)
        if not src:
            return -1
        ext = os.path.splitext(src)[1].lower()
        real = None
        if ext in guiddb.FONT_EXTS:
            real = guid
        elif ext == '.asset':
            # TMP font asset: find source font file guid
            try:
                with open(src, 'r', errors='replace') as f:
                    txt = f.read()
                m = re.search(r'm_SourceFontFileGUID: ([0-9a-f]{32})', txt)
                if m and self.db.path(m.group(1)):
                    real = m.group(1)
                else:
                    # fall back: same basename ttf
                    base = os.path.splitext(os.path.basename(src))[0].replace(' SDF', '')
                    real = self.db.find_by_name(base, guiddb.FONT_EXTS)
            except OSError:
                pass
        if not real:
            warn('font not resolved', src)
            return -1
        rsrc = self.db.path(real)
        os.makedirs(os.path.join(self.data, 'fonts'), exist_ok=True)
        dst_name = 'fonts/' + real + os.path.splitext(rsrc)[1].lower()
        dst = os.path.join(self.data, dst_name)
        if not os.path.exists(dst):
            with open(rsrc, 'rb') as f, open(dst, 'wb') as g:
                g.write(f.read())
        idx = len(self.fonts)
        self.fonts.append({'id': guid, 'file': dst_name})
        self.font_index[guid] = idx
        self.font_index[real] = idx
        return idx

    def anim_for(self, guid):
        if guid in self.anim_index:
            return self.anim_index[guid]
        src = self.db.path(guid)
        if not src or not src.endswith('.anim'):
            return -1
        clip = anims_mod.convert_anim(src)
        if clip is None:
            return -1
        os.makedirs(os.path.join(self.data, 'anims'), exist_ok=True)
        fn = 'anims/' + guid + '.json'
        with open(os.path.join(self.data, fn), 'w') as f:
            json.dump(clip, f)
        idx = len(self.anims)
        self.anims.append({'id': guid, 'file': fn, 'name': clip['name']})
        self.anim_index[guid] = idx
        return idx

    def anims_for_controller(self, guid):
        """AnimatorController -> list of anim indices (all clips found)."""
        if guid in self.controller_cache:
            return self.controller_cache[guid]
        out = []
        path = self.db.path(guid)
        if path and path.endswith('.controller'):
            try:
                with open(path, 'r', errors='replace') as f:
                    txt = f.read()
                for m in re.finditer(r'm_Motion: \{fileID: \d+, guid: ([0-9a-f]{32})', txt):
                    ai = self.anim_for(m.group(1))
                    if ai >= 0 and ai not in out:
                        out.append(ai)
            except OSError:
                pass
        self.controller_cache[guid] = out
        return out

    # ---------------- prefab handling ----------------

    def source_docs_for_prefab(self, guid):
        """Returns list of UDoc for a prefab asset (parsed or synthesized
        from a model file)."""
        path = self.db.path(guid)
        if not path:
            return None
        ext = os.path.splitext(path)[1].lower()
        if ext == '.prefab':
            return uyaml.parse_file(path)
        if ext in guiddb.MODEL_EXTS:
            return self.synth_model_docs(guid)
        warn('unsupported prefab source', path)
        return None

    def synth_model_docs(self, guid):
        """Create pseudo Unity docs for a model prefab: GameObject+Transform
        per node, MeshRenderer/MeshFilter (or SkinnedMeshRenderer) per node
        with meshes, with importer-hash fileIDs so scene references and
        modifications resolve."""
        if self.model_for(guid) < 0:
            return None
        sidecar = self.model_sidecars[guid]
        meta = self.db.meta(guid) or {}
        mi = meta.get('ModelImporter') or {}
        table = {}  # (classID, name) -> explicit fileID from internalIDToNameTable
        for ent in mi.get('internalIDToNameTable') or []:
            first = ent.get('first') or {}
            for cid, fid in first.items():
                table[(int(cid), ent.get('second'))] = fid
        ext_mats = {}
        for ent in mi.get('externalObjects') or []:
            f = ent.get('first') or {}
            if f.get('type') == 'UnityEngine:Material':
                ref = ent.get('second') or {}
                ext_mats[f.get('name')] = ref.get('guid')

        counts = {}

        def fid_for(class_name, class_id, ident):
            if (class_id, ident) in table:
                return table[(class_id, ident)]
            key = (class_name, ident)
            idx = counts.get(key, 0)
            counts[key] = idx + 1
            return imported_file_id(class_name, ident, idx)

        docs = []
        nodes = sidecar['nodes']
        meshes = sidecar['meshes']
        mats = sidecar['materials']
        node_go_ids = {}
        node_tr_ids = {}
        basename = os.path.splitext(os.path.basename(self.db.path(guid)))[0]
        has_bones = any(m['bones'] > 0 for m in meshes)

        for ni, n in enumerate(nodes):
            is_root = n['parent'] < 0
            ident = '//RootNode' if is_root else n['name']
            go_id = fid_for('GameObject', 1, ident)
            tr_id = fid_for('Transform', 4, ident)
            node_go_ids[ni] = go_id
            node_tr_ids[ni] = tr_id

        for ni, n in enumerate(nodes):
            is_root = n['parent'] < 0
            go_id = node_go_ids[ni]
            tr_id = node_tr_ids[ni]
            comp_ids = [tr_id]
            name = basename if is_root else n['name']
            children = [node_tr_ids[ci] for ci, c in enumerate(nodes) if c['parent'] == ni]
            father = 0 if is_root else node_tr_ids[n['parent']]
            tr_body = {
                'm_GameObject': {'fileID': go_id},
                'm_LocalRotation': {'x': n['rot'][0], 'y': n['rot'][1], 'z': n['rot'][2], 'w': n['rot'][3]},
                'm_LocalPosition': {'x': n['pos'][0], 'y': n['pos'][1], 'z': n['pos'][2]},
                'm_LocalScale': {'x': n['scale'][0], 'y': n['scale'][1], 'z': n['scale'][2]},
                'm_Children': [{'fileID': c} for c in children],
                'm_Father': {'fileID': father},
            }
            docs.append(uyaml.UDoc(4, tr_id, False, 'Transform', tr_body))

            if n['meshes']:
                submesh_mats = []
                skinned = any(meshes[mi_]['bones'] > 0 for mi_ in n['meshes'])
                for mi_ in n['meshes']:
                    mat_i = meshes[mi_]['material']
                    mat_name = mats[mat_i]['name'] if 0 <= mat_i < len(mats) else None
                    mguid = ext_mats.get(mat_name)
                    if not mguid and mat_name:
                        mguid = self.db.find_by_name(mat_name, {'.mat'})
                    if not mguid and mat_name and mat_name.startswith('M_'):
                        mguid = self.db.find_by_name(mat_name[2:], {'.mat'})
                    if mguid:
                        submesh_mats.append({'fileID': 2100000, 'guid': mguid, 'type': 2})
                    else:
                        submesh_mats.append({'fileID': 0, 'nut_fbxmat': mat_i, 'nut_model': guid})
                mesh_ident = n['name']
                mesh_fid = fid_for('Mesh', 43, mesh_ident)
                mesh_ref = {'fileID': mesh_fid, 'guid': guid, 'type': 3}
                if skinned:
                    smr_id = fid_for('SkinnedMeshRenderer', 137, ident)
                    comp_ids.append(smr_id)
                    docs.append(uyaml.UDoc(137, smr_id, False, 'SkinnedMeshRenderer', {
                        'm_GameObject': {'fileID': go_id}, 'm_Enabled': 1,
                        'm_CastShadows': 1, 'm_ReceiveShadows': 1,
                        'm_Materials': submesh_mats, 'm_Mesh': mesh_ref,
                    }))
                else:
                    mf_id = fid_for('MeshFilter', 33, ident)
                    mr_id = fid_for('MeshRenderer', 23, ident)
                    comp_ids += [mf_id, mr_id]
                    docs.append(uyaml.UDoc(33, mf_id, False, 'MeshFilter', {
                        'm_GameObject': {'fileID': go_id}, 'm_Mesh': mesh_ref,
                    }))
                    docs.append(uyaml.UDoc(23, mr_id, False, 'MeshRenderer', {
                        'm_GameObject': {'fileID': go_id}, 'm_Enabled': 1,
                        'm_CastShadows': 1, 'm_ReceiveShadows': 1,
                        'm_Materials': submesh_mats,
                    }))

            go_body = {
                'm_Component': [{'component': {'fileID': c}} for c in comp_ids],
                'm_Name': name, 'm_IsActive': 1,
                'm_TagString': 'Untagged',
            }
            docs.append(uyaml.UDoc(1, go_id, False, 'GameObject', go_body))

        # animator hint for the runtime if the model carries clips
        if sidecar.get('anims'):
            root_go = node_go_ids[0]
            for d in docs:
                if d.file_id == root_go:
                    d.body['nut_model_anims'] = guid
        return docs

    def expand_prefabs(self, docs):
        """Merge PrefabInstance expansions into one doc space.

        Returns (space, alias) where alias maps original scene fileIDs of
        stripped docs to the merged doc id of the corresponding
        instantiated object."""
        space = DocSpace()
        alias = {}
        by_id = {}
        for d in docs:
            by_id[d.file_id] = d

        # normal docs first
        for d in docs:
            if d.class_id == 1001 or d.stripped:
                continue
            space.add(d)

        for d in docs:
            if d.class_id != 1001:
                continue
            self._expand_instance(space, alias, docs, d)

        # stripped docs alias into instance expansion results
        for d in docs:
            if not d.stripped:
                continue
            src_fid, src_guid = uyaml.get_ref(d.body.get('m_CorrespondingSourceObject', {}))
            inst_fid, _ = uyaml.get_ref(d.body.get('m_PrefabInstance', {}))
            got = alias.get((inst_fid, src_fid))
            if got is None:
                # importer hash scheme mismatch (older Unity): fall back to
                # the prefab instance root of the matching class
                key = 'rootTR' if d.class_id in TRANSFORM_CLASSES else 'rootGO'
                got = alias.get((inst_fid, key))
                if got is None:
                    warn('unresolved stripped doc', d)
                    continue
            alias[d.file_id] = got
        return space, alias

    def _expand_instance(self, space, alias, outer_docs, inst_doc):
        inst_id = inst_doc.file_id
        mod = inst_doc.body.get('m_Modification', {}) or {}
        src_fid, src_guid = uyaml.get_ref(inst_doc.body.get('m_SourcePrefab', {}))
        pdocs = self.source_docs_for_prefab(src_guid) if src_guid else None
        if not pdocs:
            warn('could not expand prefab instance', inst_id, src_guid)
            return
        pdocs = copy.deepcopy(pdocs)

        # remap ALL prefab-local ids (incl. stripped and nested instances)
        remap = {0: 0}
        for d in pdocs:
            remap[d.file_id] = space.alloc()

        def remap_refs(v):
            if isinstance(v, dict):
                if 'fileID' in v and len(v) <= 3 and 'guid' not in v and 'nut_fbxmat' not in v:
                    fid = v.get('fileID')
                    if isinstance(fid, int) and fid in remap:
                        return {'fileID': remap[fid]}
                    return v
                return {k: remap_refs(x) for k, x in v.items()}
            if isinstance(v, list):
                return [remap_refs(x) for x in v]
            return v

        root_tr_new = None
        nested_instances = []
        stripped_docs = []
        for d in pdocs:
            body = remap_refs(d.body)
            nd = uyaml.UDoc(d.class_id, remap[d.file_id], d.stripped, d.type_name, body)
            if d.class_id == 1001:
                nested_instances.append(nd)
                continue
            if d.stripped:
                stripped_docs.append(nd)
                alias[(inst_id, d.file_id)] = nd.file_id
                continue
            if d.class_id in TRANSFORM_CLASSES:
                f, _ = uyaml.get_ref(body.get('m_Father', {}))
                if f == 0:
                    root_tr_new = nd
            space.add(nd, nd.file_id)
            alias[(inst_id, d.file_id)] = nd.file_id

        # nested prefab instances inside the prefab
        for nd in nested_instances:
            self._expand_instance(space, alias, pdocs, nd)

        # stripped docs: alias to the object inside the nested instance
        for nd in stripped_docs:
            sfid, _ = uyaml.get_ref(nd.body.get('m_CorrespondingSourceObject', {}))
            nifid, _ = uyaml.get_ref(nd.body.get('m_PrefabInstance', {}))
            got = alias.get((nifid, sfid))
            if got is None:
                key = 'rootTR' if nd.class_id in TRANSFORM_CLASSES else 'rootGO'
                got = alias.get((nifid, key))
            if got is None:
                warn('unresolved stripped doc in prefab', nd)
                continue
            alias[nd.file_id] = got
            # nested-instance roots may need the prefab root marker too
            if root_tr_new is None and nd.class_id in TRANSFORM_CLASSES:
                tgt = space.docs.get(got)
                if tgt is not None:
                    f, _ = uyaml.get_ref(tgt.body.get('m_Father', {}))
                    if f == 0:
                        root_tr_new = tgt

        def resolve(fid):
            seen = set()
            while fid in alias and fid not in seen and not isinstance(fid, tuple):
                seen.add(fid)
                fid = alias[fid]
            return fid

        # apply modifications after aliases exist
        for m in mod.get('m_Modifications', []) or []:
            tgt_fid, tgt_guid = uyaml.get_ref(m.get('target', {}))
            local = remap.get(tgt_fid)
            if local is None:
                continue
            doc = space.docs.get(resolve(local))
            if doc is None:
                continue
            path = m.get('propertyPath', '')
            obj_ref = m.get('objectReference')
            if uyaml.is_null_ref(obj_ref):
                obj_ref = None
            else:
                obj_ref = remap_refs(obj_ref)
            apply_property(doc.body, path, m.get('value'), obj_ref)

        # hook root under m_TransformParent
        parent_fid, _ = uyaml.get_ref(mod.get('m_TransformParent', {}))
        if root_tr_new is not None:
            root_tr_new.body['m_Father'] = {'fileID': parent_fid, 'nut_outer': True}
            root_tr_new.body['nut_prefab_instance'] = inst_id
            alias[(inst_id, 'rootTR')] = root_tr_new.file_id
            go_fid, _ = uyaml.get_ref(root_tr_new.body.get('m_GameObject', {}))
            if go_fid:
                alias[(inst_id, 'rootGO')] = go_fid

    # ---------------- scene building ----------------

    def expand_subscenes(self, docs, depth=0):
        """Inline DOTS SubScene references: the referenced scene's objects are
        merged in, parented under the SubScene GameObject."""
        if depth > 3:
            return docs
        out = list(docs)
        counter = 0
        for d in docs:
            if d.class_id != 114:
                continue
            _, guid = uyaml.get_ref(d.body.get('m_Script', {}))
            if guid != SUBSCENE_GUID:
                continue
            _, sguid = uyaml.get_ref(d.body.get('_SceneAsset', {}))
            path = self.db.path(sguid) if sguid else None
            if not path or not path.endswith('.unity'):
                continue
            go_fid, _ = uyaml.get_ref(d.body.get('m_GameObject', {}))
            host_tr = 0
            for t in docs:
                if t.class_id in TRANSFORM_CLASSES:
                    g, _ = uyaml.get_ref(t.body.get('m_GameObject', {}))
                    if g == go_fid:
                        host_tr = t.file_id
                        break
            if not d.body.get('AutoLoadScene', 1):
                # loaded on demand by game code; start hidden
                for t in docs:
                    if t.class_id == 1 and t.file_id == go_fid:
                        t.body['m_IsActive'] = 0
                        break
            log('  subscene:', os.path.basename(path))
            sub = self.expand_subscenes(uyaml.parse_file(path), depth + 1)
            counter += 1
            base = (900000 + counter) * 10**12
            remap = {0: 0}
            nid = base
            for sd in sub:
                nid += 1
                remap[sd.file_id] = nid

            def rr(v):
                if isinstance(v, dict):
                    if 'fileID' in v and len(v) <= 3 and 'guid' not in v and 'nut_fbxmat' not in v:
                        fid = v.get('fileID')
                        if isinstance(fid, int) and fid in remap:
                            return {'fileID': remap[fid]}
                        return v
                    return {k: rr(x) for k, x in v.items()}
                if isinstance(v, list):
                    return [rr(x) for x in v]
                return v

            for sd in sub:
                body = rr(sd.body)
                nd = uyaml.UDoc(sd.class_id, remap[sd.file_id], sd.stripped, sd.type_name, body)
                if nd.class_id in TRANSFORM_CLASSES and not nd.stripped:
                    f, _ = uyaml.get_ref(body.get('m_Father', {}))
                    if f == 0:
                        body['m_Father'] = {'fileID': host_tr}
                out.append(nd)
        return out

    def build_scene(self, scene_path, scene_name):
        log('scene:', scene_name)
        docs = uyaml.parse_file(scene_path)
        docs = self.expand_subscenes(docs)
        space, alias = self.expand_prefabs(docs)

        def resolve_local(fid):
            seen = set()
            while fid in alias and fid not in seen:
                seen.add(fid)
                fid = alias[fid]
            return fid

        docs_by_id = space.docs
        # component lookup: gameobject id -> component docs
        comps_of = {}
        go_docs = {}
        for did, d in docs_by_id.items():
            if d.class_id == 1:
                go_docs[did] = d
                continue
            go_ref = d.body.get('m_GameObject')
            if go_ref is not None:
                gid, _ = uyaml.get_ref(go_ref)
                comps_of.setdefault(resolve_local(gid), []).append(d)

        # scene-level settings
        render_settings = {}
        for d in docs_by_id.values():
            if d.class_id == 104:  # RenderSettings
                render_settings = self._render_settings(d.body)

        # entities
        entities = []
        ent_index_by_go = {}
        transform_of_go = {}
        for did, d in go_docs.items():
            comps = comps_of.get(did, [])
            tr = next((c for c in comps if c.class_id in TRANSFORM_CLASSES), None)
            body = d.body
            e = {
                'name': body.get('m_Name', 'GameObject'),
                'active': bool(body.get('m_IsActive', 1)),
                'tag': body.get('m_TagString', 'Untagged'),
                'layer': body.get('m_Layer', 0),
            }
            if tr is not None:
                p = tr.body.get('m_LocalPosition', {}) or {}
                r = tr.body.get('m_LocalRotation', {}) or {}
                s = tr.body.get('m_LocalScale', {}) or {}
                e['pos'] = [p.get('x', 0), p.get('y', 0), p.get('z', 0)]
                e['rot'] = [r.get('x', 0), r.get('y', 0), r.get('z', 0), r.get('w', 1)]
                e['scale'] = [s.get('x', 1), s.get('y', 1), s.get('z', 1)]
                if tr.class_id == 224:
                    def _v2(k, d=(0, 0)):
                        v = tr.body.get(k, {}) or {}
                        return [v.get('x', d[0]), v.get('y', d[1])]
                    e['rect'] = {
                        'anchorMin': _v2('m_AnchorMin'), 'anchorMax': _v2('m_AnchorMax'),
                        'anchoredPos': _v2('m_AnchoredPosition'),
                        'sizeDelta': _v2('m_SizeDelta'), 'pivot': _v2('m_Pivot', (0.5, 0.5)),
                    }
            else:
                e['pos'] = [0, 0, 0]; e['rot'] = [0, 0, 0, 1]; e['scale'] = [1, 1, 1]
            idx = len(entities)
            entities.append(e)
            ent_index_by_go[did] = idx
            if tr is not None:
                transform_of_go[did] = tr

        # map transform doc id -> gameobject doc id
        go_of_transform = {}
        for did, tr in transform_of_go.items():
            go_of_transform[tr.file_id] = did

        # parents + components
        for did, d in go_docs.items():
            idx = ent_index_by_go[did]
            e = entities[idx]
            tr = transform_of_go.get(did)
            parent = -1
            if tr is not None:
                f, _ = uyaml.get_ref(tr.body.get('m_Father', {}))
                f = resolve_local(f)
                if f in go_of_transform:
                    parent = ent_index_by_go.get(go_of_transform[f], -1)
                elif f != 0:
                    warn('parent transform not found for', e['name'])
            e['parent'] = parent
            for c in comps_of.get(did, []):
                self._convert_component(e, c, docs_by_id, resolve_local,
                                        ent_index_by_go, go_of_transform)

        scene = {
            'name': scene_name,
            'renderSettings': render_settings,
            'entities': entities,
        }
        return scene

    def _render_settings(self, b):
        def col(v, d=(0, 0, 0, 1)):
            if not isinstance(v, dict):
                return list(d)
            return [v.get('r', d[0]), v.get('g', d[1]), v.get('b', d[2]), v.get('a', d[3])]
        rs = {
            'ambientMode': b.get('m_AmbientMode', 0),
            'ambientSky': col(b.get('m_AmbientSkyColor')),
            'ambientEquator': col(b.get('m_AmbientEquatorColor')),
            'ambientGround': col(b.get('m_AmbientGroundColor')),
            'ambientIntensity': b.get('m_AmbientIntensity', 1),
            'fog': bool(b.get('m_Fog', 0)),
            'fogColor': col(b.get('m_FogColor')),
            'fogMode': b.get('m_FogMode', 3),
            'fogDensity': b.get('m_FogDensity', 0.01),
            'fogStart': b.get('m_LinearFogStart', 0),
            'fogEnd': b.get('m_LinearFogEnd', 300),
        }
        fid, guid = uyaml.get_ref(b.get('m_SkyboxMaterial', {}))
        if guid == BUILTIN_DEFAULT_GUID and fid == 10304:
            rs['skybox'] = {'shader': 'skybox'}   # builtin procedural
        elif guid:
            mdoc = self._material_doc(guid, fid)
            if mdoc:
                rs['skybox'] = self._material_desc(mdoc, guid)
        return rs

    # material handling with caching by (guid,fileID)
    _mat_cache = None

    def _material_doc(self, guid, fid=2100000):
        path = self.db.path(guid)
        if not path or not path.endswith('.mat'):
            return None
        docs = uyaml.parse_file(path)
        for d in docs:
            if d.class_id == 21:
                return d
        return None

    def _material_desc(self, doc, guid):
        mat = materials_mod.parse_material(doc, self.db)
        # resolve texture refs to indices
        for key in ('baseMap', 'bumpMap', 'emissionMap'):
            t = mat.get(key)
            if t:
                ti = self.texture_for(t['guid'])
                if ti >= 0:
                    mat[key] = {'tex': ti, 'st': t['st']}
                else:
                    del mat[key]
        mat['id'] = guid
        return mat

    def material_index(self, guid, scene_mats, mat_ids):
        if guid in mat_ids:
            return mat_ids[guid]
        doc = self._material_doc(guid)
        if doc is None:
            return -1
        desc = self._material_desc(doc, guid)
        idx = len(scene_mats)
        scene_mats.append(desc)
        mat_ids[guid] = idx
        return idx

    def _convert_component(self, e, c, docs_by_id, resolve_local,
                           ent_index_by_go, go_of_transform):
        b = c.body
        cid = c.class_id
        scene_mats = self._cur_scene_mats
        mat_ids = self._cur_mat_ids

        def material_list(raw):
            out = []
            for mref in raw or []:
                if isinstance(mref, dict) and 'nut_fbxmat' in mref:
                    guid = mref['nut_model']
                    sc = self.model_sidecars.get(guid, {})
                    m = (sc.get('materials') or [])[mref['nut_fbxmat']]
                    key = f'fbx:{guid}:{mref["nut_fbxmat"]}'
                    if key in mat_ids:
                        out.append(mat_ids[key])
                        continue
                    desc = dict(materials_mod.DEFAULT_MATERIAL)
                    desc['name'] = m.get('name', 'fbx-material')
                    if 'diffuse' in m:
                        desc['baseColor'] = m['diffuse']
                    desc['id'] = key
                    mat_ids[key] = len(scene_mats)
                    out.append(len(scene_mats))
                    scene_mats.append(desc)
                    continue
                fid, guid = uyaml.get_ref(mref)
                if guid == BUILTIN_DEFAULT_GUID or (guid is None and fid != 0):
                    key = 'builtin:default'
                    if key not in mat_ids:
                        d = dict(materials_mod.DEFAULT_MATERIAL); d['id'] = key
                        mat_ids[key] = len(scene_mats)
                        scene_mats.append(d)
                    out.append(mat_ids[key])
                elif guid:
                    mi = self.material_index(guid, scene_mats, mat_ids)
                    out.append(mi)
                else:
                    out.append(-1)
            return out

        def mesh_ref(v):
            fid, guid = uyaml.get_ref(v)
            if fid == 0:
                return None
            if guid == BUILTIN_EXTRA_GUID and fid in BUILTIN_MESHES:
                return {'builtin': BUILTIN_MESHES[fid]}
            if guid:
                mi = self.model_for(guid)
                if mi < 0:
                    return None
                sidecar = self.model_sidecars[guid]
                name = self._mesh_name_for_fileid(guid, sidecar, fid)
                if name is None:
                    warn('mesh fileID not resolved', fid, self.db.path(guid))
                    return None
                idxs = self._nmesh_indices_for_name(sidecar, name)
                return {'model': mi, 'meshName': name, 'meshes': idxs}
            return None

        if cid == 20:  # Camera
            e['camera'] = {
                'fov': b.get('field of view', 60),
                'near': b.get('near clip plane', 0.3),
                'far': b.get('far clip plane', 1000),
                'clearFlags': b.get('m_ClearFlags', 1),
                'bg': [b.get('m_BackGroundColor', {}).get(k, 0) for k in 'rgba'],
                'depth': b.get('m_Depth', 0),
                'ortho': bool(b.get('orthographic', 0)),
                'orthoSize': b.get('orthographic size', 5),
                'enabled': bool(b.get('m_Enabled', 1)),
            }
        elif cid == 108:  # Light
            sh = b.get('m_Shadows', {}) or {}
            e['light'] = {
                'type': b.get('m_Type', 1),
                'color': [b.get('m_Color', {}).get(k, 1) for k in 'rgb'],
                'intensity': b.get('m_Intensity', 1),
                'range': b.get('m_Range', 10),
                'spotAngle': b.get('m_SpotAngle', 30),
                'innerSpotAngle': b.get('m_InnerSpotAngle', 21.8),
                'shadows': sh.get('m_Type', 0),
                'shadowStrength': sh.get('m_Strength', 1),
                'shadowBias': sh.get('m_Bias', 0.05),
                'shadowNormalBias': sh.get('m_NormalBias', 0.4),
                'enabled': bool(b.get('m_Enabled', 1)),
            }
        elif cid == 33:  # MeshFilter
            mr = mesh_ref(b.get('m_Mesh'))
            if mr:
                e.setdefault('renderer', {}).update(mr)
        elif cid == 23:  # MeshRenderer
            r = e.setdefault('renderer', {})
            r['materials'] = material_list(b.get('m_Materials'))
            r['castShadows'] = bool(b.get('m_CastShadows', 1))
            r['enabled'] = bool(b.get('m_Enabled', 1))
        elif cid == 137:  # SkinnedMeshRenderer
            r = e.setdefault('renderer', {})
            mr = mesh_ref(b.get('m_Mesh'))
            if mr:
                r.update(mr)
            r['materials'] = material_list(b.get('m_Materials'))
            r['castShadows'] = bool(b.get('m_CastShadows', 1))
            r['enabled'] = bool(b.get('m_Enabled', 1))
            r['skinned'] = True
        elif cid == 114:  # MonoBehaviour
            fid, guid = uyaml.get_ref(b.get('m_Script', {}))
            cls = self.db.script_class_name(guid) if guid else None
            if cls is None and guid in KNOWN_SCRIPT_GUIDS:
                cls = KNOWN_SCRIPT_GUIDS[guid]
            if cls is None:
                cls = f'guid:{guid}' if guid else 'unknown'
            props = {}
            skip = {'m_ObjectHideFlags', 'm_CorrespondingSourceObject', 'm_PrefabInstance',
                    'm_PrefabAsset', 'm_GameObject', 'm_EditorHideFlags', 'm_Script',
                    'm_Name', 'm_EditorClassIdentifier'}
            for k, v in b.items():
                if k in skip:
                    continue
                props[k] = self._resolve_prop(v, resolve_local, ent_index_by_go,
                                              go_of_transform, docs_by_id)
            e.setdefault('scripts', []).append({'cls': cls, 'props': props})
        elif cid == 111:  # legacy Animation component
            aguid = uyaml.get_ref(b.get('m_Animation', {}))[1]
            clips = []
            if aguid:
                ai = self.anim_for(aguid)
                if ai >= 0:
                    clips.append(ai)
            e.setdefault('scripts', []).append({'cls': 'Animator', 'props': {
                'clips': clips, 'enabled': bool(b.get('m_Enabled', 1)),
                'play': bool(b.get('m_PlayAutomatically', 1)),
            }})
        elif cid == 95:  # Animator
            cguid = uyaml.get_ref(b.get('m_Controller', {}))[1]
            clips = self.anims_for_controller(cguid) if cguid else []
            e.setdefault('scripts', []).append({'cls': 'Animator', 'props': {
                'clips': clips, 'enabled': bool(b.get('m_Enabled', 1)),
            }})
        elif cid in (54, 65, 135, 136, 64):  # physics: Rigidbody + colliders
            names = {54: 'Rigidbody', 65: 'BoxCollider', 135: 'SphereCollider',
                     136: 'CapsuleCollider', 64: 'MeshCollider'}
            props = {}
            for k, v in b.items():
                if k.startswith('m_') and k not in ('m_GameObject', 'm_ObjectHideFlags',
                                                     'm_CorrespondingSourceObject',
                                                     'm_PrefabInstance', 'm_PrefabAsset'):
                    props[k] = self._resolve_prop(v, resolve_local, ent_index_by_go,
                                                  go_of_transform, docs_by_id)
            e.setdefault('scripts', []).append({'cls': names[cid], 'props': props})
        elif cid == 198:  # ParticleSystem
            init = b.get('InitialModule', {}) or {}
            emis = b.get('EmissionModule', {}) or {}
            shape = b.get('ShapeModule', {}) or {}

            def mm(v, default=0.0):
                if not isinstance(v, dict):
                    return [default, default]
                sc = v.get('scalar', default)
                mn = v.get('minScalar', sc)
                if v.get('minMaxState', 0) in (2, 3):
                    return [mn, sc]
                return [sc, sc]
            pc = {
                'duration': b.get('lengthInSec', 5),
                'looping': bool(b.get('looping', 1)),
                'prewarm': bool(b.get('prewarm', 0)),
                'maxParticles': init.get('maxNumParticles', 100),
                'lifetime': mm(init.get('startLifetime'), 5),
                'speed': mm(init.get('startSpeed'), 1),
                'size': mm(init.get('startSize'), 1),
                'rate': mm(emis.get('rateOverTime'), 0)[1],
                'shapeType': shape.get('type', 4),
                'coneAngle': shape.get('angle', 25),
                'radius': (shape.get('radius') or {}).get('value', 0.1) if isinstance(shape.get('radius'), dict) else shape.get('radius', 0.1),
            }
            e.setdefault('particles', {}).update(pc)
        elif cid == 199:  # ParticleSystemRenderer
            pc = e.setdefault('particles', {})
            pc['renderMode'] = b.get('m_RenderMode', 0)
            mr = mesh_ref(b.get('m_Mesh'))
            if mr:
                pc['mesh'] = mr
            pc['materials'] = material_list(b.get('m_Materials'))
        # else: ignored component type

        if 'nut_model_anims' in b if cid == 1 else False:
            pass

    def _resolve_prop(self, v, resolve_local, ent_index_by_go, go_of_transform, docs_by_id):
        """Resolve Unity reference dicts inside script properties into
        entity indices or asset descriptors; recurse into containers."""
        if isinstance(v, dict):
            if 'fileID' in v and (len(v) <= 3):
                fid = v.get('fileID', 0)
                guid = v.get('guid')
                if fid == 0:
                    return None
                if guid:
                    ext = self.db.ext(guid)
                    if ext in guiddb.MODEL_EXTS:
                        # animation clip inside a model?
                        meta = self.db.meta(guid) or {}
                        mi_ = meta.get('ModelImporter') or {}
                        for ent in mi_.get('internalIDToNameTable') or []:
                            first = ent.get('first') or {}
                            for cid_, f_ in first.items():
                                if int(cid_) == 74 and f_ == fid:
                                    midx = self.model_for(guid)
                                    return {'asset': 'modelClip', 'model': midx,
                                            'name': ent.get('second')}
                        return {'asset': 'model', 'guid': guid, 'fileID': fid}
                    if ext in guiddb.TEXTURE_EXTS:
                        ti = self.texture_for(guid)
                        return {'asset': 'texture', 'tex': ti}
                    if ext == '.mat':
                        mi = self.material_index(guid, self._cur_scene_mats, self._cur_mat_ids)
                        return {'asset': 'material', 'mat': mi}
                    if ext in ('.ttf', '.otf', '.asset'):
                        fi = self.font_for(guid)
                        if fi >= 0:
                            return {'asset': 'font', 'font': fi}
                    if ext == '.prefab':
                        return {'asset': 'prefab', 'guid': guid}
                    if ext == '.anim':
                        ai = self.anim_for(guid)
                        return {'asset': 'anim', 'anim': ai}
                    if ext == '.controller':
                        return {'asset': 'controller', 'guid': guid}
                    return {'asset': 'other', 'guid': guid, 'fileID': fid}
                # scene object reference
                lid = resolve_local(fid)
                if lid in ent_index_by_go:
                    return {'entity': ent_index_by_go[lid]}
                if lid in go_of_transform:
                    return {'entity': ent_index_by_go.get(go_of_transform[lid], -1)}
                d = docs_by_id.get(lid)
                if d is not None:
                    gid, _ = uyaml.get_ref(d.body.get('m_GameObject', {}))
                    gid = resolve_local(gid)
                    if gid in ent_index_by_go:
                        return {'entity': ent_index_by_go[gid]}
                return None
            return {k: self._resolve_prop(x, resolve_local, ent_index_by_go,
                                          go_of_transform, docs_by_id) for k, x in v.items()}
        if isinstance(v, list):
            return [self._resolve_prop(x, resolve_local, ent_index_by_go,
                                       go_of_transform, docs_by_id) for x in v]
        return v

    def _mesh_name_for_fileid(self, guid, sidecar, fid):
        meta = self.db.meta(guid) or {}
        mi = meta.get('ModelImporter') or {}
        for ent in mi.get('internalIDToNameTable') or []:
            first = ent.get('first') or {}
            for cid, f in first.items():
                if int(cid) == 43 and f == fid:
                    return ent.get('second')
        # hash-based: mesh identification == node name carrying the mesh
        counts = {}
        for n in sidecar['nodes']:
            if not n['meshes']:
                continue
            name = n['name']
            idx = counts.get(name, 0)
            counts[name] = idx + 1
            if imported_file_id('Mesh', name, idx) == fid:
                return name
        return None

    def _nmesh_indices_for_name(self, sidecar, name):
        for n in sidecar['nodes']:
            if n['name'] == name and n['meshes']:
                return n['meshes']
        return []

    # ---------------- app ----------------

    def build(self, scene_filter=None):
        scenes_dir = os.path.join(self.project, 'Assets')
        scene_files = []
        for root, dirs, files in os.walk(scenes_dir):
            for fn in files:
                if fn.endswith('.unity'):
                    scene_files.append(os.path.join(root, fn))
        scene_files.sort()
        built = []
        os.makedirs(os.path.join(self.data, 'scenes'), exist_ok=True)
        for sf in scene_files:
            name = os.path.splitext(os.path.basename(sf))[0]
            if scene_filter and name not in scene_filter:
                continue
            self._cur_scene_mats = []
            self._cur_mat_ids = {}
            scene = self.build_scene(sf, name)
            scene['materials'] = self._cur_scene_mats
            with open(os.path.join(self.data, 'scenes', name + '.json'), 'w') as f:
                json.dump(scene, f, indent=1)
            built.append(name)
            log(f'  -> {len(scene["entities"])} entities, {len(scene["materials"])} materials')
        app = {
            'project': os.path.basename(self.project.rstrip('/')),
            'scenes': built,
            'textures': self.textures,
            'models': self.models,
            'fonts': self.fonts,
            'anims': self.anims,
        }
        with open(os.path.join(self.data, 'app.json'), 'w') as f:
            json.dump(app, f, indent=1)
        log('done:', self.data)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('project')
    ap.add_argument('-o', '--out', default=None)
    ap.add_argument('--scene', action='append', default=None)
    args = ap.parse_args()
    out = args.out or os.path.join(ROOT, 'out', os.path.basename(os.path.abspath(args.project).rstrip('/')))
    b = Builder(args.project, out)
    b.build(args.scene)


if __name__ == '__main__':
    main()
