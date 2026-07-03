"""Unity .mat -> runtime material description."""
import uyaml

# Well-known shader GUIDs (URP package + builtins). Anything unknown falls
# back to 'lit' with whatever base color/map it declares.
SHADER_GUIDS = {
    '933532a4fcc9baf4fa0491de14d08ed7': 'lit',          # Universal Render Pipeline/Lit
    '8d2bb70cbf9db8d4da26e15b26e74248': 'simplelit',    # URP/Simple Lit
    '650dd9526735d5b46b79224bc6e94025': 'unlit',        # URP/Unlit
    '0406db5a14f94604a8c57ccfbc9f3b46': 'skybox',       # Skybox/Procedural
    '4d77bcdbbcf0ce842b72fdfe1a2ea2f9': 'sprite',       # Sprites/Default (builtin ref differs but keep)
    'e79dc48b76e330243b28cf3ade254ff5': 'particle',     # URP/Particles/Unlit
    'b7839a9d26465ff4a8c47a9a8cba0bbf': 'particle',     # URP/Particles/Lit (approx as particle)
}

BUILTIN_SHADER_FILEIDS = {
    46: 'lit',        # Standard
    10752: 'unlit',   # Unlit/Texture
    10753: 'unlit',
    10755: 'unlit',   # Unlit/Color? keep
    10703: 'lit',
    103: 'skybox',    # Skybox/Procedural builtin
}


def parse_material(doc, db, name_hint=None):
    """doc: UDoc of class 21 (Material). Returns runtime material dict with
    texture references kept as guid strings for the texture stage."""
    b = doc.body
    mat = {
        'name': b.get('m_Name', name_hint or 'material'),
        'shader': 'lit',
    }
    fid, guid = uyaml.get_ref(b.get('m_Shader', {}))
    shader_name = None
    if guid and guid in SHADER_GUIDS:
        shader_name = SHADER_GUIDS[guid]
    elif guid is None or guid == '0000000000000000f000000000000000':
        shader_name = BUILTIN_SHADER_FILEIDS.get(fid, 'lit')
    elif guid:
        p = db.path(guid)
        if p:
            low = p.lower()
            if 'skybox' in low:
                shader_name = 'skybox'
            elif 'particle' in low:
                shader_name = 'particle'
            elif 'unlit' in low:
                shader_name = 'unlit'
    mat['shader'] = shader_name or 'lit'

    props = b.get('m_SavedProperties', {}) or {}
    floats = {}
    for entry in props.get('m_Floats', []) or []:
        if isinstance(entry, dict):
            floats.update({k: v for k, v in entry.items() if isinstance(v, (int, float))})
    colors = {}
    for entry in props.get('m_Colors', []) or []:
        if isinstance(entry, dict):
            for k, v in entry.items():
                if isinstance(v, dict):
                    colors[k] = [v.get('r', 1), v.get('g', 1), v.get('b', 1), v.get('a', 1)]
    texs = {}
    for entry in props.get('m_TexEnvs', []) or []:
        if isinstance(entry, dict):
            for k, v in entry.items():
                if not isinstance(v, dict):
                    continue
                tfid, tguid = uyaml.get_ref(v.get('m_Texture', {}))
                if tguid:
                    sc = v.get('m_Scale', {}) or {}
                    off = v.get('m_Offset', {}) or {}
                    texs[k] = {'guid': tguid, 'fileID': tfid,
                               'st': [sc.get('x', 1), sc.get('y', 1), off.get('x', 0), off.get('y', 0)]}

    def color(*names, default=None):
        for n in names:
            if n in colors:
                return colors[n]
        return default

    def flt(*names, default=None):
        for n in names:
            if n in floats:
                return floats[n]
        return default

    def tex(*names):
        for n in names:
            if n in texs:
                return texs[n]
        return None

    mat['baseColor'] = color('_BaseColor', '_Color', default=[1, 1, 1, 1])
    bm = tex('_BaseMap', '_MainTex')
    if bm:
        mat['baseMap'] = bm
    nm = tex('_BumpMap', '_NormalMap')
    if nm:
        mat['bumpMap'] = nm
        mat['bumpScale'] = flt('_BumpScale', default=1.0)
    em_color = color('_EmissionColor', default=[0, 0, 0, 1])
    keywords = b.get('m_ShaderKeywords') or ''
    if isinstance(keywords, list):
        keywords = ' '.join(str(k) for k in keywords)
    if '_EMISSION' in keywords and any(c > 0 for c in em_color[:3]):
        mat['emission'] = em_color[:3]
        et = tex('_EmissionMap')
        if et:
            mat['emissionMap'] = et
    mat['metallic'] = flt('_Metallic', default=0.0)
    mat['smoothness'] = flt('_Smoothness', '_Glossiness', default=0.5)
    mat['surface'] = int(flt('_Surface', default=0))  # 0 opaque 1 transparent
    mat['blend'] = int(flt('_Blend', default=0))      # 0 alpha 1 premul 2 add 3 mult
    mat['alphaClip'] = int(flt('_AlphaClip', default=0))
    mat['cutoff'] = flt('_Cutoff', default=0.5)
    mat['cull'] = int(flt('_Cull', default=2))        # 0 off 1 front 2 back
    queue = b.get('m_CustomRenderQueue', -1)
    if isinstance(queue, int) and queue > 0:
        mat['queue'] = queue
    elif mat['surface'] == 1:
        mat['queue'] = 3000
    else:
        mat['queue'] = 2450 if mat['alphaClip'] else 2000
    # skybox procedural params
    if mat['shader'] == 'skybox':
        mat['skyTint'] = color('_SkyTint', default=[0.5, 0.5, 0.5, 1])
        mat['groundColor'] = color('_GroundColor', default=[0.369, 0.349, 0.341, 1])
        mat['exposure'] = flt('_Exposure', default=1.3)
        mat['atmosphereThickness'] = flt('_AtmosphereThickness', default=1.0)
        mat['sunSize'] = flt('_SunSize', default=0.04)
    return mat


DEFAULT_MATERIAL = {
    'name': 'Default-Material', 'shader': 'lit', 'baseColor': [0.8, 0.8, 0.8, 1],
    'metallic': 0.0, 'smoothness': 0.5, 'surface': 0, 'blend': 0, 'alphaClip': 0,
    'cutoff': 0.5, 'cull': 2, 'queue': 2000,
}
