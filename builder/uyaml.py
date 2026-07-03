"""Unity YAML parsing.

Unity serializes scenes/prefabs/assets as multi-document YAML where each
document starts with `--- !u!<classID> &<fileID>` (optionally ` stripped`).
We split documents manually, strip the Unity tag, and parse each body with
PyYAML. Returns a list of UDoc.
"""
import re
import yaml

try:
    _Loader = yaml.CSafeLoader
except AttributeError:
    _Loader = yaml.SafeLoader

_DOC_RE = re.compile(r'^--- !u!(\d+) &(-?\d+)( stripped)?\s*$')


class UDoc:
    __slots__ = ('class_id', 'file_id', 'stripped', 'body', 'type_name')

    def __init__(self, class_id, file_id, stripped, type_name, body):
        self.class_id = class_id
        self.file_id = file_id
        self.stripped = stripped
        self.type_name = type_name   # e.g. 'GameObject'
        self.body = body             # dict: the object's fields

    def __repr__(self):
        return f'<UDoc {self.type_name}({self.class_id}) &{self.file_id}{" stripped" if self.stripped else ""}>'


def parse_file(path):
    with open(path, 'r', encoding='utf-8', errors='replace') as f:
        text = f.read()
    return parse_text(text)


def parse_text(text):
    docs = []
    cur_header = None
    cur_lines = []
    for line in text.split('\n'):
        if line.startswith('%'):
            continue
        m = _DOC_RE.match(line)
        if m:
            if cur_header is not None:
                docs.append(_finish(cur_header, cur_lines))
            cur_header = (int(m.group(1)), int(m.group(2)), bool(m.group(3)))
            cur_lines = []
        elif cur_header is not None:
            cur_lines.append(line)
    if cur_header is not None:
        docs.append(_finish(cur_header, cur_lines))
    return [d for d in docs if d is not None]


def _finish(header, lines):
    class_id, file_id, stripped = header
    body_text = '\n'.join(lines)
    try:
        data = yaml.load(body_text, Loader=_Loader)
    except yaml.YAMLError:
        # Unity emits some YAML 1.1-isms PyYAML dislikes; try a light cleanup
        cleaned = re.sub(r'data:  ?\{', 'data: {', body_text)
        try:
            data = yaml.load(cleaned, Loader=_Loader)
        except yaml.YAMLError:
            return None
    if not isinstance(data, dict) or len(data) != 1:
        return None
    type_name, body = next(iter(data.items()))
    if body is None:
        body = {}
    return UDoc(class_id, file_id, stripped, type_name, body)


def get_ref(v):
    """Return (fileID, guid or None) from a Unity reference dict."""
    if not isinstance(v, dict):
        return (0, None)
    return (v.get('fileID', 0), v.get('guid'))


def is_null_ref(v):
    fid, guid = get_ref(v)
    return fid == 0
