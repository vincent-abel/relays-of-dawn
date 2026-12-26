#!/usr/bin/env python3
"""Shares the pictures of the .glb models of assets/models, so that the folder can live in the repository.

Blender writes into every .glb a copy of each picture it uses, and most models use the same few: four
fifths of the bytes of the pictures are such copies. This takes the pictures out of the .glb files of a
folder and keeps one of each beside them, in a sub-folder named `_shared` (the game skips folders whose
name starts with `_` when it looks for models); the .glb names it by a relative URI, as glTF allows.
Geometry is copied byte for byte, and so are the JPEG pictures; a PNG is packed tighter only when it
decodes to the very same pixels.

    python3 tools/pack_models.py assets/models          # in place, after a tools/build_*.py run
    python3 tools/pack_models.py FROM TO                # a packed copy of FROM (.glb and .wxprefab)

Running it again on packed files changes nothing. Only .glb is packed: a .gltf export stops it before
anything is written. Needs Pillow for the PNG step only (--no-png skips it).
"""
import argparse
import hashlib
import io
import json
import os
import re
import struct
import sys
from pathlib import Path

SHARED = "_shared"
OUR_NAME = re.compile(r"[0-9a-f]{16}\.(png|jpg)")
GLB_MAGIC, JSON_CHUNK, BIN_CHUNK = 0x46546C67, 0x4E4F534A, 0x004E4942


def read_glb(path):
    data = path.read_bytes()
    magic, version, length = struct.unpack_from("<III", data)
    if magic != GLB_MAGIC or version != 2 or length != len(data):
        raise ValueError(f"{path}: not a glTF 2 binary file")
    doc, binary, at = None, b"", 12
    while at < length:
        size, kind = struct.unpack_from("<II", data, at)
        chunk = data[at + 8 : at + 8 + size]
        if kind == JSON_CHUNK:
            doc = json.loads(chunk)
        elif kind == BIN_CHUNK:
            binary = chunk
        at += 8 + size
    return doc, binary


def write_glb(doc, binary):
    text = json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode()
    text += b" " * (-len(text) % 4)
    binary += b"\0" * (-len(binary) % 4)
    length = 12 + 8 + len(text) + 8 + len(binary)
    return b"".join([struct.pack("<III", GLB_MAGIC, 2, length), struct.pack("<II", len(text), JSON_CHUNK), text,
                     struct.pack("<II", len(binary), BIN_CHUNK), binary])


def tighter_png(data):
    """The same picture in fewer bytes, or the bytes as they came."""
    from PIL import Image

    if data[24] > 8:        # Pillow reads 16 bits a channel as 8
        return data
    before = Image.open(io.BytesIO(data))
    before.load()
    if set(before.info) - {"dpi"}:      # a colour profile, a gamma...: not ours to drop
        return data
    out = io.BytesIO()
    before.save(out, "PNG", optimize=True)
    after = Image.open(io.BytesIO(out.getvalue()))
    same = after.mode == before.mode and after.size == before.size and after.tobytes() == before.tobytes()
    return out.getvalue() if same and out.tell() < len(data) else data


class Pictures:
    """The pictures already seen, by the hash of the bytes they came with."""

    def __init__(self, png):
        self.png, self.seen = png, {}

    def add(self, data):
        key = hashlib.sha256(data).hexdigest()
        if key not in self.seen:
            is_png = data[:8] == b"\x89PNG\r\n\x1a\n"
            if not is_png and data[:3] != b"\xff\xd8\xff":
                raise ValueError("a picture is neither PNG nor JPEG")
            kept = tighter_png(data) if is_png and self.png else data
            name = hashlib.sha256(kept).hexdigest()[:16] + (".png" if is_png else ".jpg")
            self.seen[key] = (name, kept)
        return self.seen[key]


def pack(path, pictures):
    """The packed bytes of a .glb, and its pictures by file name."""
    doc, binary = read_glb(path)
    views, used = doc.get("bufferViews", []), {}
    if len(doc.get("buffers", [])) != 1 or "uri" in doc["buffers"][0]:
        raise ValueError(f"{path}: expected one buffer, inside the file")
    gone = set()
    for image in doc.get("images", []):
        if "bufferView" in image:
            view = views[image["bufferView"]]
            start = view.get("byteOffset", 0)
            data = binary[start : start + view["byteLength"]]
            gone.add(image.pop("bufferView"))
            image.pop("mimeType", None)
        elif image.get("uri", "").startswith(SHARED + "/"):
            data = (path.parent / image["uri"]).read_bytes()
        else:
            raise ValueError(f"{path}: a picture that is neither inside the file nor in {SHARED}/")
        name, kept = pictures.add(data)
        image["uri"] = f"{SHARED}/{name}"
        used[name] = kept
    if gone:
        # The views that remain close up; every index to a view follows.
        moved, kept_views, out = {}, [], bytearray()
        for i, view in enumerate(views):
            if i in gone:
                continue
            start = view.get("byteOffset", 0)
            out += b"\0" * (-len(out) % 4)
            moved[i] = len(kept_views)
            kept_views.append({**view, "byteOffset": len(out)})
            out += binary[start : start + view["byteLength"]]

        def follow(node):
            if isinstance(node, dict):
                for key, value in node.items():
                    if key == "bufferView":
                        node[key] = moved[value]
                    else:
                        follow(value)
            elif isinstance(node, list):
                for value in node:
                    follow(value)

        follow({k: v for k, v in doc.items() if k != "bufferViews"})
        doc["bufferViews"], binary = kept_views, bytes(out)
        doc["buffers"][0]["byteLength"] = len(binary)
    return write_glb(doc, binary), used


def pictures_named(folder):
    """The shared pictures that the .glb files of a folder name."""
    names = set()
    for path in folder.iterdir():
        if path.suffix.lower() == ".glb":
            doc, _ = read_glb(path)
            names |= {image["uri"].rpartition("/")[2] for image in doc.get("images", []) if "uri" in image}
    return names


def write_if_new(path, data):
    if path.is_file() and path.read_bytes() == data:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    aside = path.with_name(path.name + ".tmp")
    aside.write_bytes(data)
    os.replace(aside, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path)
    parser.add_argument("target", type=Path, nargs="?", help="where to write the packed copy (default: in place)")
    parser.add_argument("--no-png", action="store_true", help="leave the PNG pictures as they are")
    args = parser.parse_args()
    target = args.target or args.source
    pictures, shared, before, after = Pictures(not args.no_png), {}, 0, 0
    models, prefabs = [], []
    for folder, folders, files in os.walk(args.source, followlinks=True):
        folders[:] = sorted(f for f in folders if not f.startswith((".", "_")))
        for name in sorted(files):
            path = Path(folder) / name
            to = target / path.relative_to(args.source)
            if name.lower().endswith(".glb"):
                data, used = pack(path, pictures)
                models.append((to, data))
                shared.setdefault(to.parent / SHARED, {}).update(used)
                before += path.stat().st_size
            elif name.lower().endswith(".gltf"):
                raise ValueError(f"{path}: export it as .glb, which is what this packs")
            elif name.endswith(".wxprefab") and args.target:
                prefabs.append((to, path.read_bytes()))
    # The pictures first: a model never names one that is not there.
    for folder, used in shared.items():
        for name, data in used.items():
            write_if_new(folder / name, data)
            after += len(data)
    for to, data in models:
        write_if_new(to, data)
        after += len(data)
    for to, data in prefabs:
        write_if_new(to, data)
    # What no model of the folder names any more, those that were already there included, goes; a file
    # that does not bear one of the names given here is somebody else's.
    for folder in shared:
        if folder.is_dir():
            named = pictures_named(folder.parent)
            for old in folder.iterdir():
                if old.name not in named and OUR_NAME.fullmatch(old.name):
                    old.unlink()
    print(f"{len(models)} models, {sum(map(len, shared.values()))} shared pictures: {before / 1e6:.1f} MB of .glb -> {after / 1e6:.1f} MB in all")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        sys.exit(str(error))
