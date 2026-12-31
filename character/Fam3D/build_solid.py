"""Build PukeVR 0.8.4 / Fam3D from the two editable models and the local Steam assets."""

import argparse
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import tempfile

work = Path("Fam3D/work")
models = Path("梵醺儿模型文件")
tag = "PukeVR_Fam_084_P"
out = Path("../fam")


def prepare(blender):
    work.mkdir(parents=True, exist_ok=True)
    from build import p, retoc

    for path in (retoc, models / "denmone.blend"):
        if not path.is_file():
            raise SystemExit(f"Missing required file: {path}")
    if not list(models.glob("*a0a75d4f08bf9f6c8d94e79638535c12.zip")):
        raise SystemExit("Missing the original PMX ZIP in 梵醺儿模型文件.")

    metadata = work / "format/chunks/000000000000000000000005"
    if not metadata.is_file():
        subprocess.run([retoc, "unpack-raw", p.with_name("global.utoc"),
                        work / "format"], check=True)

    blender_log = work / "blender-extract.log"
    print(f"Extracting the Blender model. Log: {blender_log}")
    with blender_log.open("wb") as log:
        subprocess.run([blender, "--background", "--factory-startup", "--disable-autoexec",
                        models / "denmone.blend", "--python-exit-code", "1",
                        "--python", Path("Fam3D/extract4.py")],
                       check=True, stdout=log, stderr=subprocess.STDOUT)

    import pose2
    import shade_pmx
    import shade_blender

    pose2.atlas()
    shade_pmx.paint()
    shade_blender.paint()


def empty_pak():
    # Unencrypted UE v11 companion for an IoStore-only container.
    from struct import pack
    index = pack("<I10sIQ", 10, b"../../../", 0, 0)
    for offset, count in [(114, 8), (122, 4)]:
        index += pack("<IQQ20s", 1, offset, count, hashlib.sha1(bytes(count)).digest())
    index += bytes(8)
    assert len(index) == 114
    footer = bytes(17) + pack("<IIQQ20s", 0x5A6F12E1, 11, 0, 114, hashlib.sha1(index).digest()) + bytes(160)
    return index + bytes(12) + footer


def build():
    from blueprint import H, blueprint, filepath, header2, level2, package
    from build import TOCHASH, bc, deps, get, nmap, update_texture, retoc
    from parts import arm_keys, parts, path_for
    from parts4 import cook, ink
    from soft_model import atlas_soft, cook_soft

    originals = get([527, 5470, 5644, 2214])
    graph = blueprint(cap=True, soft=True, side_look=True, solid=True)
    assets = {156: graph, 5470: level2(originals[5470])}
    meshes = parts + arm_keys
    for key in meshes:
        mesh = cook(key) if key.startswith(("Leg", "Tail")) else cook_soft(key)
        assert nmap(mesh)[7] == path_for(key) and deps(mesh) == [ink]
        assets[key] = mesh

    image = atlas_soft()
    surface = bc.RGBASurface(image.tobytes(), *image.size)
    blocks = bc.compress_blocks_bc7(surface, bc.BC7EncSettings.from_profile("alpha_fast"))
    for texture in (5644, 2214):
        assets[texture] = update_texture(originals[texture], blocks)

    ids = sorted(assets, key=lambda key: int.from_bytes(package(key), "little"))
    with tempfile.TemporaryDirectory(dir=work) as directory:
        build_dir = Path(directory)
        chunks = build_dir / "raw" / "chunks"
        chunks.mkdir(parents=True)
        paths = {}
        for key in ids:
            name = package(key).hex() + "00000001"
            paths[name] = "../../../" + filepath(key)
            (chunks / name).write_bytes(assets[key])
        header = header2(ids, originals[527], tag, meshes, graph, ink)
        (chunks / (H(tag).hex() + "00000006")).write_bytes(header)
        assert len(paths) == len(meshes) + 4 and len(list(chunks.iterdir())) == len(paths) + 1
        manifest = dict(chunk_paths=paths, version="ReplaceIoChunkHashWithIoHash",
                        mount_point="../../../")
        (chunks.parent / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

        container = build_dir / (tag + ".utoc")
        subprocess.run([retoc, "pack-raw", chunks.parent, container], check=True)
        subprocess.run([retoc, "verify", container], check=True)
        readback = build_dir / "readback"
        subprocess.run([retoc, "unpack-raw", container, readback], check=True)
        for entry in chunks.iterdir():
            assert (readback / "chunks" / entry.name).read_bytes() == entry.read_bytes(), entry.name

        out.mkdir(exist_ok=True)
        # A mesh-only rebuild must never replace a published movie pack with a stub.
        companion = out / (tag + ".pak")
        manifest_path = out / "manifest.json"
        manifest = dict(files={}, game_utoc_sha256=TOCHASH)
        if companion.exists():
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            if (manifest["game_utoc_sha256"] != TOCHASH or
                    manifest["files"][companion.name] != hashlib.sha256(companion.read_bytes()).hexdigest()):
                raise ValueError("Movie companion differs from its manifest")
        else:
            companion.write_bytes(empty_pak())
            manifest["files"][companion.name] = hashlib.sha256(companion.read_bytes()).hexdigest()
        for extension in (".ucas", ".utoc"):
            name = tag + extension
            shutil.copyfile(build_dir / name, out / name)
            manifest["files"][name] = hashlib.sha256((out / name).read_bytes()).hexdigest()
        manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Verified {len(paths)+1} chunks. Built {out / tag}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blender", default="blender", help="path to Blender 5.3 executable")
    parser.add_argument("--reuse-atlas", action="store_true", help="Reuse a previous local extraction")
    parser.add_argument("--extract-only", action="store_true")
    args = parser.parse_args()
    if not args.reuse_atlas:
        prepare(args.blender)
    if args.extract_only:
        return
    build()


if __name__ == "__main__":
    main()
