"""Install this file as a Blender add-on, or run it in Blender's Text Editor."""
bl_info = {
    "name": "SpaceChase Mesh Tools",
    "author": "SpaceChase",
    "version": (1, 1, 0),
    "blender": (4, 2, 0),
    "location": "View3D > Sidebar > SpaceChase; File > Import/Export",
    "description": "Edit game lines and import/export .scmesh.json assets",
    "category": "Import-Export",
}

import json
import math
from pathlib import Path
import re

import bpy
import bmesh
from bpy.props import BoolProperty, IntProperty, StringProperty
from bpy_extras.io_utils import ExportHelper, ImportHelper
from mathutils import Vector

DRAW_ATTRIBUTE = "sc_draw_line"
COLOUR_ATTRIBUTE = "sc_line_colour"
MAX_VERTS = 64
MAX_LINES = 256

# Embedded from Scripts/palette.hex so the single-file add-on also works when
# installed outside the repository. The Blender import test checks this copy.
PALETTE_HEX = """
000000 111111 222222 333333 440000 551111 662222 773333 000044 111155 222266 333377 440044 551155 662266 773377
880000 991111 AA2222 BB3333 CC0000 DD1111 EE2222 FF3333 880044 991155 AA2266 BB3377 CC0044 DD1155 EE2266 FF3377
004400 115511 226622 337733 444400 555511 666622 777733 004444 115555 226666 337777 444444 555555 666666 777777
884400 995511 AA6622 BB7733 CC4400 DD5511 EE6622 FF7733 884444 995555 AA6666 BB7777 CC4444 DD5555 EE6666 FF7777
008800 119911 22AA22 33BB33 448800 559911 66AA22 77BB33 008844 119955 22AA66 33BB77 448844 559955 66AA66 77BB77
888800 999911 AAAA22 BBBB33 CC8800 DD9911 EEAA22 FFBB33 888844 999955 AAAA66 BBBB77 CC8844 DD9955 EEAA66 FFBB77
00CC00 11DD11 22EE22 33FF33 44CC00 55DD11 66EE22 77FF33 00CC44 11DD55 22EE66 33FF77 44CC44 55DD55 66EE66 77FF77
88CC00 99DD11 AAEE22 BBFF33 CCCC00 DDDD11 EEEE22 FFFF33 88CC44 99DD55 AAEE66 BBFF77 CCCC44 DDDD55 EEEE66 FFFF77
000088 111199 2222AA 3333BB 440088 551199 6622AA 7733BB 0000CC 1111DD 2222EE 3333FF 4400CC 5511DD 6622EE 7733FF
880088 991199 AA22AA BB33BB CC0088 DD1199 EE22AA FF33BB 8800CC 9911DD AA22EE BB33FF CC00CC DD11DD EE22EE FF33FF
004488 115599 2266AA 3377BB 444488 555599 6666AA 7777BB 0044CC 1155DD 2266EE 3377FF 4444CC 5555DD 6666EE 7777FF
884488 995599 AA66AA BB77BB CC4488 DD5599 EE66AA FF77BB 8844CC 9955DD AA66EE BB77FF CC44CC DD55DD EE66EE FF77FF
008888 119999 22AAAA 33BBBB 448888 559999 66AAAA 77BBBB 0088CC 1199DD 22AAEE 33BBFF 4488CC 5599DD 66AAEE 77BBFF
888888 999999 AAAAAA BBBBBB CC8888 DD9999 EEAAAA FFBBBB 8888CC 9999DD AAAAEE BBBBFF CC88CC DD99DD EEAAEE FFBBFF
00CC88 11DD99 22EEAA 33FFBB 44CC88 55DD99 66EEAA 77FFBB 00CCCC 11DDDD 22EEEE 33FFFF 44CCCC 55DDDD 66EEEE 77FFFF
88CC88 99DD99 AAEEAA BBFFBB CCCC88 DDDD99 EEEEAA FFFFBB 88CCCC 99DDDD AAEEEE BBFFFF CCCCCC DDDDDD EEEEEE FFFFFF
""".split()


def quad_ok(points):
    """Allow bent authored quads with convex winding about the (0, 2, 3)
    normal, as Scripts/mesh-input.js checks; returns the unit normal."""
    a, b, c, d = (Vector(p) for p in points)
    normal = (c - a).cross(d - a)
    if normal.length_squared < 1e-16:
        return None
    normal.normalize()
    ring = (a, b, c, d)
    for k in range(4):
        e1, e2 = ring[(k + 1) % 4] - ring[k], ring[(k + 2) % 4] - ring[(k + 1) % 4]
        # A margin keeps straight corners out after 16.16 rounding.
        if e1.cross(e2).dot(normal) <= 1e-3 * e1.length * e2.length:
            return None
    return normal


def validate_import(data):
    """Validate the whole file before creating any Blender data blocks."""
    if (not isinstance(data, dict) or type(data.get('version')) is not int or
            data['version'] != 1 or data.get('coordinate_system') != 'spacechase-y-up'):
        raise ValueError('Expected version 1 and coordinate_system "spacechase-y-up"')
    parts = data.get('parts')
    if not isinstance(parts, list) or not parts:
        raise ValueError('parts must be a nonempty array')
    names, warnings = set(), []
    total_verts = total_lines = 0

    def vector(value):
        return (isinstance(value, list) and len(value) == 3 and
                all(type(v) in (int, float) and math.isfinite(v) and abs(v) <= 3.4e38 for v in value))

    def colour(value):
        return type(value) is int and 0 <= value <= 255

    for part in parts:
        if not isinstance(part, dict):
            raise ValueError('Each part must be an object')
        name = part.get('name')
        if not isinstance(name, str) or not name.strip() or '\0' in name or name in names:
            raise ValueError('Part names must be nonempty, unique and contain no NUL characters')
        names.add(name)
        if any(not isinstance(part.get(k), list) for k in ('vertices', 'triangles', 'lines')):
            raise ValueError(f'{name}: vertices, triangles and lines arrays are required')
        vertices = part['vertices']
        if not vertices or not all(vector(v) for v in vertices):
            raise ValueError(f'{name}: invalid or nonfinite vertices')
        quads = part.get('quads', [])
        if not isinstance(quads, list):
            raise ValueError(f'{name}: quads must be an array')
        if not part['triangles'] and not quads and not part['lines']:
            raise ValueError(f'{name}: no triangles, quads or lines')
        total_verts += len(vertices)
        total_lines += len(part['lines'])
        if total_verts > MAX_VERTS or total_lines > MAX_LINES:
            raise ValueError(f'Asset exceeds {MAX_VERTS} vertices/{MAX_LINES} lines')

        def indices(primitive, count):
            ids = primitive.get('vertices') if isinstance(primitive, dict) else None
            if (not isinstance(ids, list) or len(ids) != count or
                    any(type(i) is not int or not 0 <= i < len(vertices) for i in ids) or
                    len(set(ids)) != count):
                raise ValueError(f'{name}: invalid or repeated primitive vertex indices')
            return ids

        faces, edges = set(), {}
        recalculated = False
        for triangle in part['triangles']:
            ids = indices(triangle, 3)
            key = tuple(sorted(ids))
            if key in faces:
                raise ValueError(f'{name}: duplicate triangle cannot be imported as editable Blender faces')
            faces.add(key)
            if not colour(triangle.get('material')):
                raise ValueError(f'{name}: triangle material must be an integer in 0..255')
            normal = triangle.get('normal')
            if not vector(normal) or abs(math.hypot(*normal) - 1) > 0.002:
                raise ValueError(f'{name}: triangle normal must be a unit vector')
            a, b, c = (Vector(vertices[i]) for i in ids)
            geometric = (b - a).cross(c - a)
            if not math.isfinite(geometric.length_squared) or geometric.length_squared < 1e-16:
                raise ValueError(f'{name}: degenerate triangle; remove zero-area faces')
            geometric.normalize()
            recalculated |= any(abs(geometric[i] - normal[i]) > 0.002 for i in range(3))
        for quad in quads:
            ids = indices(quad, 4)
            key = tuple(sorted(ids))
            if key in faces:
                raise ValueError(f'{name}: duplicate quad cannot be imported as editable Blender faces')
            faces.add(key)
            if not colour(quad.get('material')):
                raise ValueError(f'{name}: quad material must be an integer in 0..255')
            normal = quad.get('normal')
            if not vector(normal) or abs(math.hypot(*normal) - 1) > 0.002:
                raise ValueError(f'{name}: quad normal must be a unit vector')
            geometric = quad_ok([vertices[i] for i in ids])
            if geometric is None:
                raise ValueError(f'{name}: quad must have convex winding')
            recalculated |= any(abs(geometric[i] - normal[i]) > 0.002 for i in range(3))
        if recalculated:
            warnings.append(f'{name}: custom normals differ from face winding; export recalculates flat normals')
        for line in part['lines']:
            key = tuple(sorted(indices(line, 2)))
            if not colour(line.get('colour')):
                raise ValueError(f'{name}: line colour must be an integer in 0..255')
            if key in edges:
                if edges[key] != line['colour']:
                    raise ValueError(f'{name}: duplicate line edge has conflicting colours')
                warnings.append(f'{name}: duplicate line {key} coalesced into one Blender edge')
            edges[key] = line['colour']
    return warnings


def import_mesh(filepath, context):
    """Restore editable triangle/quad meshes and shared/loose edge attributes.

    Create a new collection; never replace existing scene objects/materials.
    The inverse axis conversion is game XYZ -> Blender X,-Z,Y.
    """
    if context.mode != 'OBJECT':
        raise ValueError('Switch to Object Mode before importing a mesh')
    with open(filepath, encoding='utf8') as source:
        data = json.load(source)
    warnings = validate_import(data)
    meshes, objects, materials = [], [], []
    collection = None
    try:
        for part in data['parts']:
            name = part['name']
            mesh = bpy.data.meshes.new(name)
            meshes.append(mesh)
            primitives = part['triangles'] + part.get('quads', [])
            polygons = [p['vertices'] for p in primitives]
            surface = {tuple(sorted((v[i], v[(i + 1) % len(v)]))) for v in polygons for i in range(len(v))}
            marked = {tuple(sorted(line['vertices'])): line['colour'] for line in part['lines']}
            mesh.from_pydata([(x, -z, y) for x, y, z in part['vertices']],
                             [edge for edge in marked if edge not in surface], polygons)
            if mesh.validate():
                raise ValueError(f'{name}: Blender repaired invalid geometry; import cancelled')
            mesh.update()
            # Each surface line marks its existing edge: no duplicate vertices
            # or loose overlays, preserving offline face associations.
            draw = mesh.attributes.new(DRAW_ATTRIBUTE, 'INT', 'EDGE')
            colours = mesh.attributes.new(COLOUR_ATTRIBUTE, 'INT', 'EDGE')
            found = set()
            for edge in mesh.edges:
                key = tuple(sorted(edge.vertices))
                if key in marked:
                    draw.data[edge.index].value = 1
                    colours.data[edge.index].value = marked[key]
                    found.add(key)
            if found != marked.keys():
                raise ValueError(f'{name}: Blender could not restore all marked edges')
            # Include line colours in the slots so the active-material picker
            # is useful even on line-only objects. Slot order never encodes IDs.
            palette = sorted({t['material'] for t in primitives} | set(marked.values()))
            slots = {index: slot for slot, index in enumerate(palette)}
            for index in palette:
                material = bpy.data.materials.get(f'{index:03d}')
                if material is None:
                    material = bpy.data.materials.new(f'{index:03d}')
                    materials.append(material)
                    rgb = [int(PALETTE_HEX[index][i:i + 2], 16) / 255 for i in (0, 2, 4)]
                    linear = [c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in rgb]
                    material.diffuse_color = (*linear, 1.0)
                    material.use_nodes = True
                    bsdf = material.node_tree.nodes.get('Principled BSDF')
                    bsdf.inputs['Base Color'].default_value = (*linear, 1.0)
                mesh.materials.append(material)
            for polygon, primitive in zip(mesh.polygons, primitives):
                polygon.material_index = slots[primitive['material']]
                polygon.use_smooth = False
            obj = bpy.data.objects.new(name, mesh)
            objects.append(obj)
            if obj.name != name:
                warnings.append(f'{name}: imported as {obj.name}; existing objects are unchanged')
        filename = Path(filepath).name
        name = filename[:-len('.scmesh.json')] if filename.lower().endswith('.scmesh.json') else Path(filepath).stem
        collection = bpy.data.collections.new(name)
        context.scene.collection.children.link(collection)
        for obj in objects:
            collection.objects.link(obj)
    except Exception:
        for obj in objects:
            bpy.data.objects.remove(obj, do_unlink=True)
        for mesh in meshes:
            bpy.data.meshes.remove(mesh)
        for material in materials:
            bpy.data.materials.remove(material)
        if collection:
            bpy.data.collections.remove(collection)
        raise
    for obj in context.selected_objects:
        obj.select_set(False)
    for obj in objects:
        obj.select_set(True)
    context.view_layer.objects.active = objects[0]
    return objects, warnings


class SC_OT_import(bpy.types.Operator, ImportHelper):
    bl_idname = "import_scene.spacechase_mesh"
    bl_label = "Import SpaceChase Mesh"
    bl_options = {'REGISTER', 'UNDO'}
    filename_ext = ".scmesh.json"
    filter_glob: StringProperty(default="*.scmesh.json", options={'HIDDEN'})

    @classmethod
    def poll(cls, context):
        return context.mode == 'OBJECT'

    def execute(self, context):
        try:
            objects, warnings = import_mesh(self.filepath, context)
        except (ValueError, OSError, RuntimeError, OverflowError) as error:
            self.report({'ERROR'}, str(error))
            return {'CANCELLED'}
        for warning in warnings:
            self.report({'WARNING'}, warning)
        self.report({'INFO'}, f'Imported {len(objects)} editable mesh parts')
        return {'FINISHED'}


def palette_index(material):
    """Resolve palette identity, never the reorderable material slot number."""
    match = re.fullmatch(r"(\d{1,3})(?:\.\d+)?", material.name if material else "")
    if not match or int(match[1]) > 255:
        raise ValueError("Choose a palette material named 000..255 (Blender .001 suffixes are allowed)")
    return int(match[1])


def edit_edges(context, action, colour=0):
    objects = list(context.objects_in_mode_unique_data)
    changed = 0
    for obj in objects:
        if obj.type != 'MESH':
            continue
        bm = bmesh.from_edit_mesh(obj.data)
        # BMesh integer layers work in Edit Mode and persist as EDGE/INT attributes.
        draw = bm.edges.layers.int.get(DRAW_ATTRIBUTE)
        colours = bm.edges.layers.int.get(COLOUR_ATTRIBUTE)
        if action == 'assign':
            draw = draw or bm.edges.layers.int.new(DRAW_ATTRIBUTE)
            colours = colours or bm.edges.layers.int.new(COLOUR_ATTRIBUTE)
        if draw is None:
            continue
        for edge in bm.edges:
            if action == 'select':
                if edge[draw] and not edge.hide:
                    edge.select_set(True)
                    changed += 1
            elif edge.select:
                edge[draw] = 1 if action == 'assign' else 0
                if action == 'assign':
                    edge[colours] = colour
                changed += 1
        bm.select_flush_mode()
        bmesh.update_edit_mesh(obj.data, loop_triangles=False, destructive=False)
    return changed


class SC_OT_assign_lines(bpy.types.Operator):
    bl_idname = "spacechase.assign_lines"
    bl_label = "Assign Game Line"
    bl_options = {'REGISTER', 'UNDO'}
    from_material: BoolProperty(default=False)

    @classmethod
    def poll(cls, context):
        return context.mode == 'EDIT_MESH'

    def execute(self, context):
        try:
            colour = (palette_index(context.object.active_material) if self.from_material
                      else context.scene.sc_line_colour)
            count = edit_edges(context, 'assign', colour)
        except ValueError as error:
            self.report({'ERROR'}, str(error))
            return {'CANCELLED'}
        self.report({'INFO'}, f"Assigned palette {colour:03d} to {count} edges")
        return {'FINISHED'}


class SC_OT_clear_lines(bpy.types.Operator):
    bl_idname = "spacechase.clear_lines"
    bl_label = "Clear Game Line"
    bl_options = {'REGISTER', 'UNDO'}

    @classmethod
    def poll(cls, context):
        return context.mode == 'EDIT_MESH'

    def execute(self, context):
        edit_edges(context, 'clear')
        return {'FINISHED'}


class SC_OT_select_lines(bpy.types.Operator):
    bl_idname = "spacechase.select_lines"
    bl_label = "Select Game Lines"
    bl_options = {'REGISTER', 'UNDO'}

    @classmethod
    def poll(cls, context):
        return context.mode == 'EDIT_MESH'

    def execute(self, context):
        edit_edges(context, 'select')
        return {'FINISHED'}


def export_mesh(objects):
    """Pure export of selected base meshes. Returns data and actionable warnings.

    World origin is the asset origin. Blender XYZ -> game X,Z,-Y, matching
    OBJ -Z forward / Y up. Runtime scaling remains the converter's job.
    """
    parts, warnings = [], []
    total_verts = total_lines = 0
    for obj in sorted((obj for obj in objects if obj.type == 'MESH'), key=lambda o: o.name):
        if obj.modifiers:
            raise ValueError(f"{obj.name}: apply/remove modifiers before marking edges and exporting")
        obj.update_from_editmode()
        mesh = obj.data
        draw = mesh.attributes.get(DRAW_ATTRIBUTE)
        colours = mesh.attributes.get(COLOUR_ATTRIBUTE)
        for attribute in (draw, colours):
            if attribute and (attribute.domain != 'EDGE' or attribute.data_type != 'INT'):
                raise ValueError(f"{obj.name}: {attribute.name} must be an EDGE/INT attribute")
        marked = [edge for edge in mesh.edges if draw and draw.data[edge.index].value]
        if marked and colours is None:
            raise ValueError(f"{obj.name}: marked lines have no {COLOUR_ATTRIBUTE} attribute")
        face_edges = {tuple(sorted(pair)) for poly in mesh.polygons for pair in poly.edge_keys}
        unmarked_loose = sum(tuple(sorted(edge.vertices)) not in face_edges and
                             not (draw and draw.data[edge.index].value) for edge in mesh.edges)
        if unmarked_loose:
            warnings.append(f"{obj.name}: {unmarked_loose} unmarked loose edges omitted; use Assign Game Line")
        if not mesh.polygons and not marked:
            continue
        mesh.calc_loop_triangles()
        used = sorted({i for tri in mesh.loop_triangles for i in tri.vertices} |
                      {i for edge in marked for i in edge.vertices})
        remap = {old: new for new, old in enumerate(used)}
        vertices = []
        for index in used:
            p = obj.matrix_world @ mesh.vertices[index].co
            xyz = [float(p.x), float(p.z), float(-p.y)]
            if not all(math.isfinite(c) for c in xyz):
                raise ValueError(f"{obj.name}: nonfinite vertex")
            vertices.append([0.0 if abs(c) < 0.00000005 else round(c, 7) for c in xyz])
        mirrored = obj.matrix_world.to_3x3().determinant() < 0

        def material_of(polygon_index):
            slot = mesh.polygons[polygon_index].material_index
            material = mesh.materials[slot] if slot < len(mesh.materials) else None
            return palette_index(material) if material else 0

        # Preserve authored convex 4-gons in loop order, including bent faces;
        # the runtime fills each in one pass. Other polygons stay triangles.
        quads, quad_polygons = [], set()
        for polygon in mesh.polygons:
            if polygon.loop_total != 4:
                continue
            indices = [remap[mesh.loops[i].vertex_index] for i in polygon.loop_indices]
            if mirrored:
                indices[1], indices[3] = indices[3], indices[1]
            normal = quad_ok([vertices[i] for i in indices])
            if normal is None:
                continue
            quad_polygons.add(polygon.index)
            quads.append({"vertices": indices, "normal": [round(v, 7) for v in normal],
                          "material": material_of(polygon.index)})
        triangles = []
        for tri in mesh.loop_triangles:
            if tri.polygon_index in quad_polygons:
                continue
            indices = [remap[i] for i in tri.vertices]
            if mirrored:
                indices[1], indices[2] = indices[2], indices[1]
            a, b, c = (Vector(vertices[i]) for i in indices)
            normal = (b - a).cross(c - a)
            if normal.length_squared < 1e-16:
                raise ValueError(f"{obj.name}: degenerate triangle; remove zero-area faces")
            normal.normalize()
            triangles.append({"vertices": indices, "normal": [round(v, 7) for v in normal],
                              "material": material_of(tri.polygon_index)})
        lines = []
        for edge in marked:
            colour = colours.data[edge.index].value
            if not 0 <= colour <= 255:
                raise ValueError(f"{obj.name}: edge {edge.index} palette index outside 0..255")
            lines.append({"vertices": [remap[i] for i in edge.vertices], "colour": colour})
        part = {"name": obj.name, "vertices": vertices, "triangles": triangles, "lines": lines}
        if quads:
            part["quads"] = quads
        parts.append(part)
        total_verts += len(vertices)
        total_lines += len(lines)
    if not parts:
        raise ValueError("Select mesh objects containing faces or marked game lines")
    if total_verts > MAX_VERTS or total_lines > MAX_LINES:
        raise ValueError(f"Asset has {total_verts} vertices/{total_lines} lines; limits are {MAX_VERTS}/{MAX_LINES}")
    return {"version": 1, "coordinate_system": "spacechase-y-up", "parts": parts}, warnings


def write_mesh(filepath, objects):
    data, warnings = export_mesh(objects)
    # Validate before opening the destination so errors preserve the prior asset.
    text = json.dumps(data, indent=2, allow_nan=False) + '\n'
    with open(filepath, 'w', encoding='utf8', newline='\n') as output:
        output.write(text)
    return data, warnings


class SC_OT_export(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.spacechase_mesh"
    bl_label = "Export SpaceChase Mesh"
    filename_ext = ".scmesh.json"
    filter_glob: StringProperty(default="*.scmesh.json", options={'HIDDEN'})

    def execute(self, context):
        try:
            data, warnings = write_mesh(self.filepath, context.selected_objects)
        except (ValueError, OSError) as error:
            self.report({'ERROR'}, str(error))
            return {'CANCELLED'}
        for warning in warnings:
            self.report({'WARNING'}, warning)
        count = sum(len(p['lines']) for p in data['parts'])
        self.report({'INFO'}, f"Exported {len(data['parts'])} parts, {count} lines")
        return {'FINISHED'}


class SC_PT_lines(bpy.types.Panel):
    bl_label = "SpaceChase Lines"
    bl_idname = "SC_PT_lines"
    bl_space_type = 'VIEW_3D'
    bl_region_type = 'UI'
    bl_category = "SpaceChase"

    def draw(self, context):
        layout = self.layout
        layout.label(text="Select edges in Edit Mode")
        layout.prop(context.scene, 'sc_line_colour')
        layout.operator('spacechase.assign_lines')
        op = layout.operator('spacechase.assign_lines', text="Assign Active Palette Material")
        op.from_material = True
        row = layout.row(align=True)
        row.operator('spacechase.clear_lines', text="Clear")
        row.operator('spacechase.select_lines', text="Select Marked")
        layout.separator()
        layout.operator('import_scene.spacechase_mesh', text="Import Mesh")
        layout.operator('export_scene.spacechase_mesh', text="Export Selected Meshes")


def export_menu(self, context):
    self.layout.operator(SC_OT_export.bl_idname, text="SpaceChase Mesh (.scmesh.json)")


def import_menu(self, context):
    self.layout.operator(SC_OT_import.bl_idname, text="SpaceChase Mesh (.scmesh.json)")


CLASSES = (SC_OT_assign_lines, SC_OT_clear_lines, SC_OT_select_lines, SC_OT_import, SC_OT_export, SC_PT_lines)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.Scene.sc_line_colour = IntProperty(name="Palette Index", default=151, min=0, max=255)
    bpy.types.TOPBAR_MT_file_export.append(export_menu)
    bpy.types.TOPBAR_MT_file_import.append(import_menu)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(import_menu)
    bpy.types.TOPBAR_MT_file_export.remove(export_menu)
    del bpy.types.Scene.sc_line_colour
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)


if __name__ == '__main__':
    register()
