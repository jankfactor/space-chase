/* Host-only readers. Both formats feed the same fixed-point parts compiler. */
const fs = require('fs');
const { buildParts } = require('./multipart-mesh');
const AXES = ['x', 'y', 'z'];
const fixed = value => Math.floor(value * 65536);

/* Must match FACE_LINE_* in src/meshes.h. */
const FACE_LINE_PARTNER_QUAD = 0x1000, FACE_LINE_TIE = 0x2000, FACE_LINE_UNSHARED = 0x4000,
  FACE_LINE_PARTNER_ODD = 0x8000;
/* 1/256 model unit in 16.16, the part-plane quantisation. */
const QUAD_PLANE_TOLERANCE = 256;
const sub = (a, b) => ({ x: a.x - b.x, y: a.y - b.y, z: a.z - b.z });
const dot = (a, b) => a.x * b.x + a.y * b.y + a.z * b.z;
const cross = (a, b) => ({ x: a.y * b.z - a.z * b.y,
  y: a.z * b.x - a.x * b.z, z: a.x * b.y - a.y * b.x });
const corners = face => face.v3 === undefined ? [face.v0, face.v1, face.v2] :
  [face.v0, face.v1, face.v2, face.v3];
const edgeKey = (object, a, b) => `${object}:${Math.min(a, b)}:${Math.max(a, b)}`;

/* Authored quads may bend; require convex winding about the (q0, q2, q3)
 * normal. Only automatic triangle merging also requires planarity. */
function convexQuad(vertices, ids, requirePlanar = false) {
  const p = ids.map(i => vertices[i - 1]);
  const n = cross(sub(p[2], p[0]), sub(p[3], p[0]));
  const length = Math.hypot(n.x, n.y, n.z);
  if (!length || (requirePlanar &&
      Math.abs(dot(n, sub(p[1], p[0]))) / length > QUAD_PLANE_TOLERANCE)) return false;
  for (let k = 0; k < 4; ++k)
    if (dot(cross(sub(p[(k + 1) & 3], p[k]), sub(p[(k + 2) & 3], p[(k + 1) & 3])), n) <= 0) return false;
  return true;
}

const fan = face => face.v3 === undefined ? [face] : [
  { object: face.object, mat: face.mat, v0: face.v0, v1: face.v1, v2: face.v2, n0: face.n0 },
  { object: face.object, mat: face.mat, v0: face.v0, v1: face.v2, v2: face.v3, n0: face.n0 }];

/* Greedy, deterministic pairing in face index order: triangle T (a,b,c)
 * takes the lowest-index unpaired triangle P (b,a,d) of the same object and
 * material, with d on T's plane, a convex union and no line on diagonal ab.
 * The quad (a,d,b,c) takes the pair's lower index and T's normal and
 * handedness. */
function mergeQuads(vertices, faces, lines) {
  const diagonals = new Set(lines.map(l => edgeKey(l.object, l.a, l.b)));
  const directed = new Map();
  faces.forEach((face, index) => {
    if (face.v3 !== undefined) return;
    const v = corners(face);
    for (let i = 0; i < 3; ++i) {
      const id = `${face.object}:${v[i]}:${v[(i + 1) % 3]}`;
      if (!directed.has(id)) directed.set(id, []);
      directed.get(id).push(index);
    }
  });
  const partner = new Map(), quads = new Map();
  faces.forEach((face, t) => {
    if (face.v3 !== undefined || partner.has(t)) return;
    const v = corners(face);
    const candidates = [];
    for (let i = 0; i < 3; ++i)
      for (const p of directed.get(`${face.object}:${v[(i + 1) % 3]}:${v[i]}`) || [])
        candidates.push({ p, a: v[i], b: v[(i + 1) % 3], c: v[(i + 2) % 3] });
    candidates.sort((x, y) => x.p - y.p);
    for (const { p, a, b, c } of candidates) {
      const other = faces[p];
      if (p === t || partner.has(p) || other.mat !== face.mat) continue;
      if (diagonals.has(edgeKey(face.object, a, b))) continue;
      const d = corners(other).find(x => x !== a && x !== b);
      if (d === undefined || !convexQuad(vertices, [a, d, b, c], true)) continue;
      partner.set(t, p);
      partner.set(p, t);
      quads.set(Math.min(t, p), { object: face.object, mat: face.mat, v0: a, v1: d, v2: b, v3: c, n0: face.n0 });
      break;
    }
  });
  return { faces: faces.flatMap((face, index) => quads.get(index) ||
    (partner.has(index) ? [] : [face])), merged: quads.size };
}

/* Compile marked surface edges onto their faces. No normals or mutable
 * visibility flags are needed at runtime: only queued faces draw edges.
 * Triangles: 3 words {enables|colours, p0|p1<<16, p2}. Quads: 4 words
 * {enables|colours 0..2, p0|p1<<16, p2|p3<<16, colour 3}. A partner halfword
 * names the one opposite-wound face sharing the edge by the vertices after
 * the edge in its cycle (and, for a quad, the parity of the edge's corner),
 * so the edge is drawn once, after its later visible owner. Unshared, same-wound and non-manifold edges draw with each owner. */
function attachLines(mesh, fail) {
  const edges = new Map(), attached = new Set(), owners = new Map();
  for (const line of mesh.lines) {
    const id = edgeKey(line.object, line.a, line.b);
    if (edges.has(id) && edges.get(id) !== line.colour)
      fail('duplicate line edge has conflicting colours');
    edges.set(id, line.colour);
  }
  const polys = [...mesh.faces.map((face, index) => ({ face, index, quad: false })),
    ...mesh.quads.map((face, index) => ({ face, index, quad: true }))];
  const enables = polys.map(poly => {
    const v = corners(poly.face), n = v.length, words = [0, 0];
    for (let i = 0; i < n; ++i) {
      const id = edgeKey(poly.face.object, v[i], v[(i + 1) % n]);
      if (!edges.has(id)) continue;
      attached.add(id);
      if (!owners.has(id)) owners.set(id, []);
      owners.get(id).push({ poly, k: i, a: v[i], b: v[(i + 1) % n], c: v[(i + 2) % n], d: v[(i + 3) % n] });
      words[0] |= 1 << i;
      if (i < 3) words[0] |= edges.get(id) << (8 + i * 8);
      else words[1] = edges.get(id);
    }
    return words.map(word => word >>> 0);
  });
  /* Each bucket drains triangles then quads, both by descending index: the
   * later-painted owner is the quad, else the lower index. It takes TIE. */
  const later = (a, b) => a.quad !== b.quad ? a.quad : a.index < b.index;
  let shared = 0;
  const records = polys.map((poly, p) => {
    const v = corners(poly.face), n = v.length, halves = [];
    for (let i = 0; i < n; ++i) {
      const list = owners.get(edgeKey(poly.face.object, v[i], v[(i + 1) % n]));
      let half = FACE_LINE_UNSHARED;
      if (list && list.length === 2) {
        const other = list[0].poly === poly ? list[1] : list[0];
        if (other.poly !== poly && other.a === v[(i + 1) % n] && other.b === v[i]) {
          if (other.c - 1 >= 64 || other.d - 1 >= 64) fail('partner vertex index exceeds MESH_MAX_VERTS');
          half = (other.c - 1) | (later(poly, other.poly) ? FACE_LINE_TIE : 0) |
            (other.poly.quad ? FACE_LINE_PARTNER_QUAD | ((other.d - 1) << 6) |
              (other.k & 1 ? FACE_LINE_PARTNER_ODD : 0) : 0);
          if (enables[p][0] & (1 << i)) ++shared;
        }
      }
      halves.push(half);
    }
    const words = [enables[p][0], (halves[0] | halves[1] << 16) >>> 0,
      (halves[2] | (n === 4 ? halves[3] << 16 : 0)) >>> 0];
    if (n === 4) words.push(enables[p][1]);
    return words;
  });
  const loose = line => !attached.has(edgeKey(line.object, line.a, line.b));
  let firstLine = 0;
  for (const part of mesh.parts) {
    const count = mesh.lines.slice(part.firstLine, part.firstLine + part.lineCount).filter(loose).length;
    part.firstLine = firstLine;
    part.lineCount = count;
    firstLine += count;
  }
  return { ...mesh, lines: mesh.lines.filter(loose),
    faceLines: attached.size ? records.slice(0, mesh.faces.length) : [],
    quadLines: attached.size ? records.slice(mesh.faces.length) : [],
    attachedLineCount: attached.size, sharedLineCount: shared / 2 };
}

function finish(inputPath, vertices, normals, faces, lines, objectNames, radiusFixed) {
  const fail = message => { throw new Error(`${inputPath}: ${message}`); };
  if (!vertices.length || vertices.length > 64)
    fail(`${vertices.length} vertices outside MESH_MAX_VERTS range (1..64)`);
  if (!faces.length && !lines.length) fail('mesh has no faces or lines');
  if ([...vertices, ...normals].some(v => AXES.some(a =>
    !Number.isInteger(v[a]) || v[a] < -2147483648 || v[a] > 2147483647)))
    fail('coordinates/normals must fit signed 16.16');
  const indexOK = v => Number.isInteger(v) && v >= 1 && v <= vertices.length;
  for (const face of faces) {
    if (!corners(face).every(indexOK) ||
        !Number.isInteger(face.n0) || face.n0 < 1 || face.n0 > normals.length)
      fail('invalid vertex/normal index; export OBJ normals');
    if (!Number.isInteger(face.mat) || face.mat < 0 || face.mat > 255)
      fail('face material must be in 0..255');
  }
  if (lines.length > 256) fail('at most 256 explicit lines per mesh');
  for (const line of lines) {
    if (![line.a, line.b].every(indexOK)) fail('invalid line vertex index');
    if (!Number.isInteger(line.colour) || line.colour < 0 || line.colour > 255)
      fail('line colour must be in 0..255; provide an explicit object colour mapping for OBJ lines');
  }
  /* A line on a quad diagonal cannot attach to it: keep the triangle pair.
   * SPACECHASE_NO_QUAD_MERGE builds the all-triangle A/B baseline. */
  const diagonals = new Set(lines.map(l => edgeKey(l.object, l.a, l.b)));
  let mergedQuads = 0;
  if (process.env.SPACECHASE_NO_QUAD_MERGE) faces = faces.flatMap(fan);
  else ({ faces, merged: mergedQuads } = mergeQuads(vertices, faces.flatMap(face =>
    face.v3 !== undefined && diagonals.has(edgeKey(face.object, face.v0, face.v2)) ? fan(face) : [face]), lines));
  return { vertices, normals, radiusFixed, mergedQuads,
    ...attachLines(buildParts(vertices, faces, objectNames, inputPath, lines), fail) };
}

function parseObj(inputPath, scaleModifier = 1, lineColours = {}) {
  if (!Number.isFinite(scaleModifier) || scaleModifier <= 0)
    throw new Error(`${inputPath}: scale must be positive and finite`);
  const vertices = [], normals = [], faces = [], segments = [], objectNames = ['default'];
  let object = 0, material = 0, maxDistSq = 0;
  for (const raw of fs.readFileSync(inputPath, 'utf8').split('\n')) {
    const tokens = raw.split('#')[0].trim().split(/\s+/);
    const kind = tokens.shift();
    if (kind === 'v' || kind === 'vn') {
      const xyz = tokens.slice(0, 3).map(Number);
      if (xyz.length !== 3 || !xyz.every(Number.isFinite))
        throw new Error(`${inputPath}: invalid ${kind} coordinates`);
      if (kind === 'v') {
        for (let i = 0; i < 3; ++i) xyz[i] *= scaleModifier;
        maxDistSq = Math.max(maxDistSq, xyz.reduce((s, v) => s + v * v, 0));
      }
      (kind === 'v' ? vertices : normals).push(Object.fromEntries(AXES.map((a, i) => [a, fixed(xyz[i])])));
    } else if (kind === 'o') {
      const name = tokens.join(' ');
      object = objectNames.indexOf(name);
      if (object < 0) { object = objectNames.length; objectNames.push(name); }
    } else if (kind === 'usemtl') {
      /* Existing OBJ exports include Blender's numeric material suffixes. */
      material = parseInt(tokens[0], 10);
    } else if (kind === 'f' || kind === 'l') {
      if (tokens.length < (kind === 'f' ? 3 : 2))
        throw new Error(`${inputPath}: too few ${kind} indices`);
      const indices = tokens.map(token => {
        const fields = token.split('/');
        const v = Number(fields[0]), n = Number(fields[2] || 0);
        return { v: v < 0 ? vertices.length + v + 1 : v,
          n: n < 0 ? normals.length + n + 1 : n };
      });
      if (kind === 'f' && indices.length === 4 &&
          indices.every(i => i.v >= 1 && i.v <= vertices.length) &&
          convexQuad(vertices, indices.map(i => i.v))) {
        faces.push({ object, mat: material, v0: indices[0].v, v1: indices[1].v,
          v2: indices[2].v, v3: indices[3].v, n0: indices[0].n });
      } else if (kind === 'f') {
        for (let i = 1; i + 1 < indices.length; ++i)
          faces.push({ object, mat: material, v0: indices[0].v, v1: indices[i].v,
            v2: indices[i + 1].v, n0: indices[0].n });
      } else {
        const colour = lineColours[objectNames[object]];
        for (let i = 1; i < indices.length; ++i)
          segments.push({ object, a: indices[i - 1].v, b: indices[i].v, colour });
      }
    }
  }
  return finish(inputPath, vertices, normals, faces, segments, objectNames,
    fixed(Math.sqrt(maxDistSq)));
}

function parseCustom(inputPath, scale = 1) {
  const data = JSON.parse(fs.readFileSync(inputPath, 'utf8'));
  const fail = message => { throw new Error(`${inputPath}: ${message}`); };
  if (!data || data.version !== 1 || data.coordinate_system !== 'spacechase-y-up')
    fail('expected version 1 and coordinate_system "spacechase-y-up"');
  if (!Number.isFinite(scale) || scale <= 0) fail('scale must be positive and finite');
  if (!Array.isArray(data.parts) || !data.parts.length) fail('parts must be a nonempty array');
  const vertices = [], normals = [], faces = [], lines = [], objectNames = [];
  let maxDistSq = 0;
  const vector = value => Array.isArray(value) && value.length === 3 && value.every(Number.isFinite);
  for (const [object, part] of data.parts.entries()) {
    if (!part || typeof part.name !== 'string' || !part.name.trim() || objectNames.includes(part.name))
      fail('part names must be nonempty and unique');
    objectNames.push(part.name);
    if (!Array.isArray(part.vertices) || !Array.isArray(part.triangles) || !Array.isArray(part.lines))
      fail(`${part.name}: vertices, triangles and lines arrays are required`);
    if (part.quads !== undefined && !Array.isArray(part.quads)) fail(`${part.name}: quads must be an array`);
    const base = vertices.length;
    for (const v of part.vertices) {
      if (!vector(v)) fail(`${part.name}: invalid vertex`);
      const scaled = v.map(c => c * scale);
      maxDistSq = Math.max(maxDistSq, scaled.reduce((s, c) => s + c * c, 0));
      vertices.push(Object.fromEntries(AXES.map((a, i) => [a, fixed(scaled[i])])));
    }
    function indices(primitive, count) {
      if (!primitive || !Array.isArray(primitive.vertices) || primitive.vertices.length !== count ||
          !primitive.vertices.every(i => Number.isInteger(i) && i >= 0 && i < part.vertices.length))
        fail(`${part.name}: invalid primitive vertex indices`);
      return primitive.vertices.map(i => base + i + 1);
    }
    for (const [kind, list, count] of [['triangle', part.triangles, 3], ['quad', part.quads || [], 4]]) {
      for (const primitive of list) {
        const [v0, v1, v2, v3] = indices(primitive, count);
        if (!vector(primitive.normal) || Math.abs(Math.hypot(...primitive.normal) - 1) > 0.002)
          fail(`${part.name}: ${kind} normal must be a unit vector`);
        if (count === 4 && !convexQuad(vertices, [v0, v1, v2, v3]))
          fail(`${part.name}: quad must have convex winding`);
        normals.push(Object.fromEntries(AXES.map((a, i) => [a, fixed(primitive.normal[i])])));
        faces.push({ object, v0, v1, v2, ...(count === 4 ? { v3 } : {}), n0: normals.length,
          mat: primitive.material });
      }
    }
    for (const segment of part.lines) {
      const [a, b] = indices(segment, 2);
      lines.push({ object, a, b, colour: segment.colour });
    }
  }
  return finish(inputPath, vertices, normals, faces, lines, objectNames, fixed(Math.sqrt(maxDistSq)));
}

function parseMesh(inputPath, scale, lineColours) {
  return /\.scmesh\.json$/i.test(inputPath) ? parseCustom(inputPath, scale) : parseObj(inputPath, scale, lineColours);
}

module.exports = { parseObj, parseCustom, parseMesh };
