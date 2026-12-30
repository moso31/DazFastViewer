"use strict";

// 参数域的横向是圆周，纵向是沿洞腔的距离。所有场在圆周方向都周期连续。
function cavityModel() {
  const TAU = Math.PI * 2;
  const columns = 576, rows = 1152;
  const step = TAU / columns, start = -2.2, travel = 5.6;
  const clamp = x => Math.max(0, Math.min(1, x));

  function randomSource(seed) {
    return () => {
      seed = (Math.imul(1664525, seed) + 1013904223) >>> 0;
      return seed / 4294967296;
    };
  }
  const random = randomSource(9419);
  const table = Float32Array.from({length: 65536}, () => random() * 2 - 1);

  function noise(x, y, period) {
    const i = Math.floor(x), j = Math.floor(y);
    let a = x - i, b = y - j;
    a *= a * (3 - 2 * a);
    b *= b * (3 - 2 * b);
    const x0 = (i + period * 8) % period, x1 = (x0 + 1) % period;
    const y0 = (j & 255) * 256, y1 = ((j + 1) & 255) * 256;
    const v = table[y0 + x0], w = table[y1 + x0];
    return v + (table[y0 + x1] - v) * a * (1 - b) +
      (w - v + (table[y1 + x1] - w) * a) * b;
  }

  // 对最近三个细胞的距离做平滑混合，让隆起在分叉处连成一片。
  function junction(x, y, period, sharpness, inflated = false) {
    const ix = Math.floor(x), iy = Math.floor(y);
    let d1 = 9, d2 = 9, d3 = 9;
    for (let j = iy - 1; j <= iy + 1; j++) {
      for (let i = ix - 1; i <= ix + 1; i++) {
        const k = ((j & 255) << 8) + (i + period * 8) % period;
        const dx = x - i - 0.5 - 0.46 * table[k];
        const dy = y - j - 0.5 - 0.46 * table[k ^ 32768];
        const d = Math.sqrt(dx * dx + dy * dy + 0.055);
        if (d < d1) { d3 = d2; d2 = d1; d1 = d; }
        else if (d < d2) { d3 = d2; d2 = d; }
        else if (d < d3) d3 = d;
      }
    }
    const w = Math.min(1, Math.exp((d1 - d2) * sharpness) +
                          Math.exp((d1 - d3) * sharpness));
    const edge = 4 * w / ((1 + w) * (1 + w));
    if (!inflated) return edge;
    const cap = Math.max(0, 1 - 1.22 * (d1*d1 - 0.055));
    return Math.sqrt(cap * (1.01 - 0.88 * edge));
  }

  function fields() {
    const count = columns * rows;
    const base = new Float32Array(count);
    const shapes = Array.from({length: 3}, () => new Float32Array(count));
    for (let j = 0; j < rows; j++) {
      const z = start + j * step, v = z / TAU;
      for (let i = 0; i < columns; i++) {
        const u = i / columns, a = u * TAU, k = j * columns + i;
        const n = (f, h, offset) => noise(f * u, h * v + offset, f);
        const bulk = n(5, 4, 7), muscle = n(8, 7, 17), swell = n(4, 4, 91);
        const p = u + 0.028 * Math.sin(z * 1.7 + 1.5 * Math.sin(a)) +
          0.027 * n(4, 6, 33) + 0.012 * n(9, 12, 72) + 0.0038 * n(23, 26, 9) +
          0.0011 * n(46, 55, 49);
        const q = v + 0.033 * n(5, 4, 11) + 0.019 * n(11, 10, 63) +
          0.005 * n(21, 23, 2) + 0.0011 * n(61, 54, 31);
        const crease = junction(p * 17, q * 5.2 + 4, 17, 11);
        const ripple = 0.013 * n(26, 24, 4) + 0.005 * n(63, 54, 85) +
                       0.0018 * n(129, 130, 19);
        const wave = Math.cos(TAU * (8 * p + 0.38 * muscle + 0.35 * q));
        const pleat = Math.sqrt(0.51 + 0.5 * wave);
        base[k] = 1.22 + 0.09 * Math.cos(2 * a + z * 1.4) +
          0.085 * Math.sin(z * 1.85 + 1.7 * Math.cos(a - 0.6)) -
          0.105 * bulk - 0.07 * muscle - 0.06 * swell - ripple;
        const ridge = junction(p * 12, q * 9.4, 12, 7.1 + 2.6 * bulk);
        shapes[0][k] = 0.036 + (0.265 + 0.074 * muscle + 0.065 * swell) * ridge +
          0.125 * pleat - (0.045 + 0.043 * swell) * crease;
        shapes[1][k] = 0.035 + (0.215 + 0.08 * bulk) * pleat +
          (0.158 + 0.065 * swell) * Math.sqrt(1.01 - crease) - 0.078 * ridge;
        const cell = junction((p + u) * 6, (q + v) * 5.45, 12, 8.1, true);
        shapes[2][k] = 0.029 + (0.31 + 0.095 * swell) * cell + 0.08 * pleat + 0.033 * ridge;
      }
    }
    // 抹平细胞交界的尖点，同时保留不规则的大尺度折痕。
    const scratch = new Float32Array(count);
    for (const shape of shapes) {
      for (let pass=0; pass<3; pass++) {
        for (let k=0; k<count; k++) {
          const left = k % columns === 0 ? k+columns-1 : k-1;
          const right = k % columns === columns-1 ? k-columns+1 : k+1;
          scratch[k] = (shape[left] + 2*shape[k] + shape[right]) / 4;
        }
        for (let k=columns; k<count-columns; k++)
          shape[k] = (scratch[k-columns] + 2*scratch[k] + scratch[k+columns]) / 4;
      }
    }
    return {base, shapes};
  }

  // 在半径场上求导，着色器可以在任意起伏强度下重建法线。
  // 多个尺度的邻域高度差近似皱褶缝隙内的环境光遮蔽。
  function pack(field) {
    const values = new Float32Array(field.length * 4);
    for (let j = 0; j < rows; j++) {
      const top = Math.min(j + 1, rows - 1) * columns;
      const bottom = Math.max(j - 1, 0) * columns;
      for (let i = 0; i < columns; i++) {
        const row = j * columns, k = row + i;
        const left = row + (i + columns - 1) % columns;
        const right = row + (i + 1) % columns;
        const h = field[k];
        values[k * 4] = h;
        values[k * 4 + 1] = (field[right] - field[left]) / (2 * step);
        values[k * 4 + 2] = (field[top+i] - field[bottom+i]) / (2 * step);
        let cavity = 0;
        for (let d = 4; d <= 36; d *= 3) {
          const near = Math.max(0, j - d) * columns, far = Math.min(rows - 1, j + d) * columns;
          const l = (i + columns - d) % columns, r = (i + d) % columns;
          const avg = (field[row+l] + field[row+r] + field[near+i] + field[far+i] +
                       field[near+l] + field[near+r] + field[far+l] + field[far+r]) * 0.125;
          cavity += (h - avg) / (d * step);
        }
        values[k * 4 + 3] = cavity;
      }
    }
    return values;
  }

  // 选取底下存在凹槽的弦，两端锚在真实网格点上。宽度、长度与伴生细丝均有变化。
  function bridges(base, shape, seed) {
    const rand = randomSource(seed === undefined ? 81723 : (81723 ^ seed)), strands = [];
    const radius = (x, y) => {
      const k = y * columns + (x + columns) % columns;
      return base[k] - shape[k];
    };
    const anchors = [];
    for (let attempt = 0; attempt < 4400; attempt++) {
      const x = Math.floor(rand() * columns), y = Math.floor(100 + rand() * (rows - 200));
      const angle = TAU * rand(), length = 14 + rand() ** 1.7 * 62;
      const dx = Math.round(Math.cos(angle) * length), dy = Math.round(Math.sin(angle) * length);
      const r0 = radius(x, y), r1 = radius(x + dx, y + dy);
      if (Math.abs(r0 - r1) > 0.155 || Math.max(r0, r1) > 1.12) continue;
      let clearance = 0;
      for (let s = 1; s < 10; s++) {
        const t = s / 10;
        const r = radius(x + Math.round(t * dx), y + Math.round(t * dy));
        const gap = r - (r0 + t * (r1 - r0) - 0.5 * t * (1 - t) * (dx * step) ** 2);
        clearance += gap;
        if (gap < 0) { clearance = 0; break; }
      }
      if (clearance < 0.64 || anchors.some(([a,b]) => (a-x)**2 + (b-y)**2 < 2250)) continue;
      anchors.push([x,y]);
      // 混合模式调整权重时，单条黏丝的出现或消失不应打乱其他候选锚点。
      const detail = seed === undefined ? rand : randomSource(Math.imul(seed+attempt,2654435761));
      const width = 0.0023 + 0.0065 * detail() ** 2;
      strands.push(x, y, x + dx, y + dy, width, detail());
      if (detail() < 0.38) {
        const offset = (detail() - 0.5) * 0.54;
        strands.push(x, y, x + dx + Math.round(dy * offset), y + dy - Math.round(dx * offset),
                     width * 0.53, detail());
      }
    }
    return new Float32Array(strands);
  }

  function droplets() {
    const rand = randomSource(23), drops = [];
    for (let i=0; i<625; i++) {
      const x = Math.floor(rand() * columns), y = Math.floor(40 + rand() * (rows-80));
      const radius = 0.004 + 0.015 * rand() ** 2.8;
      const count = 1 + Math.floor(rand() * 4);
      for (let j=0; j<count; j++) {
        const offset = () => Math.round((rand()-0.5)*14);
        drops.push(x + offset(), y + offset(), radius / (1+j*0.68), rand());
      }
    }
    return new Float32Array(drops);
  }

  // 一张可平铺的细节图。RG 保存微表面梯度，B 是细脉分布，A 是色素变化。
  function tissue(size) {
    const pixels = new Uint8Array(size * size * 4);
    const heights = new Float32Array(size * size);
    // 双轴循环采样，避免把接缝带入镜头特写。
    function tile(x, y, f) {
      const p = (y + 4) % 1 * f, j = Math.floor(p);
      if (j !== f - 1) return noise(x * f, p, f);
      const b = p - j, v = noise(x * f, j, f);
      return v + (noise(x * f, 0, f) - v) * b * b * (3 - 2 * b);
    }
    for (let j = 0; j < size; j++) {
      for (let i = 0; i < size; i++) {
        const u = i / size, v = j / size, k = j * size + i;
        const b = tile(u, v, 8), c = tile(v, u, 16), d = tile(u, v, 32);
        const x = u + b * 0.02 + c * 0.009 + d * 0.003;
        const y = v + tile(v,u,8) * 0.021 + tile(u,v,16) * 0.01 + tile(v,u,64) * 0.003;
        const pore = tile(x, y, 128), grain = tile(x, y, 256);
        const vein = tile(x + 0.36, y, 7) + 0.31 * tile(x, y, 14) + 0.057 * d;
        const lines = Math.exp(-Math.abs(vein) * 29) * clamp(0.46 + b + 0.25 * c);
        heights[k] = c * 0.52 + d * 0.41 + tile(x, y, 64) * 0.21 +
          pore * 0.114 + grain * 0.041 + lines * 0.21;
        pixels[k * 4 + 2] = lines * 255;
        pixels[k * 4 + 3] = 255 * clamp(0.5 + 0.23*b + 0.13*c + 0.12*d + 0.1*pore + 0.08*grain);
      }
    }
    for (let j = 0; j < size; j++) {
      for (let i = 0; i < size; i++) {
        const k = j * size + i;
        const dx = heights[j*size + (i+1)%size] - heights[j*size + (i+size-1)%size];
        const dy = heights[(k+size)%heights.length] - heights[(k+heights.length-size)%heights.length];
        pixels[k*4] = 255 * clamp(0.5 + 1.45 * dx);
        pixels[k*4+1] = 255 * clamp(0.5 + 1.45 * dy);
      }
    }
    return pixels;
  }

  // 工作线程保留基础场，换权重时复用区域布局及分支细脉。
  let original, mixture, lastSeed;
  function create(settings, full = true) {
    original ??= fields();
    const {base, shapes} = original;
    if (settings.seed !== lastSeed) {
      mixture = buildMixture({columns,rows,start,step,randomSource,clamp,noise},base,shapes,settings.seed);
      lastSeed = settings.seed;
    }
    const hybrid = mixture.compose(settings);
    const changed = {
      mixed:pack(hybrid), links:bridges(base,hybrid,settings.seed),
      region:mixture.region.slice(), sites:mixture.sites
    };
    if (!full) return changed;
    return {
      ...changed,
      wall: pack(base), folds: shapes.map(pack),
      strands: shapes.map(shape => bridges(base, shape)),
      drops: droplets(), texture: tissue(1024)
    };
  }
  return {columns, rows, start, step, travel, create};
}

const CavityModel = cavityModel();
