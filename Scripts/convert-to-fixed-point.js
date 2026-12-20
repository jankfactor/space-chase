#!/usr/bin/env node
/**
 * Multi-mesh pipeline: reads OBJ / .scmesh.json, emits src/meshes_data.c with
 * vertex arrays, triangles, explicit lines, part orders and g_mesh_assets[].
 *
 * Usage:
 *   node convert-to-fixed-point.js
 *
 * Optional (override output path):
 *   node convert-to-fixed-point.js [/path/to/meshes_data.c]
 */
const fs = require('fs');
const path = require('path');
const { parseObj, parseMesh } = require('./mesh-input');

const MESHES = [
  {
    enumName: 'MESH_SHIP',
    dotColour: 151,
    rollMax: 4, pitchMax: 2, fireInterval: 42, weapon: 'SHIP_WEAPON_LASER',
    varPrefix: 'mesh_ship',
    input: path.join(__dirname, 'prototypes', 'LowPolyShip.scmesh.json'),
    lod: path.join(__dirname, 'prototypes', 'LowerPolyShip_LOD.obj'),
    scaleModifier: 3.0
  },
  {
    enumName: 'MESH_INTERCEPTOR',
    dotColour: 100,
    rollMax: 6, pitchMax: 3, fireInterval: 42, weapon: 'SHIP_WEAPON_LASER',
    varPrefix: 'mesh_interceptor',
    input: path.join(__dirname, 'prototypes', 'Interceptor.scmesh.json'),
    lod: path.join(__dirname, 'prototypes', 'Interceptor_LOD.obj'),
    scaleModifier: 2.0
  },
  {
    enumName: 'MESH_ADVANCED_INTERCEPTOR',
    dotColour: 116,
    rollMax: 4, pitchMax: 2, fireInterval: 21, weapon: 'SHIP_WEAPON_LASER',
    varPrefix: 'mesh_advanced_interceptor',
    input: path.join(__dirname, 'prototypes', 'AdvancedInterceptor.obj'),
    lod: path.join(__dirname, 'prototypes', 'AdvancedInterceptor_LOD.obj'),
    scaleModifier: 1.0
  },
  {
    enumName: 'MESH_MISSILE',
    varPrefix: 'mesh_missile',
    input: path.join(__dirname, 'prototypes', 'Missile.obj'),
    scaleModifier: 1.0
  },
  {
    enumName: 'MESH_STATION',
    varPrefix: 'mesh_station',
    input: path.join(__dirname, 'prototypes', 'Station_1.scmesh.json'),
    scaleModifier: 1.0
  },
  {
    enumName: 'MESH_STATION_2',
    varPrefix: 'mesh_station_2',
    input: path.join(__dirname, 'prototypes', 'Station_2.obj'),
    scaleModifier: 3.0
  },
  {
    enumName: 'MESH_STATION_3',
    varPrefix: 'mesh_station_3',
    input: path.join(__dirname, 'prototypes', 'Station_3.obj'),
    scaleModifier: 1.0
  },
  {
    enumName: 'MESH_STATION_4',
    varPrefix: 'mesh_station_4',
    input: path.join(__dirname, 'prototypes', 'Station_4.obj'),
    scaleModifier: 1.0
  },

  {
    enumName: 'MESH_MISSILE_BOAT',
    fireRangeShift: 26,
    dotColour: 87,
    rollMax: 4, pitchMax: 2, fireInterval: 250, weapon: 'SHIP_WEAPON_MISSILE',
    varPrefix: 'mesh_missile_boat',
    input: path.join(__dirname, 'prototypes', 'MissileBoat.scmesh.json'),
    lod: path.join(__dirname, 'prototypes', 'MissileBoat_LOD.obj'),
    scaleModifier: 3.0
  },
  /* Showcase only (intro and outro): no LOD or combat attributes. Appended
   * so the gameplay mesh ids, and the consecutive stations, keep their slots. */
  {
    enumName: 'MESH_COP',
    varPrefix: 'mesh_cop',
    input: path.join(__dirname, 'prototypes', 'Cop.scmesh.json'),
    scaleModifier: 1.0
  },
];

const defaultOut = path.join(__dirname, '..', 'src', 'meshes_data.c');


function clamp(x, min, max) {
  if (x < min) return min;
  if (x > max) return max;
  return x;
}

/* Match render.c: (d & 0xFFFFFF80) + clamp(31 + (normal_z >> 11), 0, 63)
 * at identity rotation (tmp_vec.z == face normal z). */
function computeFaceD(mat, nz) {
  const matBits = (mat << 7) & 0xffff;
  const shade = clamp(31 + (nz >> 11), 0, 63);
  return (matBits & 0xff80) + shade;
}

function emitV3dArray(name, verts) {
  const body = verts
    .map((v) => `    { ${v.x}, ${v.y}, ${v.z} }`)
    .join(',\n');
  return `static const v3d_t ${name}[${verts.length}] = {\n${body}\n};`;
}

function emitFacesArray(name, faces, normals) {
  const inits = faces.map((f) => {
    const nx = normals[f.n0 - 1].x;
    const ny = normals[f.n0 - 1].y;
    const nz = normals[f.n0 - 1].z;
    const a = f.v0 - 1;
    const b = f.v1 - 1;
    const c = f.v2 - 1;
    const d = computeFaceD(f.mat, nz);
    return `    { ${a}u, ${b}u, ${c}u, ${d}u, { ${nx}, ${ny}, ${nz} }, 0, NULL }`;
  });
  return `static tri_t ${name}[${faces.length}] = {\n${inits.join(',\n')}\n};`;
}

/* Cyclic a, b, c, e; d at +8 keeps queue_quads' lighting word aligned. */
function emitQuadsArray(name, quads, normals) {
  const inits = quads.map((q) => {
    const n = normals[q.n0 - 1];
    const d = computeFaceD(q.mat, n.z);
    return `    { ${q.v0 - 1}u, ${q.v1 - 1}u, ${q.v2 - 1}u, ${q.v3 - 1}u, ${d}u, 0u, { ${n.x}, ${n.y}, ${n.z} }, 0, NULL }`;
  });
  return `static quad_t ${name}[${quads.length}] = {\n${inits.join(',\n')}\n};`;
}

function emitLines(prefix, lines, blocks) {
  if (!lines.length) return {};
  const linesName = `${prefix}_lines`;
  blocks.push(`static const mesh_line_t ${linesName}[] = {\n` +
    lines.map(l => `    { ${l.a - 1}u, ${l.b - 1}u, ${l.colour}u, 0u }`).join(',\n') + '\n};');
  return { linesName, lineCount: lines.length };
}

/* One record per face, so the per-face lookup uses one base: three words
 * per triangle, four per quad (see FACE_LINE_* in meshes.h). */
function emitFaceLines(prefix, records, blocks, kind = 'face') {
  if (!records.length) return {};
  const name = `${prefix}_${kind}_lines`;
  const hex = word => `0x${word.toString(16).padStart(8, '0')}u`;
  blocks.push(`static const unsigned int ${name}[] = {\n` +
    records.map(words => `    ${words.map(hex).join(', ')}`).join(',\n') + '\n};');
  return { [`${kind}LinesName`]: name };
}

/* Quad array, quad face lines and their asset fields. */
function emitQuads(prefix, mesh, blocks) {
  if (!mesh.quads.length) return { quadCount: 0 };
  blocks.push(emitQuadsArray(`${prefix}_quads`, mesh.quads, mesh.normals));
  return { quadsName: `${prefix}_quads`, quadCount: mesh.quads.length,
    ...emitFaceLines(prefix, mesh.quadLines, blocks, 'quad') };
}

function assetInitializer(e, lodRef) {
  return `{ ${e.vertsName}, ${e.vertCount}, ${e.facesName}, ${e.faceCount}, ${e.radius}, ${e.laserRadiusSquared}, ${lodRef}, ${e.dotColour}, ${e.rollMax}, ${e.pitchMax}, ${e.fireInterval}, ${e.weapon}, ${e.fireRangeShift}, ${e.speedShift}, ${e.partCount || 1}, ${e.partsName || 'NULL'}, ${e.planesName || 'NULL'}, ${e.ordersName || 'NULL'}, ${e.planeCount || 0}, ${e.linesName || 'NULL'}, ${e.lineCount || 0}, ${e.faceLinesName || 'NULL'}, ${e.quadsName || 'NULL'}, ${e.quadCount || 0}, ${e.quadLinesName || 'NULL'} }`;
}

function emitParts(prefix, mesh, blocks) {
  if (!mesh.parts.length) return {};
  const partsName = `${prefix}_parts`, planesName = `${prefix}_planes`;
  const ordersName = `${prefix}_part_orders`;
  blocks.push(`static const mesh_part_t ${partsName}[] = {\n` +
    mesh.parts.map(p => `    { ${p.firstFace}u, ${p.faceCount}u, ${p.firstLine || 0}u, ${p.lineCount || 0}u, ${p.firstQuad}u, ${p.quadCount}u }`).join(',\n') + '\n};');
  if (mesh.planes.length) blocks.push(`static const mesh_plane_t ${planesName}[] = {\n` +
    mesh.planes.map(p => `    { { ${p.normal.x}, ${p.normal.y}, ${p.normal.z} }, ${p.distance} }`).join(',\n') + '\n};');
  blocks.push(`static const unsigned char ${ordersName}[] = {\n` +
    mesh.orders.map(order => `    ${order.join(', ')}`).join(',\n') + '\n};');
  return { partsName, planesName: mesh.planes.length ? planesName : 'NULL', ordersName, partCount: mesh.parts.length,
    planeCount: mesh.planes.length };
}

/* LOD assets share the parent's radii and ship attributes so gameplay reads
 * are identical whichever asset a pointer lands on; only render_model swaps meshes. */
function emitLodAsset(e) {
  return `static const mesh_asset_t ${e.lodAssetName} = ${assetInitializer(e.lod, 'NULL')};`;
}

function emitMeshTable(entries) {
  const rows = entries.map(
    (e) =>
      `    ${assetInitializer(e, e.lod ? `&${e.lodAssetName}` : 'NULL')} /* ${e.enumName} */`
  );
  return `const mesh_asset_t g_mesh_assets[MESH_COUNT] = {\n${rows.join(',\n')}\n};`;
}

function main(meshes = MESHES, output = defaultOut) {
  const tableEntries = [];
  const blocks = [];

  blocks.push(
    '/* Auto-generated by Scripts/convert-to-fixed-point.js — do not edit. */',
    '#include <stddef.h>',
    '#include "meshes.h"',
    ''
  );

  for (const config of meshes) {
    const mesh = { ...config };
    const override = process.env[`SPACECHASE_${mesh.enumName}`];
    const custom = mesh.input.replace(/\.obj$/i, '.scmesh.json');
    if (override) mesh.input = path.resolve(override);
    else if (custom !== mesh.input && fs.existsSync(custom)) mesh.input = custom;
    if (!fs.existsSync(mesh.input)) {
      throw new Error(`Missing input mesh: ${mesh.input}`);
    }
    const parsed = parseMesh(mesh.input, mesh.scaleModifier, mesh.lineColours);
    const { vertices, normals, faces, radiusFixed } = parsed;
    const vp = `${mesh.varPrefix}_verts`;
    const fp = `${mesh.varPrefix}_faces`;
    const laserRadius = Math.floor(radiusFixed / 256);
    /* The runtime squares two signed 8.8 coordinates after axis rejection. */
    if (laserRadius < 1 || laserRadius > 32767) {
      throw new Error(`${mesh.enumName}: laser radius must be in [1/256, 128) units`);
    }

    blocks.push(`/* ${mesh.enumName} <= ${path.basename(mesh.input)} */`);
    blocks.push(emitV3dArray(vp, vertices));
    if (faces.length) blocks.push(emitFacesArray(fp, faces, normals));
    const lineFields = emitLines(mesh.varPrefix, parsed.lines, blocks);
    blocks.push('');

    const entry = {
      enumName: mesh.enumName,
      vertsName: vp,
      vertCount: vertices.length,
      facesName: faces.length ? fp : 'NULL',
      ...lineFields,
      ...emitFaceLines(mesh.varPrefix, parsed.faceLines, blocks),
      ...emitQuads(mesh.varPrefix, parsed, blocks),
      faceCount: faces.length,
      radius: radiusFixed,
      laserRadiusSquared: laserRadius * laserRadius,
      dotColour: mesh.dotColour != null ? mesh.dotColour : 0,
      rollMax: mesh.rollMax || 0,
      pitchMax: mesh.pitchMax || 0,
      fireInterval: mesh.fireInterval || 0,
      weapon: mesh.weapon || 'SHIP_WEAPON_NONE',
      fireRangeShift: mesh.fireRangeShift || 24,
      speedShift: mesh.speedShift || 0,
      lod: null,
      lodAssetName: `${mesh.varPrefix}_lod_asset`,
      ...emitParts(mesh.varPrefix, parsed, blocks),
    };

    console.log(
      `${mesh.enumName}: ${vertices.length} verts, ${normals.length} normals, ${faces.length} triangles, ${parsed.quads.length} quads (${parsed.mergedQuads} merged pairs), ${parsed.lines.length} loose lines, ${parsed.attachedLineCount} attached lines (${parsed.sharedLineCount} shared), ${entry.partCount || 1} parts, ${entry.planeCount || 0} planes, radius ${radiusFixed}`
    );

    if (mesh.lod) {
      const customLod = mesh.lod.replace(/\.obj$/i, '.scmesh.json');
      const lodInput = fs.existsSync(customLod) ? customLod : mesh.lod;
      if (!fs.existsSync(lodInput)) throw new Error(`Missing LOD mesh: ${lodInput}`);
      const lod = parseMesh(lodInput, mesh.scaleModifier, mesh.lineColours);
      if (lod.parts.length)
        throw new Error(`${mesh.lod}: LOD meshes must contain one nonempty OBJ object`);
      const lvp = `${mesh.varPrefix}_lod_verts`;
      const lfp = `${mesh.varPrefix}_lod_faces`;
      blocks.push(`/* ${mesh.enumName} LOD <= ${path.basename(lodInput)} */`);
      blocks.push(emitV3dArray(lvp, lod.vertices));
      if (lod.faces.length) blocks.push(emitFacesArray(lfp, lod.faces, lod.normals));
      const lodLineFields = emitLines(`${mesh.varPrefix}_lod`, lod.lines, blocks);
      blocks.push('');
      entry.lod = {
        vertsName: lvp,
        vertCount: lod.vertices.length,
        facesName: lod.faces.length ? lfp : 'NULL',
        ...lodLineFields,
        ...emitFaceLines(`${mesh.varPrefix}_lod`, lod.faceLines, blocks),
        ...emitQuads(`${mesh.varPrefix}_lod`, lod, blocks),
        faceCount: lod.faces.length,
        radius: radiusFixed,
        laserRadiusSquared: laserRadius * laserRadius,
        dotColour: entry.dotColour,
        rollMax: entry.rollMax,
        pitchMax: entry.pitchMax,
        fireInterval: entry.fireInterval,
        weapon: entry.weapon,
        fireRangeShift: entry.fireRangeShift,
        speedShift: entry.speedShift,
      };
      console.log(
        `${mesh.enumName} LOD: ${lod.vertices.length} verts, ${lod.faces.length} triangles, ${lod.quads.length} quads (${lod.mergedQuads} merged pairs)`
      );
    }

    tableEntries.push(entry);
  }

  for (const e of tableEntries) {
    if (e.lod) blocks.push(emitLodAsset(e));
  }
  blocks.push('');
  blocks.push(emitMeshTable(tableEntries));
  blocks.push('');

  fs.mkdirSync(path.dirname(output), { recursive: true });
  fs.writeFileSync(output, blocks.join('\n'), 'utf-8');
  console.log('Wrote', output);
}

function parseArgs(args) {
  if (args.length > 1 || (args.length && args[0].startsWith('-')))
    throw new Error('Usage: node convert-to-fixed-point.js [output.c]');
  return args.length ? path.resolve(args[0]) : defaultOut;
}

if (require.main === module) main(MESHES, parseArgs(process.argv.slice(2)));
module.exports = { parseObj, parseMesh, main, parseArgs };
