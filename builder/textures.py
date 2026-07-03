"""Texture conversion: any Unity-supported source image -> PNG (or .hdr for
HDR sources) in the bundle, plus sampler/usage settings from the .meta."""
import os

from PIL import Image


def convert(src_path, dst_dir, guid, meta):
    """Returns texture descriptor dict (file written into dst_dir)."""
    os.makedirs(dst_dir, exist_ok=True)
    ext = os.path.splitext(src_path)[1].lower()
    settings = (meta or {}).get('TextureImporter', {}) or {}
    tex_type = settings.get('textureType', 0)     # 1 = normal map, 8 = sprite
    srgb = bool(settings.get('sRGBTexture', 1)) and tex_type != 1
    wrap = settings.get('wrapU', settings.get('wrapMode', 0)) or 0  # 0 repeat 1 clamp
    filt = settings.get('filterMode', 1)          # 0 point else linear
    alpha_transparency = bool(settings.get('alphaIsTransparency', 0))

    desc = {
        'id': guid,
        'srgb': srgb,
        'normal': tex_type == 1,
        'wrap': 'clamp' if wrap == 1 else 'repeat',
        'filter': 'point' if filt == 0 else 'linear',
        'alpha': alpha_transparency,
    }

    if ext in ('.exr', '.hdr'):
        # keep HDR data: convert via imageio if available, else ffmpeg
        dst = os.path.join(dst_dir, guid + '.hdr')
        if not os.path.exists(dst):
            import subprocess
            subprocess.run(['ffmpeg', '-y', '-loglevel', 'error', '-i', src_path, dst], check=True)
        desc['file'] = 'textures/' + guid + '.hdr'
        desc['hdr'] = True
        return desc

    dst = os.path.join(dst_dir, guid + '.png')
    if not os.path.exists(dst) or os.path.getmtime(dst) < os.path.getmtime(src_path):
        img = Image.open(src_path)
        if img.mode not in ('RGB', 'RGBA', 'L', 'LA'):
            img = img.convert('RGBA')
        img.save(dst)
    desc['file'] = 'textures/' + guid + '.png'
    return desc
