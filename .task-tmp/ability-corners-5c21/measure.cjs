const sharp = require('F:/Codex/Runtimes/codex-primary-runtime/dependencies/node/node_modules/sharp');

async function run() {
    const {data, info} = await sharp('F:/TOWER_defense/Design/AbilityPortraits/Master.png').removeAlpha().raw().toBuffer({resolveWithObject: true});
    const size = info.width / 3;
    const median = list => list.sort((a, b) => a - b)[Math.floor(list.length / 2)];
    for (let index = 0; index < 9; index++) {
        const ox = index % 3 * size, oy = Math.floor(index / 3) * size;
        const gold = (x, y) => {
            const offset = ((y + oy) * info.width + x + ox) * info.channels;
            const [r, g, b] = data.subarray(offset, offset + 3);
            return r > 112 && r - g >= 12 && g - b >= 16;
        };
        const edge = (x, y, dx, dy, max) => {
            for (let n = 0; n < max; n++) if (gold(x + n * dx, y + n * dy)) return n;
            return NaN;
        };
        const runs = Array.from({length: 13}, (_, i) => Math.round((i * 0.027 + 0.33) * size));
        const diagonals = Array.from({length: 13}, (_, i) => Math.round((i * 0.008 + 0.055) * size));
        const L = median(runs.map(y => edge(0, y, 1, 0, 80)));
        const T = median(runs.map(x => edge(x, 0, 0, 1, 80)));
        const R = median(runs.map(y => edge(size - 1, y, -1, 0, 80)));
        const B = median(runs.map(x => edge(x, size - 1, 0, -1, 80)));
        const TL = median(diagonals.map(x => x + edge(x, 0, 0, 1, 140)));
        const TR = median(diagonals.map(x => x + edge(size - 1 - x, 0, 0, 1, 140)));
        const BR = median(diagonals.map(x => x + edge(size - 1 - x, size - 1, 0, -1, 140)));
        const BL = median(diagonals.map(x => x + edge(x, size - 1, 0, -1, 140)));
        console.log(index, size, {L, T, R, B, TL, TR, BR, BL});
    }
}
run().catch(error => { console.error(error); process.exitCode = 1; });
