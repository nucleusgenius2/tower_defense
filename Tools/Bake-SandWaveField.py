"""Bake a seamless linear texture with sand slopes in RG and a sand blend in B."""

from pathlib import Path

import numpy as np
from PIL import Image


OUTPUT = Path(__file__).resolve().parents[1] / "Content/Art/PBR/SandWaveField.png"
SIZE = 1024
TILE_CM = 1200.0
SLOPE_RANGE = .42


def smoothstep(start, end, value):
    fraction = np.clip((value - start) / (end - start), 0., 1.)
    return fraction * fraction * (3. - 2. * fraction)


def bake_height():
    rng = np.random.default_rng(230591)
    grid_y, grid_x = np.ogrid[:SIZE, :SIZE]
    x = (grid_x + .5) * TILE_CM / SIZE
    y = (grid_y + .5) * TILE_CM / SIZE
    height = np.zeros((SIZE, SIZE), dtype=np.float32)
    blend = np.zeros_like(height)

    for center_x, center_y, angle in ((.14, .17, .41), (.48, .18, .89), (.83, .29, .32),
                                      (.29, .56, .68), (.68, .70, 1.21), (.14, .89, .74)):
        dx = (x - center_x * TILE_CM + TILE_CM / 2) % TILE_CM - TILE_CM / 2
        dy = (y - center_y * TILE_CM + TILE_CM / 2) % TILE_CM - TILE_CM / 2
        crosswind = dx * np.cos(angle) + dy * np.sin(angle)
        downwind = -dx * np.sin(angle) + dy * np.cos(angle)

        # The drift rises gently under the smaller ripples and disappears at
        # the edges. Heights are in centimeters, so the normal follows a slope.
        mound = 1 - smoothstep(.2, 1., np.hypot(crosswind / 159, downwind / 165))
        height += mound * rng.uniform(1.3, 2.7)
        drift = 1 - smoothstep(.38, 1., np.hypot(crosswind / 217, downwind / 169))
        blend = np.maximum(blend, drift)
        center = -rng.uniform(100., 124.)
        for _ in range(int(rng.integers(7, 10))):
            center += rng.uniform(24., 39.)
            length = rng.uniform(64., 139.)
            along = (downwind - rng.uniform(-39., 39.)) / length
            tapered = 1 - smoothstep(.39, 1., np.abs(along))
            bend = rng.uniform(-25., 30.) * along ** 2 + rng.uniform(-15., 15.) * along ** 3
            bend += rng.uniform(3., 8.) * np.sin(downwind * .037 + rng.uniform(0., np.pi * 2))
            distance = crosswind - center - bend
            windward = rng.uniform(14., 23.)
            leeward = rng.uniform(8., 14.)
            profile = 1 - smoothstep(0., 1., np.abs(distance) / np.where(distance < 0, windward, leeward))
            strength = rng.uniform(.89, 2.1)
            uneven = .82 + .18 * np.sin(downwind * rng.uniform(.041, .075) + rng.uniform(0., np.pi * 2))
            ridge = profile * tapered * uneven * strength
            height += ridge

    return height, blend


def main():
    assert OUTPUT.drive.upper() == "F:"
    height, blend = bake_height()
    spacing = TILE_CM / SIZE
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) / (2 * spacing)
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) / (2 * spacing)
    field = np.stack((dx / SLOPE_RANGE, dy / SLOPE_RANGE, blend), axis=-1)
    pixels = np.rint(np.clip(field * 127 + 128, 0, 255)).astype(np.uint8)
    Image.fromarray(pixels).save(OUTPUT)
    print(f"Baked {SIZE}x{SIZE} sand wave field: {OUTPUT}")


if __name__ == "__main__":
    main()
