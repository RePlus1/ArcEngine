"""Read one explicit capture batch. Logical names may refer to shared images."""
import io
import json
from pathlib import Path
import struct
import zipfile
import zlib

from PIL import Image


def entries(folder):
    manifest = folder/'screenshots.jsonl'
    records = [json.loads(line) for line in manifest.read_bytes().splitlines()]
    if not records or records[0]['status'] != 'started' or records[-1]['status'] != 'complete':
        raise ValueError(f'incomplete capture: {manifest}')
    saved = {}
    for row in records:
        if row['status'] == 'saved':
            for key in ('name', 'path'):
                if Path(row[key]).name != row[key] or ':' in row[key]:
                    raise ValueError(manifest)
            if row['name'] in saved:
                raise ValueError(manifest)
            saved[row['name']] = row
    for row in saved.values():
        source = saved.get(row['path'])
        if not source or not source['stored'] or any(row[k]!=source[k] for k in ('bytes','width','height','crc32','format')):
            raise ValueError(f'invalid alias: {manifest}')
    if len(saved) != records[-1]['count']:
        raise ValueError(manifest)
    return saved


def pictures(folder):
    if (folder/'screenshots.jsonl').exists():
        return [folder/name for name in entries(folder)]
    return sorted([*folder.glob('*.bmp'), *folder.glob('*.png')])


def read(path):
    path = Path(path)
    row = None
    if (path.parent/'screenshots.jsonl').exists():
        rows = entries(path.parent)
        row = rows.get(path.name) or rows[path.with_suffix('.png' if path.suffix == '.bmp' else '.bmp').name]
        data = (path.parent/row['path']).read_bytes()
        if len(data) != row['bytes'] or zlib.crc32(data) != row['crc32']:
            raise ValueError(f'corrupt screenshot: {path}')
    elif path.is_file():
        data = path.read_bytes()
    else:
        for folder in path.parents:
            archive = folder/'UI054-raw-bmp.zip'
            if archive.is_file():
                with zipfile.ZipFile(archive) as z:
                    data = z.read(path.relative_to(folder).as_posix())
                break
        else:
            raise FileNotFoundError(path)
    if data[:2] == b'BM' and struct.unpack_from('<HI', data, 28) == (32, 0):
        offset = struct.unpack_from('<I', data, 10)[0]
        w, h = struct.unpack_from('<ii', data, 18)
        image = Image.frombytes('RGBA', (w, abs(h)), data[offset:], 'raw', 'BGRA', 4*w, 1 if h < 0 else -1)
    else:
        with Image.open(io.BytesIO(data)) as source:
            image = source.convert('RGBA')
    if row and image.size != (row['width'], row['height']):
        raise ValueError(path)
    return image


def bitmap(path):
    """In-memory top-down BGRA for existing offset-based numerical assertions."""
    image = read(path)
    w, h = image.size
    return struct.pack('<2sIIIIiiHHI20x', b'BM', 54+4*w*h, 0, 54, 40, w, -h, 1, 32, 0) + image.tobytes('raw', 'BGRA')
