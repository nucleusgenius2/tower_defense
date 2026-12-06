"""Import Kronex and its original wreck from TechFront, including the 30 Hz BOS walk."""

import argparse
import hashlib
import json
import math
import os
import re
import runpy
import shutil
import struct
import subprocess
from contextlib import contextmanager
from pathlib import Path
from uuid import uuid4

from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "Content/Art/TechFront"
SOURCE = Path("F:/game3/games/techfront.sdd")
COMMAND = re.compile(
    r"^\s*(turn|move) (\w+) to ([xyz])-axis (-?\d+|\(0 - -?\d+\)) "
    r"speed \((\d+) \* speedFixed \+ \((\d+) \* speedFixed\) / 10000\);$",
    re.MULTILINE,
)


def unreal(xyz):
    x, y, z = xyz
    return z, x, y


def read_model(path):
    blob = path.read_bytes()
    assert blob[:11] == b"Spring unit"
    pieces = []

    def uint(offset):
        return struct.unpack_from("<I", blob, offset)[0]

    def name(offset):
        return blob[offset:blob.index(b"\0", offset)].decode()

    def visit(offset, parent=-1):
        label = name(uint(offset))
        children, child_offset, vertices, vertex_offset, _, primitive, count, indices = (
            struct.unpack_from("<8I", blob, offset + 4)
        )
        if not count and not children:
            return  # Empty emitters have no animated descendants.
        pivot = unreal(struct.unpack_from("<3f", blob, offset + 40))
        mesh = bytearray()
        material = 0
        foot = (0., 0., 0.)
        if count:
            assert primitive == 0 and count % 3 == 0
            mesh.extend(struct.pack("<3I", vertices, count, 1))
            points = []
            for i in range(vertices):
                x, y, z, nx, ny, nz, u, v = struct.unpack_from("<8f", blob, vertex_offset + 32 * i)
                points.append(unreal((x, y, z)))
                mesh.extend(struct.pack("<8f", *points[-1], *unreal((nx, ny, nz)), u, 1 - v))
            faces = struct.unpack_from(f"<{count}I", blob, indices)
            assert max(faces) < vertices
            for i in range(0, count, 3):
                mesh.extend(struct.pack("<3I", *faces[i:i + 3][::-1]))
            if label.endswith("Leg4"):
                material = 2
                bottom = min(point[2] for point in points)
                sole = {point for point in points if point[2] < bottom + .25}
                foot = tuple(sum(point[axis] for point in sole) / len(sole) for axis in range(3))
            elif label.endswith(("Leg1", "Leg2")) or label == "TurretMGun":
                material = 1
        index = len(pieces)
        pieces.append((label, parent, pivot, material, foot, mesh))
        for i in range(children):
            visit(uint(child_offset + i * 4), index)

    visit(uint(36))
    # The raised rear deck plate is a separate shell in the source Body.
    assert pieces[2][0] == "Body" and len(pieces) == 29
    label, parent, pivot, finish, foot, source = pieces[2]
    count, indices, _ = struct.unpack_from("<3I", source)
    vertices = list(struct.iter_unpack("<8f", source[12:12 + count * 32]))
    table = struct.unpack_from(f"<{indices}I", source, 12 + count * 32)
    triangles = list(zip(table[::3], table[1::3], table[2::3]))
    connected = runpy.run_path(str(Path(__file__).with_name("Import-TechFrontCombat.py")))["connected_triangles"]
    shells = [shell for shell in connected(vertices, triangles)
              if len(shell) == 78 and min(vertices[i][2] for tri in shell for i in tri) > 20]
    assert len(shells) == 1
    plate = shells[0]
    selected = {i for face in plate for i in face}
    center = tuple((min(vertices[i][a] for i in selected) + max(vertices[i][a] for i in selected)) / 2
                   for a in range(3))

    def pack(faces, origin):
        used = sorted({i for face in faces for i in face})
        remap = {i: j for j, i in enumerate(used)}
        return (struct.pack("<3I", len(used), len(faces) * 3, 1)
                + b"".join(struct.pack("<8f", *(vertices[i][a] - origin[a] for a in range(3)),
                                       *vertices[i][3:]) for i in used)
                + b"".join(struct.pack("<3I", *(remap[i] for i in face)) for face in faces))

    detached = set(plate)
    pieces[2] = (label, parent, pivot, finish, foot,
                 pack([face for face in triangles if face not in detached], (0, 0, 0)))
    pieces.append(("BodyDeckPlate", 2, center, 0, (0, 0, 0), pack(plate, center)))
    return pieces, name(uint(44)), name(uint(48))


def rotation(x, y, z):
    # Recoil's piece rotation is Z * X * Y. In UE those axes are X, Y and Z.
    sx, sy, sz = (math.sin(angle / 2) for angle in (x, y, z))
    cx, cy, cz = (math.cos(angle / 2) for angle in (x, y, z))
    return (cx * cy * sz - cz * sx * sy, cz * cy * sx + cx * sz * sy,
            cx * cz * sy - cy * sx * sz, cx * cz * cy + sx * sz * sy)


def bake_walk(script, labels):
    walk = script.split("\nWalk()\n", 1)[1].split("\nStopWalking()\n", 1)[0]
    starting, cycle = walk.split("while (1) {", 1)
    sample_rate = 30
    # Default COB walk speed is 5000 fixed-point units. Each section lasts two game frames.
    def read_steps(source):
        steps = []
        for step in re.split(r"sleep \(ngTemp\d+ - 1\);", source)[:-1]:
            commands = []
            for operation, piece, axis, value, whole, fractional in COMMAND.findall(step):
                destination = int(value[5:-1]) * -1 if value.startswith("(") else int(value)
                axis = "xyz".index(axis)
                turn = operation == "turn"
                if (turn and axis == 2) or (not turn and axis == 0):
                    destination = -destination
                unit = math.tau / 65536 if turn else 1 / 65536
                speed = (int(whole) * 5000 + int(fractional) * 5000 // 10000) * unit
                commands.append((labels.index(piece) * 6 + axis + 3 * turn, destination * unit, speed))
            assert len(commands) == len(re.findall(r"^\s*(?:turn|move) ", step, re.MULTILINE))
            assert commands
            steps.append(commands)
        return steps

    state = [0.] * (len(labels) * 6)
    active = {}
    frames = []

    def sample():
        frames.append(b"".join(
            struct.pack("<7f", *unreal(state[i:i + 3]), *rotation(*state[i + 3:i + 6]))
            for i in range(0, len(state), 6)
        ))

    def advance(steps):
        for commands in steps:
            for axis, target, speed in commands:
                active[axis] = target, speed
            for _ in range(2):
                sample()
                for axis, (target, speed) in active.items():
                    delta = target - state[axis]
                    state[axis] += math.copysign(min(abs(delta), speed / sample_rate), delta)

    intro = read_steps(starting)
    loop = read_steps(cycle)
    assert len(intro) == 1 and len(loop) == 15
    advance(intro)
    # Some axes keep their previous orders across the wrap. Bake the transient as well.
    for _ in range(8):
        loop_start = len(frames)
        prior = state[:]
        advance(loop)
        if max(abs(a - b) for a, b in zip(prior, state)) < 1e-6:
            break
    else:
        raise ValueError("Kronex walk cycle did not converge")
    return frames, loop_start, sample_rate


@contextmanager
def staging_directory():
    temp_root = Path(os.environ.get("TEMP", ""))
    if not temp_root.is_absolute() or temp_root.drive.upper() != "F:" or not temp_root.is_dir():
        raise ValueError("Set TEMP to an existing working directory on F:")
    temp_root = temp_root.resolve(strict=True)
    if temp_root.drive.upper() != "F:":
        raise ValueError("TEMP must resolve to drive F:")
    staging = temp_root / f"KronexImport-{uuid4().hex}"
    # Inherit the task directory's permissions for the Windows baker subprocess.
    staging.mkdir()
    try:
        yield staging
    finally:
        shutil.rmtree(staging)


def bake_wreck(source, staging, record):
    feature = source / 'Features/dead/Virex/KronexDead.lua'
    model = source / 'Objects3d/dead/Virex/experimental/dead_Kronex.s3o'
    blob = model.read_bytes()
    if hashlib.sha256(blob).hexdigest() != '3129b41e7c21a37d0ea67e66a57da11a9f4842c9cc43f237ea77540a1840effb':
        raise ValueError('Kronex wreck geometry changed; verify the original leg ranges and deck shell')
    piece = struct.unpack_from('<I', blob, 36)[0]
    _, children, _, vertex_count, vertex_offset, _, primitive, index_count, index_offset = (
        struct.unpack_from('<9I', blob, piece)
    )
    assert children == 0 and primitive == 0
    points = list(struct.iter_unpack('<8f', blob[vertex_offset:vertex_offset + vertex_count * 32]))
    ground = min(point[1] for point in points)
    vertices = [(z, x, y - ground, nz, nx, ny, u, 1 - v) for x, y, z, nx, ny, nz, u, v in points]
    faces = [(c, b, a) for a, b, c in struct.iter_unpack('<3I', blob[index_offset:index_offset + index_count * 4])]

    # The original is a single mesh. Its face order still keeps each leg together.
    left_rear = set(faces[4082:8878])
    right_front = set(faces[27062:33756])
    connected = runpy.run_path(str(Path(__file__).with_name('Import-TechFrontCombat.py')))['connected_triangles']
    shell = next(part for part in connected(vertices, faces[:1876]) if faces[992] in part)
    assert len(shell) == 78 and not left_rear.intersection(shell) and not right_front.intersection(shell)
    deck_plate = set(shell)
    detached = left_rear | deck_plate | right_front
    parts = [
        ('Body and remaining legs', [face for face in faces if face not in detached]),
        ('Left rear leg', faces[4082:8878]),
        ('Rear deck plate', shell),
        ('Right front leg', faces[27062:33756]),
    ]
    assert sum(len(part) for _, part in parts) == len(faces)
    target = OUTPUT / 'KronexWreck.bin'
    with (staging / target.name).open('wb') as out:
        out.write(struct.pack('<4sI', b'KWR1', len(parts)))
        for _, part in parts:
            used = sorted({index for face in part for index in face})
            remap = {index: i for i, index in enumerate(used)}
            out.write(struct.pack('<I3I', 12 + 32 * len(used) + 12 * len(part), len(used), 3 * len(part), 1))
            out.write(b''.join(struct.pack('<8f', *vertices[index]) for index in used))
            out.write(b''.join(struct.pack('<3I', *(remap[index] for index in face)) for face in part))
    record(model, target, pieces=[dict(name=name, triangles=len(part)) for name, part in parts])
    record(feature, target, feature='kronex_dead')

    start = struct.unpack_from('<I', blob, 44)[0]
    texture = source / 'UnitTextures' / blob[start:blob.index(b'\0', start)].decode().replace('\\', '/')
    color = OUTPUT / 'KronexWreckColor.png'
    with Image.open(texture) as image:
        assert max(image.size) <= 2048
        image.convert('RGBA').save(staging / color.name)
        record(texture, color, size=image.size, srgb=False)
    return [target, color]


def finish_import(source, staging, outputs, records):
    manifest = OUTPUT / 'KronexSources.json'
    (staging / manifest.name).write_text(
        json.dumps(dict(source_root=source.as_posix(), files=records), indent=2) + '\n', encoding='utf-8'
    )
    for dest in [*outputs, manifest]:
        (staging / dest.name).replace(dest)


def main(source, wreck_only=False):
    source = source.resolve(strict=True)
    assert ROOT.drive.upper() == source.drive.upper() == "F:"
    records = []

    def record(src, dest, **metadata):
        records.append(dict(source=src.relative_to(source).as_posix(),
                            output=dest.relative_to(ROOT).as_posix(),
                            sha256=hashlib.sha256(src.read_bytes()).hexdigest(), **metadata))

    with staging_directory() as staging:
        if wreck_only:
            manifest = json.loads((OUTPUT / 'KronexSources.json').read_text(encoding='utf-8'))
            records.extend(item for item in manifest['files'] if not Path(item['output']).name.startswith('KronexWreck'))
            finish_import(Path(manifest['source_root']), staging, bake_wreck(source, staging, record), records)
            return

        model = source / "Objects3d/Virex/experimental/Kronex.s3o"
        script = source / "Scripts/Virex/experimental/scriptKronex.bos"
        pieces, color, surface = read_model(model)
        frames, loop_start, rate = bake_walk(script.read_text(encoding="utf-8"), [item[0] for item in pieces])
        assert sum(item[3] == 2 for item in pieces) == 6
        outputs = []
        target = OUTPUT / "KronexRig.bin"
        with (staging / target.name).open("wb") as out:
            out.write(struct.pack("<4s4I", b"KRN1", len(pieces), len(frames), loop_start, rate))
            for _, parent, pivot, material, foot, mesh in pieces:
                out.write(struct.pack("<iI6fI", parent, material, *pivot, *foot, len(mesh)))
                out.write(mesh)
            out.write(b"".join(frames))
        outputs.append(target)
        record(model, target, pieces=[part[0] for part in pieces])
        record(script, target, clip="Walk", samples=len(frames), cycle_start=loop_start, sample_rate=rate)

        for channel, path in (("Color", color), ("Surface", surface),
                              ("Normal", "Virex/experimental/Kronex_Normal.dds")):
            src = source / "UnitTextures" / path
            dest = OUTPUT / f"Kronex{channel}.png"
            prepared = staging / dest.name
            with Image.open(src) as image:
                assert max(image.size) <= 2048
                image.convert("RGBA").save(prepared)
                metadata = dict(size=image.size, srgb=channel == "Color")
            if channel == "Surface":
                legacy = staging / "LegacySurface.png"
                prepared.replace(legacy)
                env = dict(os.environ, TEMP=str(staging), TMP=str(staging),
                           PSModuleAnalysisCachePath=str(staging / "ModuleAnalysisCache"))
                subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
                                "-File", str(Path(__file__).with_name("Bake-KronexSurface.ps1")),
                                "-Source", str(legacy), "-Destination", str(prepared)], check=True, env=env)
                with Image.open(prepared) as image:
                    assert image.size == (2048, 2048)
                    metadata["size"] = image.size
                metadata["output_sha256"] = hashlib.sha256(prepared.read_bytes()).hexdigest()
                metadata["derivation"] = "Original emission in red. Reflection and baked abrasion in green."
            outputs.append(dest)
            record(src, dest, **metadata)

        outputs.extend(bake_wreck(source, staging, record))
        finish_import(source, staging, outputs, records)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", default=SOURCE, type=Path)
    parser.add_argument('--wreck-only', action='store_true', help='Refresh the wreck without rebaking the live rig and armor')
    args = parser.parse_args()
    main(args.source, args.wreck_only)
