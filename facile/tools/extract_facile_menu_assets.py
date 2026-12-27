#!/usr/bin/env python3
"""Extract the vanilla 26.3 menu, world textures and oak data from a local install.

The extracted PNGs are Mojang's files, kept only for local rendering checks
under the gitignored .local/ directory. Never commit them.
"""

import argparse
import json
import os
import re
import struct
import zipfile
from pathlib import Path

VERSION = "26.3"
DEFAULT_PROFILE = Path(os.environ.get("APPDATA", Path.home())) / ".minecraft"
REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = REPO_ROOT / ".local" / "facile" / VERSION / "menu"

TEXTURES = "assets/minecraft/textures"
TITLE = f"{TEXTURES}/gui/title"
SPRITES = f"{TEXTURES}/gui/sprites"
PANORAMA = {f"panorama{i}.png": f"{TITLE}/background/panorama_{i}.png" for i in range(6)}

# (jar member, local file name, required)
MENU_ASSETS = [
    (f"{TITLE}/minecraft.png", "logo.png", True),
    (f"{TITLE}/edition.png", "edition.png", False),
    *[(member, name, True) for name, member in PANORAMA.items()],
    (f"{TITLE}/background/panorama_overlay.png", "panorama_overlay.png", False),
    (f"{SPRITES}/widget/button.png", "button.png", True),
    (f"{SPRITES}/widget/button_highlighted.png", "button_highlighted.png", False),
    *[(f"{SPRITES}/widget/{name}.png", f"sprites/widget/{name}.png", True) for name in (
        "tab", "tab_highlighted", "tab_selected", "tab_selected_highlighted")],
    *[(f"{SPRITES}/{name}.png", f"sprites/{name}.png", True) for name in (
        "icon/language", "icon/accessibility", "friends/friends")],
    *[(f"{TEXTURES}/gui/{name}.png", f"sprites/gui/{name}.png", True) for name in (
        "tab_header_background", "header_separator", "footer_separator")],
    (f"{SPRITES}/widget/realms_button.png", "realms_button.png", False),
    (f"{SPRITES}/friends/button.png", "friends_button.png", False),
    ("assets/minecraft/texts/splashes.txt", "texts/splashes.txt", False),
    (f"{TEXTURES}/font/ascii.png", "font_ascii.png", True),
    *[(f"{TEXTURES}/block/{block}.png", f"{block}.png", True) for block in (
        "grass_block_top", "grass_block_side", "grass_block_side_overlay", "dirt", "stone",
        "oak_log", "oak_log_top", "oak_leaves", "vine", "red_mushroom", "brown_mushroom",
        "bee_nest_top", "bee_nest_bottom", "bee_nest_side", "bee_nest_front")],
    *[(path, path, True) for path in (
        "data/minecraft/worldgen/placed_feature/oak.json",
        "data/minecraft/worldgen/feature/oak.json",
        "data/minecraft/worldgen/biome/plains.json",
        "data/minecraft/worldgen/placed_feature/trees_plains.json",
        "data/minecraft/worldgen/feature/trees_plains.json",
        "data/minecraft/worldgen/feature/oak_bees_005.json",
        "data/minecraft/worldgen/feature/fancy_oak_bees_005.json",
        "data/minecraft/worldgen/placed_feature/fallen_oak_tree.json",
        "data/minecraft/worldgen/feature/fallen_oak_tree.json",
        "data/minecraft/worldgen/block_state_provider/soil_beneath_tree.json")],
    *[(f"{TEXTURES}/block/{name}", name, True) for name in (
        "water_still.png", "water_still.png.mcmeta", "water_flow.png", "water_flow.png.mcmeta",
        "water_overlay.png")],
    (f"{TEXTURES}/colormap/grass.png", "grass_colormap.png", True),
    (f"{TEXTURES}/environment/clouds.png", "clouds.png", True),
    (f"{TEXTURES}/environment/celestial/sun.png", "sun.png", True),
    *[(f"{TEXTURES}/environment/celestial/moon/{phase}.png", f"moon_{i}.png", True)
      for i, phase in enumerate(("full_moon", "waning_gibbous", "third_quarter", "waning_crescent",
                                 "new_moon", "waxing_crescent", "first_quarter", "waxing_gibbous"))],
    *[(f"{SPRITES}/hud/{item}.png", f"{item}.png", True)
      for item in ("crosshair", "hotbar", "hotbar_selection")],
    *[(f"{TEXTURES}/block/{block}.png", f"{block}.png", True) for block in (
        "oak_planks", "crafting_table_top", "crafting_table_front", "crafting_table_side")],
    *[(f"{TEXTURES}/item/{item}.png", f"item_{item}.png", True) for item in (
        "stick", "wooden_pickaxe", "wooden_axe", "wooden_shovel", "wooden_sword")],
    *[(f"{SPRITES}/{sprite}.png", f"sprites/{sprite}.png", True) for sprite in (
        "hud/heart/container", "hud/heart/container_blinking",
        "hud/heart/full", "hud/heart/full_blinking",
        "hud/heart/half", "hud/heart/half_blinking",
        "hud/food_empty", "hud/food_half", "hud/food_full",
        "pause_menu/bug", "pause_menu/social_interactions", "pause_menu/player_reporting")],
]

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


def tree_block_tags(archive):
    pending = ["cannot_replace_below_tree_trunk", "replaceable_by_trees", "logs"]
    seen = set()
    while pending:
        tag = pending.pop().removeprefix("minecraft:")
        if tag in seen:
            continue
        if not re.fullmatch(r"[a-z0-9_-]+(?:/[a-z0-9_-]+)*", tag):
            raise ValueError(f"invalid Minecraft block tag: {tag}")
        seen.add(tag)
        member = f"data/minecraft/tags/block/{tag}.json"
        values = json.loads(archive.read(member))["values"]
        if not isinstance(values, list) or not all(isinstance(v, str) for v in values):
            raise ValueError(f"invalid block tag entries: {member}")
        pending.extend(v[1:] for v in values if v.startswith("#"))
        yield member, member, True


def panorama_size(faces):
    size = None
    for name in PANORAMA:
        data = faces[name]
        if len(data) < 24 or data[:8] != PNG_SIGNATURE or data[12:16] != b"IHDR":
            raise ValueError(f"invalid PNG header: {name}")
        w, h = struct.unpack_from(">II", data, 16)
        if w <= 1 or w != h or size not in (None, w):
            raise ValueError(f"expected six equal square panorama faces larger than 1x1; {name}: {w}x{h}")
        size = w
    return size


def load_panorama(archive, profile, jar):
    # Some clients ship six placeholder PNGs and keep the actual cube in the asset index.
    try:
        faces = {name: archive.read(member) for name, member in PANORAMA.items()}
        panorama_size(faces)
        return faces
    except (KeyError, ValueError):
        pass
    metadata = jar.with_suffix(".json")
    if not metadata.is_file():
        metadata = profile / "versions" / VERSION / f"{VERSION}.json"
    index_id = json.loads(metadata.read_bytes())["assetIndex"]["id"]
    if not isinstance(index_id, str) or Path(index_id).name != index_id:
        raise ValueError("invalid asset index id")
    assets = profile / "assets"
    index = assets / "indexes" / f"{index_id}.json"
    objects = json.loads(index.read_bytes())["objects"]
    faces = {}
    for name, member in PANORAMA.items():
        digest = objects[member.removeprefix("assets/")]["hash"]
        if len(digest) != 40 or any(c not in "0123456789abcdef" for c in digest):
            raise ValueError(f"invalid object hash for {name}")
        faces[name] = (assets / "objects" / digest[:2] / digest).read_bytes()
    panorama_size(faces)
    print(f"Panorama from {index}")
    return faces


def language_assets(profile, jar):
    metadata = jar.with_suffix(".json")
    if not metadata.is_file():
        metadata = profile / "versions" / VERSION / f"{VERSION}.json"
    if not metadata.is_file():
        return
    index_id = json.loads(metadata.read_bytes())["assetIndex"]["id"]
    if not isinstance(index_id, str) or Path(index_id).name != index_id:
        raise ValueError("invalid asset index id")
    root = profile / "assets"
    index = root / "indexes" / f"{index_id}.json"
    if not index.is_file():
        return
    for key, entry in json.loads(index.read_bytes())["objects"].items():
        if key != "pack.mcmeta" and not re.fullmatch(r"minecraft/lang/[a-z0-9_-]+\.json", key):
            continue
        digest = entry["hash"]
        if not re.fullmatch("[a-f0-9]{40}", digest):
            raise ValueError(f"invalid asset hash for {key}")
        obj = root / "objects" / digest[:2] / digest
        if obj.is_file():
            yield obj, f"assets/{key}"


def build_parser():
    parser = argparse.ArgumentParser(
        description=(
            "Extract vanilla 26.3 menu and world PNGs for local C++ rendering checks. "
            "These are Mojang files: do not commit the extracted assets."
        )
    )
    parser.add_argument(
        "--jar",
        type=Path,
        help=f"path to the {VERSION}.jar",
    )
    parser.add_argument(
        "--profile",
        type=Path,
        help=f".minecraft directory for the jar and indexed assets (default: {DEFAULT_PROFILE})",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=DEFAULT_OUT,
        help=f"output directory (default: {DEFAULT_OUT})",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="check the extracted files, PNG signatures and animation metadata",
    )
    return parser


def main():
    parser = build_parser()
    args = parser.parse_args()

    profile = args.profile or DEFAULT_PROFILE
    jar = args.jar or (profile / "versions" / VERSION / f"{VERSION}.jar")
    if args.jar and not args.profile and jar.resolve().parent.parent.name == "versions":
        profile = jar.resolve().parents[2]
    out = args.out.resolve()
    if out == REPO_ROOT:
        parser.error(f"--out must not be the repo root ({REPO_ROOT})")
    if not jar.is_file():
        parser.error(
            f"Minecraft jar not found: {jar}\n"
            "Pass --jar <path> or --profile <.minecraft directory>."
        )

    print("Warning: these PNGs are Mojang files. Use them locally only; never commit them.")
    print(f"Jar: {jar}")
    print(f"Out: {out}")
    out.mkdir(parents=True, exist_ok=True)

    extracted = 0
    with zipfile.ZipFile(jar) as archive:
        try:
            faces = load_panorama(archive, profile, jar)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            parser.error(f"Full panorama unavailable: {exc}. Pass --profile pointing to a complete .minecraft install.")
        try:
            assets = [*MENU_ASSETS, *tree_block_tags(archive)]
        except (ValueError, KeyError, TypeError) as exc:
            parser.error(f"Tree block tags unavailable: {exc}")
        for member in ("assets/minecraft/lang/en_us.json", "assets/minecraft/font/include/default.json",
                       f"{TEXTURES}/font/nonlatin_european.png", f"{TEXTURES}/font/accented.png"):
            if member in archive.namelist():
                assets.append((member, member, True))
        members = set(archive.namelist())
        for member, name, required in assets:
            if name not in faces and member not in members:
                if required:
                    parser.error(f"required jar entry missing: {member}")
                print(f"warning: optional entry missing, skipped: {member}")
                continue
            target = out / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(faces[name] if name in faces else archive.read(member))
            print(f"  {member} -> {name}")
            extracted += 1
    for obj, name in language_assets(profile, jar):
        target = out / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(obj.read_bytes())
        assets.append((str(obj), name, True))
        extracted += 1
    print(f"Extracted {extracted} file(s).")

    if args.verify:
        problems = []
        for _, name, required in assets:
            path = out / name
            if not path.is_file():
                if required:
                    problems.append(f"missing {name}")
                continue
            if path.suffix in (".json", ".mcmeta"):
                try:
                    meta = json.loads(path.read_text(encoding="utf-8"))
                    if not isinstance(meta, dict):
                        problems.append(f"expected JSON object: {name}")
                    elif name.endswith(".png.mcmeta") and not isinstance(meta.get("animation"), dict):
                        problems.append(f"missing animation: {name}")
                except ValueError:
                    problems.append(f"invalid metadata: {name}")
                continue
            if path.suffix == ".txt":
                try:
                    path.read_text(encoding="utf-8")
                except UnicodeError:
                    problems.append(f"invalid UTF-8 text: {name}")
                continue
            with path.open("rb") as fh:
                if fh.read(len(PNG_SIGNATURE)) != PNG_SIGNATURE:
                    problems.append(f"invalid PNG signature: {name}")
        try:
            size = panorama_size({name: (out / name).read_bytes() for name in PANORAMA})
            print(f"panorama: 6 x {size}x{size}")
        except (OSError, ValueError) as exc:
            problems.append(str(exc))
        if problems:
            parser.error("verify failed: " + "; ".join(problems))
        print("ok")


if __name__ == "__main__":
    main()
