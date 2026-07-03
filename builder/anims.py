"""Unity .anim (AnimationClip YAML) -> baked runtime clip JSON.

Curves are evaluated with cubic hermite interpolation between keyframes and
baked at 30 Hz, so the runtime only needs linear interpolation.
"""
import math

import uyaml

BAKE_HZ = 30.0


def _hermite(t, t0, v0, out0, t1, v1, in1):
    dt = t1 - t0
    if dt <= 0:
        return v1
    u = (t - t0) / dt
    if out0 is None or in1 is None or abs(out0) > 1e18 or abs(in1) > 1e18:
        return v0 + (v1 - v0) * u  # stepped/infinite slopes -> linear-ish
    u2, u3 = u * u, u * u * u
    h00 = 2 * u3 - 3 * u2 + 1
    h10 = u3 - 2 * u2 + u
    h01 = -2 * u3 + 3 * u2
    h11 = u3 - u2
    return h00 * v0 + h10 * out0 * dt + h01 * v1 + h11 * in1 * dt


def _eval_curve(keys, t, comps):
    """keys: list of {time, value{...}, inSlope{...}, outSlope{...}}"""
    if not keys:
        return None
    if t <= keys[0]['time']:
        return [_get(keys[0]['value'], c) for c in comps]
    if t >= keys[-1]['time']:
        return [_get(keys[-1]['value'], c) for c in comps]
    for i in range(len(keys) - 1):
        k0, k1 = keys[i], keys[i + 1]
        if k0['time'] <= t <= k1['time']:
            out = []
            for c in comps:
                out.append(_hermite(t, k0['time'], _get(k0['value'], c),
                                    _get(k0.get('outSlope'), c),
                                    k1['time'], _get(k1['value'], c),
                                    _get(k1.get('inSlope'), c)))
            return out
    return [_get(keys[-1]['value'], c) for c in comps]


def _get(v, c):
    if v is None:
        return None
    if isinstance(v, dict):
        return v.get(c, 0)
    return v


def _euler_to_quat(x, y, z):
    """Unity euler (degrees, ZXY application order): q = qy*qx*qz."""
    d = math.pi / 180.0
    cx, sx = math.cos(x * d / 2), math.sin(x * d / 2)
    cy, sy = math.cos(y * d / 2), math.sin(y * d / 2)
    cz, sz = math.cos(z * d / 2), math.sin(z * d / 2)
    # qx, qy, qz as axis-angle quats
    qx = (sx, 0, 0, cx)
    qy = (0, sy, 0, cy)
    qz = (0, 0, sz, cz)

    def mul(a, b):
        ax, ay, az, aw = a
        bx, by, bz, bw = b
        return (aw * bx + ax * bw + ay * bz - az * by,
                aw * by - ax * bz + ay * bw + az * bx,
                aw * bz + ax * by - ay * bx + az * bw,
                aw * bw - ax * bx - ay * by - az * bz)
    return mul(qy, mul(qx, qz))


def convert_anim(path):
    """Returns runtime clip dict for a .anim file."""
    docs = uyaml.parse_file(path)
    clip_doc = next((d for d in docs if d.class_id == 74), None)
    if clip_doc is None:
        return None
    b = clip_doc.body
    settings = b.get('m_AnimationClipSettings', {}) or {}
    duration = settings.get('m_StopTime', 0) or 0
    loop = bool(settings.get('m_LoopTime', 0))

    channels = {}

    def chan(p):
        return channels.setdefault(p, {'path': p, 'pos': [], 'rot': [], 'scl': []})

    def keys_of(curve_entry):
        c = (curve_entry.get('curve') or {})
        return c.get('m_Curve') or []

    max_t = duration
    all_curves = []
    for entry in b.get('m_PositionCurves') or []:
        all_curves.append(('pos', entry.get('path') or '', keys_of(entry)))
    for entry in b.get('m_RotationCurves') or []:
        all_curves.append(('rot', entry.get('path') or '', keys_of(entry)))
    for entry in b.get('m_EulerCurves') or []:
        all_curves.append(('euler', entry.get('path') or '', keys_of(entry)))
    for entry in b.get('m_ScaleCurves') or []:
        all_curves.append(('scl', entry.get('path') or '', keys_of(entry)))
    for kind, p, keys in all_curves:
        for k in keys:
            max_t = max(max_t, k.get('time', 0))
    if max_t <= 0:
        max_t = 1.0
    duration = max_t

    n = max(2, int(duration * BAKE_HZ) + 1)
    for kind, p, keys in all_curves:
        if not keys:
            continue
        ch = chan(p)
        for i in range(n):
            t = min(duration, i / BAKE_HZ)
            if kind == 'pos':
                v = _eval_curve(keys, t, 'xyz')
                ch['pos'].append([round(t, 5)] + [round(x, 6) for x in v])
            elif kind == 'rot':
                v = _eval_curve(keys, t, 'xyzw')
                l = math.sqrt(sum(x * x for x in v)) or 1.0
                ch['rot'].append([round(t, 5)] + [round(x / l, 6) for x in v])
            elif kind == 'euler':
                e = _eval_curve(keys, t, 'xyz')
                q = _euler_to_quat(*e)
                ch['rot'].append([round(t, 5)] + [round(x, 6) for x in q])
            elif kind == 'scl':
                v = _eval_curve(keys, t, 'xyz')
                ch['scl'].append([round(t, 5)] + [round(x, 6) for x in v])

    return {
        'name': b.get('m_Name', 'clip'),
        'duration': duration,
        'loop': loop,
        'channels': [c for c in channels.values() if c['pos'] or c['rot'] or c['scl']],
    }
