# -*- coding: utf-8 -*-
"""
3D-printable platen holder (door) and paper holder (base) for the Seiko LTP01-245-11.

Run with FreeCAD's command-line interpreter:
    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" make_ltp01_holders.py
Writes next to this script:
    LTP01_paper_holder.stl    base: printer mount + paper-roll bin + hinge ears
    LTP01_platen_holder.stl   door: holds the platen unit, swings open on the hinge
    LTP01_holders_assembly.step   both parts + the mechanism, closed (for checking)

Follows the "Outer case design guide" of the LTP01-245-11/12/18 Technical Reference:
    Fig. 6-1  printer secured with M2 screws at A/B, located by bosses (h 0.7) in #1/#2
    Fig. 6-2  platen holder: 58 (0/-0.2) wide, shaft seat dia 3.5 (+0.1), entry 2.9,
              22 deg paper guide, plastic only (no metal)
    Fig. 6-3  hinge axis 50..150 mm from the platen centre, 11 +/-0.5 deg below horizontal,
              platen centre 10.7 above the mounting face, 4.2 in front of #1/#2
    Fig. 6-4/6-6  paper enters at >= 22 deg from a roll in front, leaves at 60..90 deg
    Fig. 6-5  paper guide walls 59 (+0.2) apart, inner wall 4 (+0.1) outside of #1
Same coordinates as ../LTP01-245-11/LTP01-245-11.step (mm): origin = left/front/bottom
corner of the printer, +X across the paper (motor on the right), +Y to the back,
+Z up; the printer's mounting face is Z = 0. Door shown closed.

Not from the datasheet (choose to suit your case): roll diameter, hinge distance,
wall thicknesses, pin size. Print in PETG/PLA. Fit-check the platen snap first.
"""
import math
import os

import FreeCAD as App
import Mesh
import Part
from FreeCAD import Vector as V

HERE = os.path.dirname(os.path.abspath(__file__))
MECH_STEP = os.path.join(HERE, "..", "LTP01-245-11", "LTP01-245-11.step")

# ------------------------------------------------------------------ parameters
ROLL_D = 40.0          # largest paper roll (57.5 mm wide thermal roll)
HINGE_L = 75.0         # hinge axis distance from the platen centre, 50..150 (Fig. 6-3)
HINGE_ANGLE = 11.0     # deg below horizontal (Fig. 6-3)
PIN_HOLE = 3.2         # hinge hole for an M3 screw or a 3 mm pin
SCREW_PILOT = 1.7      # M2 self-tapping pilot hole
SEAT_D = 3.55          # platen shaft seat, dia 3.5 +0.1 (Fig. 6-2); shaft is dia 3.4
SNAP_NECK = 2.95       # entry width 2.9 +0.1 (Fig. 6-2)
LID_T = 2.4            # door shell thickness
WALL = 3.0             # base wall thickness
GAP = 0.3              # running clearance door <-> base

# ------------------------------------------------------------------ printer interface
# (mirrored-corrected mechanism model; see LTP01-245-11 make script)
W = 69.8
PLATEN = (5.8, 10.7)                 # (Y, Z) platen centre, Fig. 6-3: 10.7 +/-0.3
POS_Y = 10.0                         # #1/#2 line, 4.2 behind the platen centre
POS1 = (56.5, POS_Y, 2.0)            # #1 hole dia 2.0 -> boss dia 1.9
POS2 = (6.0, POS_Y, 2.1)             # #2 hole dia 2.1 -> boss dia 2.0
SCREWS = [(65.15, 18.9), (2.95, 18.9), (65.15, 30.5)]   # A, B, rear
INLET = (0.0, 3.3)                   # paper inlet (Y, Z), Fig. 7-2 "3.285"
HOLDER_MID = 31.55                   # platen rubber centre
# Fig. 6-5: guide walls 59 apart, centred on the paper path (inner wall ends up
# ~4.5 outside #1; the datasheet's 4 is within our hole-position estimate)
PAPER_X0, PAPER_X1 = HOLDER_MID - 29.5, HOLDER_MID + 29.5
ARM_T = 2.0
ARM_XS = [HOLDER_MID - 29.0, HOLDER_MID + 29.0 - ARM_T]   # 58 overall (Fig. 6-2)

IN_ANGLE = math.radians(22.0)
R = ROLL_D / 2.0

# ------------------------------------------------------------------ helpers


def prism_x(pts, x0, x1):
    """Polygon in the YZ plane extruded along X."""
    wire = Part.makePolygon([V(x0, y, z) for y, z in pts] + [V(x0, pts[0][0], pts[0][1])])
    return Part.Face(wire).extrude(V(x1 - x0, 0, 0))


def cyl_x(x0, x1, y, z, d):
    return Part.makeCylinder(d / 2.0, x1 - x0, V(x0, y, z), V(1, 0, 0))


def box(x0, y0, z0, x1, y1, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def line_z(y, through, angle):
    """Z of a line through `through` rising towards +Y at `angle`."""
    return through[1] + math.tan(angle) * (y - through[0])


# ------------------------------------------------------------------ layout
# paper roll: tangent to the 22 deg inlet line, its bottom running the paper to the inlet
ROLL_Y = -(R + 12.0)                                   # 12 mm between roll and printer
t = (ROLL_Y + R * math.sin(IN_ANGLE)) / math.cos(IN_ANGLE)
ROLL_Z = INLET[1] + t * math.sin(IN_ANGLE) + R * math.cos(IN_ANGLE)
TANGENT_Y = ROLL_Y + R * math.sin(IN_ANGLE)
BASE_Z = ROLL_Z - R - 1.0 - 2.5                        # bin floor 2.5 thick, 1 mm slack
BIN_FRONT = ROLL_Y - R - 1.0 - 2.0
a = math.radians(HINGE_ANGLE)
PIVOT = (PLATEN[0] - HINGE_L * math.cos(a), PLATEN[1] - HINGE_L * math.sin(a))
assert PIVOT[0] < BIN_FRONT - 6, "hinge too close: raise HINGE_L"

# ================================================================== paper holder (base)
base = box(PAPER_X0 - WALL, 0.0, BASE_Z, W + 1.5, 35.0, 0.0)          # printer seat
# bin: block between the guide walls, roll pocket and paper ramp cut out of it
bin_blk = box(PAPER_X0, BIN_FRONT, BASE_Z, PAPER_X1, 0.0, ROLL_Z)
bin_blk = bin_blk.cut(cyl_x(PAPER_X0 - 1, PAPER_X1 + 1, ROLL_Y, ROLL_Z, ROLL_D + 2.0))
ramp_off = 0.8                                          # paper rides 0.8 above the ramp
ramp = [(TANGENT_Y, line_z(TANGENT_Y, INLET, IN_ANGLE) - ramp_off),
        (0.5, line_z(0.5, INLET, IN_ANGLE) - ramp_off), (0.5, 60.0), (TANGENT_Y, 60.0)]
bin_blk = bin_blk.cut(prism_x(ramp, PAPER_X0 - 1, PAPER_X1 + 1))
base = base.fuse(bin_blk)
# paper guide walls (Fig. 6-5) and hinge ears
for x0, x1 in ((PAPER_X0 - WALL, PAPER_X0), (PAPER_X1, PAPER_X1 + WALL)):
    wall = box(x0, BIN_FRONT, BASE_Z, x1, 0.0, ROLL_Z + 2.0)
    ear = prism_x([(BIN_FRONT + 0.1, BASE_Z), (PIVOT[0], BASE_Z), (PIVOT[0], PIVOT[1]),
                   (BIN_FRONT + 0.1, PIVOT[1] + 6.0)], x0, x1)
    ear = ear.fuse(cyl_x(x0, x1, PIVOT[0], PIVOT[1], 9.0))
    base = base.fuse(wall).fuse(ear)
base = base.cut(cyl_x(PAPER_X0 - WALL - 1, PAPER_X1 + WALL + 1, PIVOT[0], PIVOT[1], PIN_HOLE))
# positioning bosses (h 0.7) and M2 pilot holes
for x, y, d in (POS1, POS2):
    base = base.fuse(Part.makeCylinder((d - 0.1) / 2.0, 0.7, V(x, y, 0.0)))
for x, y in SCREWS:
    base = base.cut(Part.makeCylinder(SCREW_PILOT / 2.0, 9.0, V(x, y, -9.0)))
base = base.removeSplitter()

# ================================================================== platen holder (door)
DX0 = PAPER_X0 - WALL - GAP - WALL        # door outer side faces
DX1 = PAPER_X1 + WALL + GAP + WALL
roll_top = ROLL_Z + R
lid_under = roll_top + 2.0
# shell profile (Y, Z), closed position: tear edge over the platen -> over the roll -> front
lid = [(4.0, 16.5 + LID_T), (-8.0, 16.5 + LID_T), (-16.0, lid_under + LID_T),
       (BIN_FRONT + 4.0, lid_under + LID_T), (BIN_FRONT - 5.0, lid_under - 4.0),
       (BIN_FRONT - 7.5, ROLL_Z - 2.0),
       (BIN_FRONT - 7.5 + LID_T, ROLL_Z - 2.0), (BIN_FRONT - 5.0 + LID_T * 0.8, lid_under - 4.6),
       (BIN_FRONT + 3.0, lid_under), (-17.5, lid_under), (-9.5, 16.5), (5.6, 16.5)]
door = prism_x(lid, DX0, DX1)
# hinge plates down to the axis, outside the base ears
for x0, x1 in ((DX0, DX0 + WALL), (DX1 - WALL, DX1)):
    plate = prism_x([(BIN_FRONT - 7.5, ROLL_Z - 1.0), (BIN_FRONT - 7.5 + LID_T, ROLL_Z - 1.0),
                     (PIVOT[0] + 3.5, PIVOT[1]), (PIVOT[0] - 4.5, PIVOT[1])], x0, x1)
    plate = plate.fuse(cyl_x(x0, x1, PIVOT[0], PIVOT[1], 9.0))
    door = door.fuse(plate)
door = door.cut(cyl_x(DX0 - 1, DX1 + 1, PIVOT[0], PIVOT[1], PIN_HOLE))

# arms that grip the platen shaft between rubber and bushing (Fig. 6-2)
cy, cz = PLATEN
# paper guide: the lower edge follows the 22 deg line from the inlet that is tangent
# to the platen rubber (+0.6 mm), so the paper edges pass under the arms
r_clear = 4.0 + 0.6
dy, dz = cy - INLET[0], cz - INLET[1]
dist = math.hypot(dy, dz)
guide_ang = math.atan2(dz, dy) - math.asin(r_clear / dist)
for x0 in ARM_XS:
    x1 = x0 + ARM_T
    arm = prism_x([(-7.0, 16.6), (5.4, 16.6), (8.0, 12.4), (9.1, cz), (9.1, -5.0), (-7.0, -5.0)], x0, x1)
    below = [(-20.0, line_z(-20.0, INLET, guide_ang)), (20.0, line_z(20.0, INLET, guide_ang)),
             (20.0, -20.0), (-20.0, -20.0)]
    arm = arm.cut(prism_x(below, x0 - 1, x1 + 1))
    # paper wraps the rubber from the bottom round to the head: keep within r 3.3 there
    quad = box(x0 - 1, cy, -20.0, x1 + 1, 20.0, cz).cut(cyl_x(x0 - 2, x1 + 2, cy, cz, 6.6))
    arm = arm.cut(quad)
    # snap seat + entry opening down/back towards the head (head pressure seats it)
    arm = arm.cut(cyl_x(x0 - 1, x1 + 1, cy, cz, SEAT_D))
    u = (math.cos(math.radians(-45)), math.sin(math.radians(-45)))
    n = (-u[1], u[0])
    h = SNAP_NECK / 2.0
    ch = [(cy + n[0] * h, cz + n[1] * h), (cy + n[0] * h + u[0] * 6, cz + n[1] * h + u[1] * 6),
          (cy - n[0] * h + u[0] * 6, cz - n[1] * h + u[1] * 6), (cy - n[0] * h, cz - n[1] * h)]
    arm = arm.cut(prism_x(ch, x0 - 1, x1 + 1))
    door = door.fuse(arm)
door = door.removeSplitter()

# ================================================================== checks
mech = Part.read(os.path.abspath(MECH_STEP))
roll = cyl_x(PAPER_X0 + 0.75, PAPER_X1 - 0.75, ROLL_Y, ROLL_Z, ROLL_D)


def overlap(a_, b_):
    try:
        return a_.common(b_).Volume
    except Exception:
        return -1.0


print("ROLL centre Y %.2f Z %.2f, top %.2f, base bottom %.2f, pivot Y %.2f Z %.2f"
      % (ROLL_Y, ROLL_Z, roll_top, BASE_Z, PIVOT[0], PIVOT[1]))
print("guide angle %.1f deg" % math.degrees(guide_ang))
print("CHECK door-mech %.3f  door-base %.3f  base-mech %.3f  roll-base %.3f  roll-door %.3f"
      % (overlap(door, mech), overlap(door, base), overlap(base, mech), overlap(roll, base), overlap(roll, door)))
for ang in (20, 45, 70, 95):
    d2 = door.copy()
    d2.rotate(V(0, PIVOT[0], PIVOT[1]), V(1, 0, 0), ang)    # +X rotation lifts the platen end
    print("CHECK open %3d deg: door-base %.3f door-mech %.3f" % (ang, overlap(d2, base), overlap(d2, mech)))
print("VALID base %s door %s, solids %d/%d" % (base.isValid(), door.isValid(), len(base.Solids), len(door.Solids)))

# ================================================================== export
doc = App.newDocument("LTP01holders")
o_base = doc.addObject("Part::Feature", "PaperHolder")
o_base.Shape = base
o_door = doc.addObject("Part::Feature", "PlatenHolder")
o_door.Shape = door
o_mech = doc.addObject("Part::Feature", "LTP01_245_11")
o_mech.Shape = mech
doc.recompute()

import Import  # noqa: E402

Import.export([o_base, o_door, o_mech], os.path.join(HERE, "LTP01_holders_assembly.step"))


def stl_fine(shape, name):
    import MeshPart
    m = MeshPart.meshFromShape(Shape=shape, LinearDeflection=0.02, AngularDeflection=0.2, Relative=False)
    m.write(os.path.join(HERE, name))
    print("STL %s facets %d solid=%s" % (name, m.CountFacets, m.isSolid()))


stl_fine(base, "LTP01_paper_holder.stl")
stl_fine(door, "LTP01_platen_holder.stl")
