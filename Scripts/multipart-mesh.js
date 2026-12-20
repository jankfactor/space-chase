/* Offline parts BSP. Runtime consumes only ranges, planes and byte orders. */
const MAX_PLANES = 8; /* Bound the exponential order table: at most 256 rows. */
const AXES = ['x', 'y', 'z'];
const dot = (a, b) => AXES.reduce((sum, axis) => sum + a[axis] * b[axis], 0);
const sub = (a, b) => Object.fromEntries(AXES.map(axis => [axis, a[axis] - b[axis]]));
const cross = (a, b) => ({ x: a.y * b.z - a.z * b.y,
  y: a.z * b.x - a.x * b.z, z: a.x * b.y - a.y * b.x });

function faceNormal(face, vertices) {
  const a = sub(vertices[face.v1 - 1], vertices[face.v0 - 1]);
  const b = sub(vertices[face.v2 - 1], vertices[face.v0 - 1]);
  const n = cross(a, b);
  const length = Math.hypot(n.x, n.y, n.z);
  return length ? Object.fromEntries(AXES.map(axis => [axis, n[axis] / length])) : null;
}

function buildParts(vertices, faces, objectNames, label, lines = []) {
  const fail = message => { throw new Error(`${label}: ${message}`); };
  /* Faces may carry v3 (quad); runtime arrays keep the two kinds apart. */
  const singlePart = () => ({ faces: faces.filter(face => face.v3 === undefined),
    quads: faces.filter(face => face.v3 !== undefined), lines, parts: [], planes: [], orders: [] });
  const parts = objectNames.map((name, object) => ({ name,
    faces: faces.filter(face => face.object === object),
    lines: lines.filter(line => line.object === object) })).filter(part => part.faces.length || part.lines.length);
  if (parts.length <= 1) return singlePart();
  if (parts.length > 255) fail('at most 255 nonempty OBJ objects are supported');

  const candidates = [];
  const seen = new Set();
  function addSupports(normal, points) {
    /* Use the same normal precision as runtime fixmult. Keep separation
     * checks on full 16.16 vertices, rather than rounding vertices apart. */
    let n = Object.fromEntries(AXES.map(axis => [axis, Math.round(normal[axis] * 256)]));
    const first = AXES.find(axis => n[axis] !== 0);
    if (n[first] < 0) n = Object.fromEntries(AXES.map(axis => [axis, -n[axis]]));
    const projections = points.map(vertex => dot(n, vertex) / 256);
    for (const distance of [Math.floor(Math.min(...projections)), Math.ceil(Math.max(...projections))]) {
      const key = `${n.x},${n.y},${n.z},${distance}`;
      if (!seen.has(key)) {
        seen.add(key);
        candidates.push({ normal: n, distance });
      }
    }
  }
  for (const part of parts) {
    /* Mixed-part lines follow their solid owner, even if they extend beyond it.
     * Solid separation remains exact; line-only parts can use midpoint fallback. */
    part.vertices = [...new Set(part.faces.length ? part.faces.flatMap(face =>
      face.v3 === undefined ? [face.v0, face.v1, face.v2] : [face.v0, face.v1, face.v2, face.v3]) :
      part.lines.flatMap(line => [line.a, line.b]))]
      .map(index => vertices[index - 1]);
    let warnedConcave = false, warnedDegenerate = false;
    for (const face of part.faces) {
      const normal = faceNormal(face, vertices);
      if (!normal) {
        if (!warnedDegenerate)
          console.warn(`${label}: warning: part "${part.name}" has degenerate triangles; ignoring them during plane search`);
        warnedDegenerate = true;
        continue;
      }
      /* A supporting face has all vertices on one side. Winding does not
       * affect this test; smooth OBJ shading normals are deliberately ignored.
       * Two 16.16 LSBs allow rounding of an originally planar export. */
      if (!warnedConcave) {
        const origin = vertices[face.v0 - 1];
        const distances = part.vertices.map(vertex => dot(normal, sub(vertex, origin)));
        if (Math.min(...distances) < -2 && Math.max(...distances) > 2) {
          console.warn(`${label}: warning: part "${part.name}" is not convex (face ${face.v0}, ${face.v1}, ${face.v2}); continuing with per-part face sorting`);
          warnedConcave = true;
        }
      }
      addSupports(normal, part.vertices);
    }
  }

  if (lines.length) {
    for (const part of parts)
      for (const axis of AXES)
        addSupports(Object.fromEntries(AXES.map(a => [a, a === axis ? 1 : 0])), part.vertices);
  }

  /* Blender may export an open seam, with no cap face supplying its plane.
   * Match duplicated seam vertices in model space, validate the join, and
   * include its normal in the search. A point or edge contact needs no plane. */
  for (let a = 0; a < parts.length; ++a) {
    for (let b = a + 1; b < parts.length; ++b) {
      if (!parts[a].faces.length || !parts[b].faces.length) continue;
      const shared = parts[a].vertices.filter(v => parts[b].vertices.some(w =>
        AXES.every(axis => Math.abs(v[axis] - w[axis]) <= 2)));
      if (shared.length < 3) continue;
      let normal, length = 0;
      for (let i = 1; i < shared.length; ++i) {
        for (let j = i + 1; j < shared.length; ++j) {
          const n = cross(sub(shared[i], shared[0]), sub(shared[j], shared[0]));
          const size = Math.hypot(n.x, n.y, n.z);
          if (size > length) { normal = n; length = size; }
        }
      }
      if (!length) continue;
      normal = Object.fromEntries(AXES.map(axis => [axis, normal[axis] / length]));
      if (shared.some(v => Math.abs(dot(normal, sub(v, shared[0]))) > 2))
        fail(`non-planar join between parts "${parts[a].name}" and "${parts[b].name}"`);
      addSupports(normal, parts[a].vertices);
      addSupports(normal, parts[b].vertices);
    }
  }

  /* Parts meeting at a point or sloping edge share vertices that lie in the
   * true separating plane. The 8-bit normal cannot hold them all exactly on
   * it, so a contact vertex within that rounding error of the plane does not
   * count as straddling. The order is then only inexact for cameras inside
   * the same sliver, where the parts overlap by at most the contact itself. */
  const near = (v, w) => AXES.every(axis => Math.abs(v[axis] - w[axis]) <= 2);
  for (const part of parts)
    part.contact = part.vertices.map(v => part.faces.length > 0 && parts.some(other =>
      other !== part && other.faces.length && other.vertices.some(w => near(v, w))));
  for (const plane of candidates) {
    plane.bounds = parts.map(part => {
      const values = part.vertices.map(vertex => dot(plane.normal, vertex) / 256);
      const solid = values.filter((value, i) => !part.contact[i] ||
        Math.abs(value - plane.distance) >
          1 + AXES.reduce((sum, axis) => sum + Math.abs(part.vertices[i][axis]), 0) / 512);
      const used = solid.length ? solid : values;
      return [Math.min(...used), Math.max(...used)];
    });
  }
  const failed = new Set();
  let failedNames = parts.map(part => part.name);
  function split(group, approximate = false) {
    if (group.length === 1) return { part: group[0] };
    const key = group.join(',');
    if (failed.has(key)) return null;
    const cuts = [];
    for (let p = 0; p < candidates.length; ++p) {
      const plane = candidates[p];
      const low = [], high = [], flat = [];
      let straddles = false;
      for (const id of group) {
        const [min, max] = plane.bounds[id];
        if (min < plane.distance && max > plane.distance) {
          if (approximate && !parts[id].faces.length) {
            ((min + max) / 2 <= plane.distance ? low : high).push(id);
            continue;
          }
          straddles = true; break;
        }
        if (min === plane.distance && max === plane.distance) flat.push(id);
        else if (max <= plane.distance) low.push(id);
        else high.push(id);
      }
      if (straddles) continue;
      /* Coplanar geometry may go on either side; choose deterministically. */
      for (const id of flat) (low.length <= high.length ? low : high).push(id);
      if (low.length && high.length)
        cuts.push({ plane: p, low, high, balance: Math.max(low.length, high.length) });
    }
    cuts.sort((a, b) => a.balance - b.balance || a.plane - b.plane);
    for (const cut of cuts) {
      const low = split(cut.low, approximate), high = low && split(cut.high, approximate);
      if (low && high) return { plane: cut.plane, low, high };
    }
    /* Coincident lines and at most one solid need no additional plane.
     * Keep a solid first and overlay its unresolved line groups deterministically. */
    if (approximate && group.filter(id => parts[id].faces.length).length <= 1)
      return { group: group.filter(id => parts[id].faces.length)
        .concat(group.filter(id => !parts[id].faces.length)) };
    failed.add(key);
    if (group.length <= failedNames.length) failedNames = group.map(id => parts[id].name);
    return null;
  }
  let tree = split(parts.map((_, index) => index));
  if (!tree && lines.length) {
    failed.clear();
    tree = split(parts.map((_, index) => index), true);
    if (tree) console.warn(`${label}: warning: approximate line-part order; inspect crossing supports in game`);
  }
  if (!tree) fail(`no separating plane for parts ${failedNames.map(n => `"${n}"`).join(', ')}; check intersections and fixed-point clearance`);
  const used = [];
  function collect(node) {
    if (node.part !== undefined || node.group) return;
    if (!used.includes(node.plane)) used.push(node.plane);
    collect(node.low); collect(node.high);
  }
  collect(tree);
  if (used.length > MAX_PLANES)
    fail(`${used.length} separating planes exceed the ${MAX_PLANES}-plane order-table limit (${parts.map(p => p.name).join(', ')})`);
  const planes = used.map(index => ({
    normal: Object.fromEntries(AXES.map(axis => [axis, candidates[index].normal[axis] * 256])),
    distance: candidates[index].distance,
  }));
  function traverse(node, bits, order) {
    if (node.group) { order.push(...node.group); return; }
    if (node.part !== undefined) { order.push(node.part); return; }
    const positive = bits & (1 << used.indexOf(node.plane));
    traverse(positive ? node.low : node.high, bits, order);
    traverse(positive ? node.high : node.low, bits, order);
  }
  const orders = [];
  for (let bits = 0; bits < (1 << planes.length); ++bits) {
    const order = [];
    traverse(tree, bits, order);
    orders.push(order);
  }
  const orderedFaces = [], orderedQuads = [], orderedLines = [];
  const ranges = parts.map(part => {
    const firstFace = orderedFaces.length, firstQuad = orderedQuads.length;
    const firstLine = orderedLines.length;
    orderedFaces.push(...part.faces.filter(face => face.v3 === undefined));
    orderedQuads.push(...part.faces.filter(face => face.v3 !== undefined));
    orderedLines.push(...part.lines);
    return { name: part.name, firstFace, faceCount: orderedFaces.length - firstFace,
      firstLine, lineCount: part.lines.length, firstQuad, quadCount: orderedQuads.length - firstQuad };
  });
  return { faces: orderedFaces, quads: orderedQuads, lines: orderedLines, parts: ranges, planes, orders };
}

module.exports = { buildParts };
