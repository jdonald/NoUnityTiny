"""GUID database: scans a Unity project's Assets/ for .meta files and maps
GUID -> asset path, plus lazily-parsed importer settings."""
import os
import re
import functools
import yaml

try:
    _Loader = yaml.CSafeLoader
except AttributeError:
    _Loader = yaml.SafeLoader

_GUID_RE = re.compile(r'^guid: ([0-9a-f]{32})\s*$', re.M)

MODEL_EXTS = {'.fbx', '.obj', '.dae', '.blend', '.3ds'}
TEXTURE_EXTS = {'.png', '.jpg', '.jpeg', '.tga', '.psd', '.tif', '.tiff', '.bmp', '.exr', '.hdr'}
FONT_EXTS = {'.ttf', '.otf'}


class GuidDB:
    def __init__(self, project_dir):
        self.project_dir = project_dir
        self.guid_to_path = {}
        self.path_to_guid = {}
        assets = os.path.join(project_dir, 'Assets')
        for root, dirs, files in os.walk(assets):
            dirs[:] = [d for d in dirs if not d.startswith('.')]
            for fn in files:
                if not fn.endswith('.meta'):
                    continue
                meta_path = os.path.join(root, fn)
                asset_path = meta_path[:-5]
                try:
                    with open(meta_path, 'r', encoding='utf-8', errors='replace') as f:
                        head = f.read(4096)
                except OSError:
                    continue
                m = _GUID_RE.search(head)
                if not m:
                    continue
                guid = m.group(1)
                self.guid_to_path[guid] = asset_path
                self.path_to_guid[asset_path] = guid

    def path(self, guid):
        return self.guid_to_path.get(guid)

    def ext(self, guid):
        p = self.guid_to_path.get(guid)
        return os.path.splitext(p)[1].lower() if p else None

    @functools.lru_cache(maxsize=512)
    def meta(self, guid):
        """Full parsed .meta YAML for a guid (or None)."""
        p = self.guid_to_path.get(guid)
        if not p:
            return None
        try:
            with open(p + '.meta', 'r', encoding='utf-8', errors='replace') as f:
                return yaml.load(f.read(), Loader=_Loader)
        except (OSError, yaml.YAMLError):
            return None

    def script_class_name(self, guid):
        """Unity convention: MonoBehaviour class name == .cs file name."""
        p = self.guid_to_path.get(guid)
        if p and p.endswith('.cs'):
            return os.path.splitext(os.path.basename(p))[0]
        return None

    def find_by_name(self, name, exts):
        """Search assets by basename (used for material name search)."""
        for path, guid in self.path_to_guid.items():
            base, ext = os.path.splitext(os.path.basename(path))
            if base == name and ext.lower() in exts:
                return guid
        return None
