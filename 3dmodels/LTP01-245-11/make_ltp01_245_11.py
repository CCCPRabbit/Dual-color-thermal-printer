# -*- coding: utf-8 -*-
"""
Seiko LTP01-245-11 thermal printer mechanism - simplified 3D model.

Run with FreeCAD's command-line interpreter (no separate Python needed):
    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" make_ltp01_245_11.py
Writes LTP01-245-11.step (MCAD) and LTP01-245-11.wrl (KiCad colour render)
next to this script.

Source: Seiko "LTP01-245-11/12/18 Thermal Printer Mechanism Technical Reference",
Fig. 6-1 (positioning/securing) and Fig. 7-1/7-2 (external dimensions).
Dimensions marked (D) are taken from the drawing labels; everything else was
scaled off the drawing (about +/-0.3 mm) or simplified. Internal parts (gear
train, sensors, springs) are not modelled.

Coordinate system (mm):
    origin = left / front / bottom corner of the envelope
    +X = across the paper (motor + gear housing on the right, X 0..69.8 (D))
    +Y = towards the back (platen at the front, FPC leaves at the back, Y 0..32.7 (D))
    +Z = up, bottom = mounting face, paper leaves through the top (Z 0..15.3 (D))
"""
import os
import FreeCAD as App
import Part
from FreeCAD import Vector as V

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "LTP01-245-11"

# ---------------------------------------------------------------- key dimensions
W, D, H = 69.8, 32.7, 15.3            # (D) envelope
PLATEN_Y, PLATEN_Z = 5.8, 10.7        # (D) 5.8 from front, 10.7 from bottom face
PLATEN_D = 8.0                        # (D) rubber diameter
PLATEN_SHAFT_D = 3.4                  # (D)
PLATEN_UNIT_L = 65.65                 # (D) shaft end to end
GEAR_D = 7.6                          # (D)
BEARING_D = 4.2                       # (D)
RUBBER_X0, RUBBER_X1 = 12.7, 64.0     # scaled, centred on the 58.2 paper path
HOUSING_X = 7.8                       # left gear housing width (scaled)
HEAD_SECTION_Y = 16.6                 # depth of the head/platen section (scaled)
MOTOR_D, MOTOR_X0, MOTOR_X1 = 14.3, HOUSING_X, 20.7
MOTOR_Y, MOTOR_Z = 25.3, 7.6

# holes (Fig. 6-1): positioning #1/#2 are 50.5 apart, screw holes A/B 62.2 apart,
# #2 -> A is 59.15, A/B line is 8.9 behind the #1/#2 line, rear hole 20.5 behind it.
POS_Y = 10.0
POS1 = (63.8 - 50.5, POS_Y, 2.0)              # #1, dia 2.0 +0.05/0
POS2 = (63.8, POS_Y, 2.1)                     # #2, dia 2.1 +0.05/0
SCREW_Y = POS_Y + 8.9
SCREW_L = (63.8 - 59.15, SCREW_Y, 2.3)        # M2 screw (left)
SCREW_R = (63.8 - 59.15 + 62.2, SCREW_Y, 2.5) # M2 screw (right), dia 2.5 +/-0.1
REAR_HOLE = (63.8 - 59.15, POS_Y + 20.5, 2.3)

# FPC (Fig. 7-2): 31 wide at the contact end, end 62.6 (D) behind the head line
FPC_END_Y = 10.0 + 62.6
FPC_T = 0.2
FPC_Z = 0.9
FPC_PINS, FPC_PITCH = 30, 1.0

# ---------------------------------------------------------------- colours (r,g,b)
STEEL = (0.72, 0.73, 0.76)
PLASTIC = (0.16, 0.16, 0.17)
RUBBER = (0.05, 0.05, 0.05)
WHITE = (0.92, 0.92, 0.88)
ALU = (0.82, 0.83, 0.85)
MOTOR = (0.78, 0.78, 0.80)
FPC_C = (0.86, 0.55, 0.12)
GOLD = (0.95, 0.76, 0.30)
STIFF = (0.70, 0.60, 0.40)

parts = []   # (name, shape, colour)


def add(name, shape, colour):
    parts.append((name, shape.removeSplitter() if hasattr(shape, "removeSplitter") else shape, colour))


def box(x0, y0, z0, x1, y1, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def cyl_x(x0, x1, y, z, d):
    return Part.makeCylinder(d / 2.0, x1 - x0, V(x0, y, z), V(1, 0, 0))


def hole_z(x, y, d, z0=-1.0, z1=H + 1.0):
    return Part.makeCylinder(d / 2.0, z1 - z0, V(x, y, z0), V(0, 0, 1))


def prism_z(pts, z0, z1):
    wire = Part.makePolygon([V(x, y, z0) for x, y in pts] + [V(pts[0][0], pts[0][1], z0)])
    return Part.Face(wire).extrude(V(0, 0, z1 - z0))


# ---------------------------------------------------------------- left gear housing
housing = box(0, 0, 0, HOUSING_X, D, H)
# round the two back vertical corners and the top-front edge a little
edges = [e for e in housing.Edges
         if abs(e.BoundBox.YMin - D) < 1e-6 and abs(e.BoundBox.YMax - D) < 1e-6 and e.BoundBox.ZLength > 1]
housing = housing.makeFillet(2.7, edges)                    # R2.7 (D)
# the screw hole at the rear (B in Fig. 6-1) sits on a low ledge at the back of the gear
# housing, so both set screws (A on the frame lug, B here) are the same M2 length
B_LEDGE_H = 1.0
housing = housing.cut(box(-1.0, REAR_HOLE[1] - 3.0, B_LEDGE_H, HOUSING_X + 1.0, D + 1.0, H + 1.0))
for (x, y, d) in (SCREW_L, REAR_HOLE):
    housing = housing.cut(hole_z(x, y, d))
# concave C (Fig. 6-1): recess in the front face that the case fixing hook reaches into,
# 57.95 from #2 (= 1.2 inside B), above a 2.3 high ledge the hook lip holds down
CONCAVE_C = (SCREW_L[0] + 1.2, 2.6, 2.4, 2.3)          # centre x, width, depth, ledge height
housing = housing.cut(box(CONCAVE_C[0] - CONCAVE_C[1] / 2, -1.0, CONCAVE_C[3],
                          CONCAVE_C[0] + CONCAVE_C[1] / 2, CONCAVE_C[2], 5.5))
add("GearHousing", housing, PLASTIC)

# ---------------------------------------------------------------- sheet-metal frame
T = 0.8
frame = box(HOUSING_X, 0.6, 0, W - 0.5, HEAD_SECTION_Y, T)                      # bottom plate
frame = frame.fuse(box(W - 0.5 - T, 0.6, 0, W - 0.5, HEAD_SECTION_Y, H - 0.6))  # right side wall
frame = frame.fuse(box(HOUSING_X, HEAD_SECTION_Y - T, 2.0, W - 0.5, HEAD_SECTION_Y, 11.0))  # rear wall
lug = prism_z([(W - 7.0, HEAD_SECTION_Y - 0.1), (W - 0.5, HEAD_SECTION_Y - 0.1),
               (W - 0.5, SCREW_Y + 1.6), (SCREW_R[0] - 1.6, SCREW_Y + 2.4),
               (W - 7.0, SCREW_Y + 1.0)], 0, T)
frame = frame.fuse(lug)
for (x, y, d) in (POS1, POS2, SCREW_R):
    frame = frame.cut(hole_z(x, y, d))
# platen slot in the right wall
frame = frame.cut(cyl_x(W - 3, W + 1, PLATEN_Y, PLATEN_Z, BEARING_D + 0.4))
# the slot leans 11 deg toward the front: the platen leaves along the arc of a holder
# hinged 11 deg below horizontal in front of the printer (Fig. 6-3)
slot = box(W - 3, PLATEN_Y - (BEARING_D + 0.4) / 2, PLATEN_Z, W + 1, PLATEN_Y + (BEARING_D + 0.4) / 2, H + 3)
slot.rotate(V(0, PLATEN_Y, PLATEN_Z), V(1, 0, 0), 11.0)
frame = frame.cut(slot)
add("Frame", frame, STEEL)

# ---------------------------------------------------------------- platen unit
x_shaft1 = W - 0.5 - 0.2                     # shaft end sits in the right wall slot
x_shaft0 = x_shaft1 - PLATEN_UNIT_L
add("PlatenShaft", cyl_x(x_shaft0, x_shaft1, PLATEN_Y, PLATEN_Z, PLATEN_SHAFT_D), STEEL)
add("PlatenRoller", cyl_x(RUBBER_X0, RUBBER_X1, PLATEN_Y, PLATEN_Z, PLATEN_D), RUBBER)
add("PlatenGear", cyl_x(x_shaft0 + 0.6, x_shaft0 + 3.0, PLATEN_Y, PLATEN_Z, GEAR_D), WHITE)
# bearing bush pokes out of the right wall: 69.3 (frame) vs 69.8 (D) overall
add("PlatenBearing", cyl_x(W - 0.5 - T - 1.2, W, PLATEN_Y, PLATEN_Z, BEARING_D), WHITE)

# ---------------------------------------------------------------- thermal head
head_y0 = PLATEN_Y + PLATEN_D / 2.0          # head touches the roller
add("HeadCeramic", box(RUBBER_X0 - 2.0, head_y0, 5.5, RUBBER_X1 + 2.0, head_y0 + 0.8, 14.2), WHITE)
add("HeadHeatsink", box(HOUSING_X + 1.0, head_y0 + 0.8, 1.2, W - 0.5 - T - 0.2, head_y0 + 2.6, 14.6), ALU)
# driver-IC encapsulation bumps on the ceramic (visual cue only)
for i in range(6):
    xc = RUBBER_X0 + 3.0 + i * (RUBBER_X1 - RUBBER_X0 - 6.0) / 5.0
    add("HeadIC%d" % (i + 1), box(xc - 2.0, head_y0 - 0.4, 6.0, xc + 2.0, head_y0, 7.6), RUBBER)

# ---------------------------------------------------------------- step motor
add("MotorCan", cyl_x(MOTOR_X0, MOTOR_X1 - 1.2, MOTOR_Y, MOTOR_Z, MOTOR_D), MOTOR)
add("MotorCap", cyl_x(MOTOR_X1 - 1.2, MOTOR_X1, MOTOR_Y, MOTOR_Z, MOTOR_D - 1.6), WHITE)
add("MotorBoss", cyl_x(MOTOR_X1, MOTOR_X1 + 0.6, MOTOR_Y, MOTOR_Z, 4.0), MOTOR)

# ---------------------------------------------------------------- FPC (laid flat, straight back)
fpc_x_mid = 38.4
fpc_outline = [
    (28.0, head_y0 + 1.0), (52.1, head_y0 + 1.0),       # narrow neck 24.1 wide
    (52.1, 52.7), (53.9, 65.6), (53.9, FPC_END_Y),      # taper to 31.0 wide end
    (22.9, FPC_END_Y), (22.9, 65.6), (28.0, 52.7),
]
add("FPC", prism_z(fpc_outline, FPC_Z, FPC_Z + FPC_T), FPC_C)
add("FPCStiffener", box(22.9, FPC_END_Y - 9.0, FPC_Z - 0.3, 53.9, FPC_END_Y, FPC_Z), STIFF)
pad_x0 = fpc_x_mid - (FPC_PINS - 1) * FPC_PITCH / 2.0
pads = None
for i in range(FPC_PINS):
    x = pad_x0 + i * FPC_PITCH
    p = box(x - 0.3, FPC_END_Y - 4.0, FPC_Z + FPC_T, x + 0.3, FPC_END_Y - 0.2, FPC_Z + FPC_T + 0.03)
    pads = p if pads is None else pads.fuse(p)
add("FPCContacts", pads, GOLD)

# ---------------------------------------------------------------- orientation
# Everything above is laid out in the drawing's X (Fig. 7-2, third-angle,
# motor at drawing-left). The drawing shows the paper leaving through the
# drawing-bottom face; we put that face on top (+Z). Flipping Z alone would
# mirror the part, so X is flipped too (= 180 deg rotation about Y):
# seen from the front with paper coming out of the top, the motor is on the right.
parts = [(n, s.mirror(V(W / 2.0, 0, 0), V(1, 0, 0)), c) for n, s, c in parts]

# ---------------------------------------------------------------- export
doc = App.newDocument("LTP01")   # becomes the STEP assembly name
doc.Label = NAME
objs = []
for name, shape, col in parts:
    o = doc.addObject("Part::Feature", name)
    o.Shape = shape
    try:
        mat = o.ShapeMaterial
        mat.setAppearanceValue("DiffuseColor", "(%.3f, %.3f, %.3f, 1.0)" % col)
        o.ShapeMaterial = mat
    except Exception as exc:
        print("colour not set on", name, exc)
    objs.append(o)
doc.recompute()

import Import
step_path = os.path.join(HERE, NAME + ".step")
Import.export(objs, step_path)


def colour_step(path):
    """freecadcmd writes no colours, so add AP214 STYLED_ITEMs per part.
    Parts (and their solids) are written in the order they were added."""
    import re
    txt = open(path).read()
    names = re.findall(r"^#\d+ = PRODUCT\('([^']*)'", txt, re.M)[1:]   # [0] = assembly
    assert names == [p[0] for p in parts], (names, [p[0] for p in parts])
    breps = ["#" + n for n in re.findall(r"^#(\d+) = MANIFOLD_SOLID_BREP\(", txt, re.M)]
    assert len(breps) == sum(len(p[1].Solids) for p in parts), len(breps)
    ctx = re.search(r"^#\d+ = SHAPE_REPRESENTATION\('',\([^;]*?\),#(\d+)\);", txt, re.M | re.S).group(1)
    nid = max(int(n) for n in re.findall(r"^#(\d+) =", txt, re.M)) + 1
    ent, styled = [], []
    for name, shape, col in parts:
        solids, breps = breps[:len(shape.Solids)], breps[len(shape.Solids):]
        cid = nid
        ent += ["#%d = COLOUR_RGB('',%.3f,%.3f,%.3f);" % (cid, col[0], col[1], col[2]),
                "#%d = FILL_AREA_STYLE_COLOUR('',#%d);" % (cid + 1, cid),
                "#%d = FILL_AREA_STYLE('',(#%d));" % (cid + 2, cid + 1),
                "#%d = SURFACE_STYLE_FILL_AREA(#%d);" % (cid + 3, cid + 2),
                "#%d = SURFACE_SIDE_STYLE('',(#%d));" % (cid + 4, cid + 3),
                "#%d = SURFACE_STYLE_USAGE(.BOTH.,#%d);" % (cid + 5, cid + 4),
                "#%d = PRESENTATION_STYLE_ASSIGNMENT((#%d));" % (cid + 6, cid + 5)]
        nid += 7
        for s in solids:
            ent.append("#%d = STYLED_ITEM('color',(#%d),%s);" % (nid, cid + 6, s))
            styled.append("#%d" % nid)
            nid += 1
    ent.append("#%d = MECHANICAL_DESIGN_GEOMETRIC_PRESENTATION_REPRESENTATION('',(%s),#%s);"
               % (nid, ",".join(styled), ctx))
    i = txt.rfind("ENDSEC;")
    txt = txt[:i] + "\n".join(ent) + "\n" + txt[i:]
    open(path, "w").write(txt)


colour_step(step_path)


def write_wrl(path):
    """VRML 2.0 for KiCad (1 unit = 2.54 mm), one coloured mesh per part."""
    s = 1.0 / 2.54
    out = ["#VRML V2.0 utf8", "# %s - generated by make_ltp01_245_11.py" % NAME]
    for name, shape, col in parts:
        verts, tris = shape.tessellate(0.02)
        out.append("Shape { appearance Appearance { material Material {")
        out.append("  diffuseColor %.3f %.3f %.3f specularColor 0.2 0.2 0.2 shininess 0.3 } }" % col)
        out.append("  geometry IndexedFaceSet { creaseAngle 0.5 coord Coordinate { point [")
        out.append(",\n".join("%.4f %.4f %.4f" % (v.x * s, v.y * s, v.z * s) for v in verts))
        out.append("] } coordIndex [")
        out.append(",\n".join("%d,%d,%d,-1" % t for t in tris))
        out.append("] } }  # " + name)
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")


write_wrl(os.path.join(HERE, NAME + ".wrl"))

bb = Part.makeCompound([p[1] for p in parts]).BoundBox
print("BODY BBOX  X %.2f..%.2f  Y %.2f..%.2f  Z %.2f..%.2f" % (bb.XMin, bb.XMax, bb.YMin, bb.YMax, bb.ZMin, bb.ZMax))
for name, shape, col in parts:
    print("%-14s valid=%s solids=%d vol=%.1f" % (name, shape.isValid(), len(shape.Solids), shape.Volume))
print("WROTE", step_path)
