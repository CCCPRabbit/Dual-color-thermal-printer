# -*- coding: utf-8 -*-
"""
LTP01-245-11 printer - editable FreeCAD assembly with 3D-printable holders.

Builds LTP01_printer_assembly.FCStd (FreeCAD 1.1, Assembly workbench):
    Params            spreadsheet: fit / fastener / blade sizes - edit, then Recompute
    LTP01_Printer_Assembly
        Joints        Ground_LTP01, Ground_PaperHolder, Ground_CutterHolder,
                      Hinge (revolute: platen holder door <-> paper holder)
        LTP01-245-11  mechanism (purchased part, imported from ../LTP01-245-11)
        PaperHolder   PartDesign body - printed base the printer screws onto
        PlatenHolder  PartDesign body - printed door that carries the platen unit
        CutterHolder  PartDesign body - printed carrier for a steel tear-off blade
        PaperRoll     reference only (25 mm roll), TearBlade reference only
Every printed part is a PartDesign Body built from fully constrained sketches
(pads/pockets), so it can be edited in FreeCAD like a hand-made model.

Also writes LTP01_printer_assembly.step/.wrl and stl/*.stl (in print orientation).

Run (needs the FreeCAD GUI for colours; off-screen, no window):
    $env:QT_QPA_PLATFORM = "offscreen"
    & "C:\\Program Files\\FreeCAD 1.1\\bin\\freecad.exe" make_ltp01_assembly.py
Result/errors: make_ltp01_assembly.log

Design rules from the LTP01-245-11/12/18 Technical Reference (chapter 6):
    6-1  printer located by bosses (h 0.7) in #1/#2, secured with M2 screws in A/B:
         A is 8.9 behind the #1/#2 line next to #2, B is 20.5 behind it at the far end
    6-2  platen holder 58 wide, shaft seat dia 3.5 (+0.1), entry 2.9, paper guide
    6-3  hinge axis 50..150 from the platen centre, 11 deg below horizontal
    6-4  paper enters at 22 deg from the roll, leaves at 60..90 deg
    6-5  paper guide walls 59 (+0.2) apart
    6-7  cutter above the paper exit on the head side, blade bevel on the underside,
         clear of the platen unit when it is set/released
Coordinates: as ../LTP01-245-11/LTP01-245-11.step - origin left/front/bottom of the
printer, +X across the paper (motor right), +Y back, +Z up, printer base at Z = 0.
"""
import math
import os
import re
import traceback

import FreeCAD as App

HERE = os.path.dirname(os.path.abspath(__file__))
MECH_STEP = os.path.normpath(os.path.join(HERE, "..", "LTP01-245-11", "LTP01-245-11.step"))
NAME = "LTP01_printer_assembly"
V = App.Vector

# ------------------------------------------------------------------ editable parameters (spreadsheet)
PARAMS = [  # alias, value, note
    ("BossD1", 1.9, "boss into #1 (hole dia 2.0)"),
    ("BossD2", 2.0, "boss into #2 (hole dia 2.1)"),
    ("BossH", 0.7, "boss height 0.7 +/-0.1 (Fig 6-1)"),
    ("PilotD", 1.7, "M2 self-tapping pilot hole"),
    ("MountD", 2.4, "M2 clearance hole"),
    ("PinD", 3.2, "hinge hole, M3 screw or 3 mm pin"),
    ("SeatD", 3.55, "platen shaft seat (shaft dia 3.4), Fig 6-2: 3.5 +0.1"),
    ("SnapNeck", 2.95, "snap entry width, Fig 6-2: 2.9 +0.1"),
    ("BladeL", 62.0, "steel tear blade length (along X)"),
    ("BladeW", 8.0, "steel tear blade width (front-back)"),
    ("BladeT", 0.5, "steel tear blade thickness"),
]
P = {a: v for a, v, _ in PARAMS}

# ------------------------------------------------------------------ fixed layout (change -> rerun script)
ROLL_D = 25.0
ROLL_GAP = 8.0            # roll to printer front
HINGE_L = 55.0            # hinge axis from platen centre (50..150)
HINGE_ANGLE = 11.0
WALL = 3.0
GAP = 0.3
W = 69.8                  # printer width
CY, CZ = 5.8, 10.7        # platen centre
INLET = (0.0, 3.3)        # paper inlet (Y, Z)
POS1 = (56.5, 10.0)       # #1 (hole 2.0)
POS2 = (6.0, 10.0)        # #2 (hole 2.1)
SCREW_A = (2.95, 18.9)    # next to #2, 8.9 behind
SCREW_B = (65.15, 30.5)   # far end, 20.5 behind
MID = 31.55               # paper / platen centre line
PX0, PX1 = MID - 29.5, MID + 29.5          # paper guide walls, 59 apart
ARM_X = (MID - 29.0, MID + 29.0 - 2.0)     # 58 overall, arms 2 thick
LID_T = 2.5
MECH_TOP = 15.3
CUT_FRONT = 10.5          # blade edge: 0.7 behind the nip (Y 9.8)
CUT_Z0, CUT_T = 16.0, 3.5
POST_X = ((-4.0, -1.0), (W + 0.5, W + 3.5))
POST_Y = (12.0, 30.0)

R = ROLL_D / 2.0
a22 = math.radians(22.0)
ROLL_Y = -(R + ROLL_GAP)
t = (ROLL_Y + R * math.sin(a22)) / math.cos(a22)
ROLL_Z = INLET[1] + t * math.sin(a22) + R * math.cos(a22)
TANGENT_Y = ROLL_Y + R * math.sin(a22)
BASE_Z = ROLL_Z - R - 1.0 - 2.5
BIN_FRONT = ROLL_Y - R - 1.0 - 2.0
ah = math.radians(HINGE_ANGLE)
PIVOT = (CY - HINGE_L * math.cos(ah), CZ - HINGE_L * math.sin(ah))
LID_UNDER = round(ROLL_Z + R + 1.5, 2)
DX0, DX1 = PX0 - WALL - GAP - WALL, PX1 + WALL + GAP + WALL
FRONT_Y = PIVOT[0] + 4.2                     # door front wall, outer face
log_lines = []


def log(msg):
    log_lines.append(str(msg))
    print(msg)


def z22(y, off=0.0):
    """Paper line from the roll into the inlet (22 deg), shifted by `off` normal to it."""
    return INLET[1] + math.tan(a22) * y + off / math.cos(a22)


# paper inside the printer: inlet -> tangent to the platen rubber (r 4)
d_in = math.hypot(CY - INLET[0], CZ - INLET[1])
a_in = math.atan2(CZ - INLET[1], CY - INLET[0]) - math.asin(4.0 / d_in)


def z_in(y, off=0.0):
    return INLET[1] + math.tan(a_in) * y + off / math.cos(a_in)


# ================================================================== sketch helpers
def build():
    import Part
    import Sketcher
    import Import
    import Mesh
    import MeshPart
    import JointObject
    import Spreadsheet  # noqa: F401

    YZ = App.Rotation(App.Matrix(0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0))   # sketch x->Y, y->Z, normal +X

    def plane_xy(z):
        return App.Placement(V(0, 0, z), App.Rotation())

    def plane_yz(x):
        return App.Placement(V(x, 0, 0), YZ)

    def sketch(body, name, plc):
        sk = body.newObject("Sketcher::SketchObject", name)
        sk.MapMode = "Deactivated"
        sk.Placement = plc
        return sk

    def fix_point(sk, g, pos, x, y):
        out = []
        for kind, val, axis in (("DistanceX", x, -2), ("DistanceY", y, -1)):
            if abs(val) < 1e-9:
                out.append(sk.addConstraint(Sketcher.Constraint("PointOnObject", g, pos, axis)))
            else:
                out.append(sk.addConstraint(Sketcher.Constraint(kind, g, pos, App.Units.Quantity("%.6f mm" % val))))
        return out

    def poly(sk, pts):
        """Closed polygon, fully constrained by absolute vertex coordinates.
        Returns [(cx, cy)] constraint indices per vertex."""
        n = len(pts)
        g0 = sk.GeometryCount
        for i in range(n):
            a, b = pts[i], pts[(i + 1) % n]
            sk.addGeometry(Part.LineSegment(V(a[0], a[1], 0), V(b[0], b[1], 0)), False)
        for i in range(n):
            sk.addConstraint(Sketcher.Constraint("Coincident", g0 + i, 2, g0 + (i + 1) % n, 1))
        return [fix_point(sk, g0 + i, 1, pts[i][0], pts[i][1]) for i in range(n)]

    def rect(sk, x0, y0, x1, y1):
        return poly(sk, [(x0, y0), (x1, y0), (x1, y1), (x0, y1)])

    def circle(sk, c, d, expr=None):
        g = sk.addGeometry(Part.Circle(V(c[0], c[1], 0), V(0, 0, 1), d / 2.0), False)
        fix_point(sk, g, 3, c[0], c[1])
        i = sk.addConstraint(Sketcher.Constraint("Diameter", g, d))
        if expr:
            sk.setExpression("Constraints[%d]" % i, expr)
        return g

    def bind_rect(sk, idx, x0=None, x1=None, y0=None, y1=None):
        """Drive rectangle edges (from rect()) by expressions."""
        for k, e in ((0, x0), (3, x0)):
            if e:
                sk.setExpression("Constraints[%d]" % idx[k][0], e)
        for k, e in ((1, x1), (2, x1)):
            if e:
                sk.setExpression("Constraints[%d]" % idx[k][0], e)
        for k, e in ((0, y0), (1, y0)):
            if e:
                sk.setExpression("Constraints[%d]" % idx[k][1], e)
        for k, e in ((2, y1), (3, y1)):
            if e:
                sk.setExpression("Constraints[%d]" % idx[k][1], e)

    def pad(body, name, sk, length, reversed_=False, expr=None):
        f = body.newObject("PartDesign::Pad", name)
        f.Profile = sk
        f.Length = length
        f.Reversed = reversed_
        if expr:
            f.setExpression("Length", expr)
        sk.Visibility = False
        return f

    def pocket(body, name, sk, length=None, expr=None):
        f = body.newObject("PartDesign::Pocket", name)
        f.Profile = sk
        if length is None:
            f.Type = "ThroughAll"
        else:
            f.Length = length
        if expr:
            f.setExpression("Length", expr)
        sk.Visibility = False
        return f

    doc = App.newDocument("LTP01_Printer_Assembly")

    # ---------------------------------------------------------------- spreadsheet
    sheet = doc.addObject("Spreadsheet::Sheet", "Params")
    sheet.set("A1", "Parameter")
    sheet.set("B1", "Value (mm)")
    sheet.set("C1", "Note")
    for i, (alias, val, note) in enumerate(PARAMS, start=2):
        sheet.set("A%d" % i, alias)
        sheet.set("B%d" % i, str(val))
        sheet.setAlias("B%d" % i, alias)
        sheet.set("C%d" % i, note)
    doc.recompute()

    # ================================================================ PaperHolder (base)
    base = doc.addObject("PartDesign::Body", "PaperHolder")
    sk = sketch(base, "SeatSketch", plane_xy(BASE_Z))
    rect(sk, POST_X[0][0], -1.0, POST_X[1][1], 35.0)
    pad(base, "Seat", sk, -BASE_Z)
    sk = sketch(base, "BinSketch", plane_xy(BASE_Z))
    rect(sk, PX0 - WALL, BIN_FRONT, PX1 + WALL, -0.2)   # 0.2 clear of the printer front
    pad(base, "Bin", sk, ROLL_Z + 2.0 - BASE_Z)
    sk = sketch(base, "RollPocketSketch", plane_yz(PX1))
    circle(sk, (ROLL_Y, ROLL_Z), ROLL_D + 2.0)
    pocket(base, "RollPocket", sk, PX1 - PX0)
    sk = sketch(base, "RampSketch", plane_yz(PX1))
    ramp_end = 0.5
    poly(sk, [(TANGENT_Y, z22(TANGENT_Y, -0.8)), (ramp_end, z22(ramp_end, -0.8)), (ramp_end, 30.0),
              (ROLL_Y - R - 1.0, 30.0), (ROLL_Y - R - 1.0, ROLL_Z), (TANGENT_Y, ROLL_Z)])
    pocket(base, "PaperRamp", sk, PX1 - PX0)
    for side, x0 in (("L", PX0 - WALL), ("R", PX1)):
        sk = sketch(base, "Ear%sSketch" % side, plane_yz(x0))
        poly(sk, [(BIN_FRONT + 0.5, BASE_Z), (PIVOT[0], BASE_Z), (PIVOT[0] - 4.5, PIVOT[1]),
                  (PIVOT[0], PIVOT[1] + 4.5), (BIN_FRONT + 0.5, PIVOT[1] + 6.0)])
        pad(base, "Ear%s" % side, sk, WALL)
        sk = sketch(base, "Knuckle%sSketch" % side, plane_yz(x0))
        circle(sk, PIVOT, 9.0)
        pad(base, "Knuckle%s" % side, sk, WALL)
    sk = sketch(base, "HingeHoleSketch", plane_yz(PX1 + WALL + 5))
    circle(sk, PIVOT, P["PinD"], "Params.PinD")
    pocket(base, "HingeHole", sk)
    sk = sketch(base, "BossSketch", plane_xy(0.0))
    circle(sk, POS1, P["BossD1"], "Params.BossD1")
    circle(sk, POS2, P["BossD2"], "Params.BossD2")
    pad(base, "Bosses", sk, P["BossH"], expr="Params.BossH")
    sk = sketch(base, "ScrewSketch", plane_xy(0.0))
    circle(sk, SCREW_A, P["PilotD"], "Params.PilotD")
    circle(sk, SCREW_B, P["PilotD"], "Params.PilotD")
    pocket(base, "ScrewHoles", sk, 6.0)
    sk = sketch(base, "PostSketch", plane_xy(0.0))
    for x0, x1 in POST_X:
        rect(sk, x0, POST_Y[0], x1, POST_Y[1])
    pad(base, "CutterPosts", sk, CUT_Z0)
    post_holes = [((x0 + x1) / 2.0, (POST_Y[0] + POST_Y[1]) / 2.0) for x0, x1 in POST_X]
    sk = sketch(base, "PostHoleSketch", plane_xy(CUT_Z0))
    for c in post_holes:
        circle(sk, c, P["PilotD"], "Params.PilotD")
    pocket(base, "PostHoles", sk, 8.0)

    # ================================================================ PlatenHolder (door, Fig. 6-2)
    door = doc.addObject("PartDesign::Body", "PlatenHolder")
    LID_REAR = 1.0
    sk = sketch(door, "LidSketch", plane_xy(LID_UNDER))
    rect(sk, DX0, FRONT_Y, DX1, LID_REAR)
    pad(door, "Lid", sk, LID_T)
    sk = sketch(door, "FrontWallSketch", plane_xy(LID_UNDER))
    rect(sk, DX0, FRONT_Y, DX1, FRONT_Y + 2.5)
    pad(door, "FrontWall", sk, LID_UNDER - 9.0, reversed_=True)
    for side, x0 in (("L", DX0), ("R", DX1 - WALL)):
        sk = sketch(door, "HingePlate%sSketch" % side, plane_yz(x0))
        poly(sk, [(FRONT_Y, 12.0), (FRONT_Y + 2.5, 12.0), (PIVOT[0] + 3.0, PIVOT[1] + 1.0),
                  (PIVOT[0] - 3.0, PIVOT[1] + 1.0)])
        pad(door, "HingePlate%s" % side, sk, WALL)
        sk = sketch(door, "DoorKnuckle%sSketch" % side, plane_yz(x0))
        circle(sk, PIVOT, 9.0)
        pad(door, "DoorKnuckle%s" % side, sk, WALL)
    sk = sketch(door, "DoorHingeHoleSketch", plane_yz(DX1 + 5))
    circle(sk, PIVOT, P["PinD"], "Params.PinD")
    pocket(door, "DoorHingeHole", sk)
    # 58-wide platen holder bar hanging from the lid, kept 0.8+ above the paper
    bar_y = (-3.0, -1.0)
    sk = sketch(door, "HolderBarSketch", plane_xy(LID_UNDER))
    rect(sk, ARM_X[0], bar_y[0], ARM_X[1] + 2.0, bar_y[1])
    bar_bottom = round(z22(bar_y[1], 0.8) + 0.3, 2)
    pad(door, "HolderBar", sk, LID_UNDER - bar_bottom, reversed_=True)
    # arms: shaft seat, 22 deg paper guide underneath, clear of the exiting paper (60..90 deg)
    arc = []
    for deg in (40, 15, -10, -35):
        arc.append((CY + 3.3 * math.cos(math.radians(deg)), CZ + 3.3 * math.sin(math.radians(deg))))
    nrm = (math.sin(a_in), -math.cos(a_in))
    foot = (CY + 3.2 * nrm[0], CZ + 3.2 * nrm[1])                # 0.8 inside the paper wrap
    arm = [(bar_y[0], LID_UNDER), (LID_REAR, LID_UNDER)] + arc + [foot, (0.0, z_in(0.0, 0.8)),
                                                                  (bar_y[0], z22(bar_y[0], 0.8))]
    for side, x0 in (("L", ARM_X[0]), ("R", ARM_X[1])):
        sk = sketch(door, "Arm%sSketch" % side, plane_yz(x0))
        poly(sk, arm)
        pad(door, "Arm%s" % side, sk, 2.0)
    sk = sketch(door, "SeatSketch", plane_yz(DX1 + 5))
    circle(sk, (CY, CZ), P["SeatD"], "Params.SeatD")
    idx = rect(sk, CY - P["SnapNeck"] / 2.0, CZ - 6.0, CY + P["SnapNeck"] / 2.0, CZ)
    bind_rect(sk, idx, x0="%.4f - Params.SnapNeck / 2" % CY, x1="%.4f + Params.SnapNeck / 2" % CY)
    pocket(door, "ShaftSeat", sk)

    # ================================================================ CutterHolder (Fig. 6-7)
    cut = doc.addObject("PartDesign::Body", "CutterHolder")
    sk = sketch(cut, "PlateSketch", plane_yz(POST_X[0][0]))
    bevel = 1.5                                            # underside bevel at the blade edge
    poly(sk, [(CUT_FRONT, CUT_Z0 + CUT_T), (CUT_FRONT, CUT_Z0 + bevel), (CUT_FRONT + bevel, CUT_Z0),
              (POST_Y[1], CUT_Z0), (POST_Y[1], CUT_Z0 + CUT_T)])
    pad(cut, "Plate", sk, POST_X[1][1] - POST_X[0][0])
    sk = sketch(cut, "BladePocketSketch", plane_xy(CUT_Z0 + CUT_T))
    bl, bw = P["BladeL"] + 0.4, P["BladeW"] + 0.3
    idx = rect(sk, MID - bl / 2.0, CUT_FRONT, MID + bl / 2.0, CUT_FRONT + bw)
    bind_rect(sk, idx, x0="%.4f - (Params.BladeL + 0.4) / 2" % MID, x1="%.4f + (Params.BladeL + 0.4) / 2" % MID,
              y1="%.4f + Params.BladeW + 0.3" % CUT_FRONT)
    pocket(cut, "BladePocket", sk, P["BladeT"] + 0.05, expr="Params.BladeT + 0.05")
    clamp_y = CUT_FRONT + P["BladeW"] + 2.0
    sk = sketch(cut, "ClampHoleSketch", plane_xy(CUT_Z0 + CUT_T))
    for dx in (-P["BladeL"] / 2.0 + 8.0, P["BladeL"] / 2.0 - 8.0):
        circle(sk, (MID + dx, clamp_y), P["PilotD"], "Params.PilotD")
    pocket(cut, "ClampHoles", sk)
    sk = sketch(cut, "MountHoleSketch", plane_xy(CUT_Z0 + CUT_T))
    for c in post_holes:
        circle(sk, c, P["MountD"], "Params.MountD")
    pocket(cut, "MountHoles", sk)

    doc.recompute()
    bad = []
    for o in doc.Objects:
        if "Invalid" in o.State or "Error" in o.State:
            bad.append((o.Name, o.State))
        if o.TypeId == "Sketcher::SketchObject":
            if o.solve() != 0 or getattr(o, "FullyConstrained", True) is False or o.MalformedConstraints:
                bad.append((o.Name, "sketch", o.solve(), getattr(o, "FullyConstrained", "?")))
    log("feature problems: %s" % bad)
    assert not bad, bad
    for b in (base, door, cut):
        log("%-13s valid=%s solids=%d vol=%.0f" % (b.Name, b.Shape.isValid(), len(b.Shape.Solids), b.Shape.Volume))
        assert b.Shape.isValid() and len(b.Shape.Solids) == 1

    # ================================================================ references + mechanism
    roll = doc.addObject("Part::Feature", "PaperRoll")
    roll.Shape = Part.makeCylinder(R, 57.5, V(MID - 28.75, ROLL_Y, ROLL_Z), V(1, 0, 0))
    blade = doc.addObject("Part::Feature", "TearBlade")
    blade.Shape = Part.makeBox(P["BladeL"], P["BladeW"], P["BladeT"],
                               V(MID - P["BladeL"] / 2.0, CUT_FRONT, CUT_Z0 + CUT_T - P["BladeT"] - 0.05))
    d = App.newDocument("mechsrc")
    Import.insert(MECH_STEP, d.Name)
    mech_parts = []
    for o in d.Objects:
        if o.TypeId == "Part::Feature" and o.Shape.Solids:
            label = re.sub(r"\d{3}$", "", o.Label)
            if mech_parts and label == "FPCContacts" and mech_parts[-1][0] == "FPCContacts":
                mech_parts[-1] = (label, Part.makeCompound(mech_parts[-1][1].Solids + o.Shape.Solids))
            else:
                mech_parts.append((label, o.Shape.copy()))
    App.closeDocument(d.Name)
    App.setActiveDocument(doc.Name)
    mech = doc.addObject("App::Part", "LTP01_245_11")
    mech.Label = "LTP01-245-11"
    colours = {
        "GearHousing": (0.16, 0.16, 0.17), "Frame": (0.72, 0.73, 0.76), "PlatenShaft": (0.72, 0.73, 0.76),
        "PlatenRoller": (0.05, 0.05, 0.05), "PlatenGear": (0.92, 0.92, 0.88), "PlatenBearing": (0.92, 0.92, 0.88),
        "HeadCeramic": (0.92, 0.92, 0.88), "HeadHeatsink": (0.82, 0.83, 0.85), "MotorCan": (0.78, 0.78, 0.80),
        "MotorCap": (0.92, 0.92, 0.88), "MotorBoss": (0.78, 0.78, 0.80), "FPCStiffener": (0.70, 0.60, 0.40),
        "FPCContacts": (0.95, 0.76, 0.30), "FPC": (0.86, 0.55, 0.12),
        "PaperHolder": (0.86, 0.86, 0.82), "PlatenHolder": (0.25, 0.42, 0.68), "CutterHolder": (0.85, 0.45, 0.15),
        "PaperRoll": (0.97, 0.97, 0.95), "TearBlade": (0.60, 0.62, 0.66),
    }

    def colour_of(label):
        return colours.get(label, (0.6, 0.6, 0.6))

    leaves = []
    for label, shape in mech_parts:
        o = doc.addObject("Part::Feature", label)
        o.Label = label
        o.Shape = shape
        mech.addObject(o)
        leaves.append((label, o))

    # ================================================================ assembly
    asm = doc.addObject("Assembly::AssemblyObject", "LTP01_Printer_Assembly")
    asm.Type = "Assembly"
    joints = asm.newObject("Assembly::JointGroup", "Joints")
    for o in (mech, base, door, cut, roll, blade):
        asm.addObject(o)
    for o in (base, door, cut, roll, blade):
        leaves.append((o.Label, o))
    for label, o in leaves:
        if App.GuiUp:
            o.ViewObject.ShapeAppearance = [App.Material(DiffuseColor=colour_of(label))]
    if App.GuiUp:
        roll.ViewObject.Transparency = 40
    doc.recompute()
    for name, obj in (("Ground_LTP01", mech), ("Ground_PaperHolder", base), ("Ground_CutterHolder", cut),
                      ("Ground_PaperRoll", roll), ("Ground_TearBlade", blade)):
        g = joints.newObject("App::FeaturePython", name)
        JointObject.GroundedJoint(g, obj)
        if App.GuiUp:
            JointObject.ViewProviderGroundedJoint(g.ViewObject)

    def hinge_edge(shape, pick):
        cands = [(e.Curve.Center.x, "Edge%d" % (i + 1)) for i, e in enumerate(shape.Edges)
                 if e.Curve.TypeId == "Part::GeomCircle" and abs(e.Curve.Radius - P["PinD"] / 2) < 1e-6
                 and abs(abs(e.Curve.Axis.x) - 1) < 1e-6]
        return pick(cands)[1]

    e_door = hinge_edge(door.Shape, lambda c: max(x for x in c if x[0] < 0))
    e_base = hinge_edge(base.Shape, min)
    hinge = joints.newObject("App::FeaturePython", "Hinge")
    JointObject.Joint(hinge, 1)
    if App.GuiUp:
        JointObject.ViewProviderJoint(hinge.ViewObject)
    refs = [[base, [e_base, e_base]], [door, [e_door, e_door]]]
    c_local = door.Shape.getElement(e_door).Curve.Center
    c_base = base.Shape.getElement(e_base).Curve.Center
    chosen = None
    for dz in (GAP, -GAP):
        hinge.Offset2 = App.Placement(V(0, 0, dz), App.Rotation())
        hinge.Proxy.setJointConnectors(hinge, refs)
        door.Placement = App.Placement(V(0, 4, 6), App.Rotation(V(1, 0, 0), 25))
        asm.solve()
        c = door.Placement.multVec(c_local)
        ax, off = c.x - c_base.x, math.hypot(c.y - c_base.y, c.z - c_base.z)
        log("hinge offset %+.1f: from a wrong pose -> axis gap %.3f, off-axis %.4f" % (dz, ax, off))
        if abs(ax + GAP) < 1e-3 and off < 1e-3:
            chosen = dz
            break
    assert chosen is not None, "hinge joint does not hold the door on its axis"
    door.Placement = App.Placement()
    asm.solve()
    doc.recompute()

    # ================================================================ checks
    mshape = Part.makeCompound([o.Shape for _, o in leaves[:len(mech_parts)]])

    def ov(a, b):
        return a.common(b).Volume

    log("ROLL Y %.2f Z %.2f top %.2f | base Z %.2f | bin front %.2f | pivot %.2f %.2f | lid under %.2f"
        % (ROLL_Y, ROLL_Z, ROLL_Z + R, BASE_Z, BIN_FRONT, PIVOT[0], PIVOT[1], LID_UNDER))
    checks = {
        "door-mech": ov(door.Shape, mshape), "door-base": ov(door.Shape, base.Shape),
        "door-cutter": ov(door.Shape, cut.Shape), "base-mech": ov(base.Shape, mshape),
        "cutter-mech": ov(cut.Shape, mshape), "cutter-base": ov(cut.Shape, base.Shape),
        "roll-base": ov(roll.Shape, base.Shape), "roll-door": ov(roll.Shape, door.Shape),
        "blade-cutter": ov(blade.Shape, cut.Shape),
    }
    log("CHECK closed %s" % ", ".join("%s %.3f" % kv for kv in checks.items()))
    worst = max(checks.values())
    for ang in (15, 30, 60, 90):
        dshape = door.Shape.copy()
        dshape.rotate(V(0, PIVOT[0], PIVOT[1]), V(1, 0, 0), ang)
        o1, o2, o3 = ov(dshape, base.Shape), ov(dshape, mshape), ov(dshape, cut.Shape)
        log("CHECK open %2d deg: door-base %.3f door-mech %.3f door-cutter %.3f" % (ang, o1, o2, o3))
        worst = max(worst, o1, o2, o3)
    # paper path: 60 and 90 deg exit lines and the inlet lines must not run through printed parts
    paper = []
    for deg in (60, 90):      # exit angle measured from horizontal, leaning toward the front (-Y)
        u = (-math.cos(math.radians(deg)), math.sin(math.radians(deg)))
        paper.append(Part.Face(Part.makePolygon([
            V(MID - 28.75, 9.8, CZ), V(MID + 28.75, 9.8, CZ),
            V(MID + 28.75, 9.8 + 25 * u[0], CZ + 25 * u[1]),
            V(MID - 28.75, 9.8 + 25 * u[0], CZ + 25 * u[1]), V(MID - 28.75, 9.8, CZ)])))
    pin = Part.Face(Part.makePolygon([V(MID - 28.75, TANGENT_Y, z22(TANGENT_Y)), V(MID + 28.75, TANGENT_Y, z22(TANGENT_Y)),
                                      V(MID + 28.75, 0, z22(0)), V(MID - 28.75, 0, z22(0)),
                                      V(MID - 28.75, TANGENT_Y, z22(TANGENT_Y))]))
    pin2 = Part.Face(Part.makePolygon([V(MID - 28.75, 0, z_in(0)), V(MID + 28.75, 0, z_in(0)),
                                       V(MID + 28.75, 7.6, z_in(7.6)), V(MID - 28.75, 7.6, z_in(7.6)),
                                       V(MID - 28.75, 0, z_in(0))]))
    for nm, f in (("exit60", paper[0]), ("exit90", paper[1]), ("inlet22", pin), ("inside", pin2)):
        hits = [(b.Name, round(f.common(b.Shape).Area, 3)) for b in (base, door, cut)]
        log("PAPER %s crosses: %s" % (nm, hits))
        worst = max([worst] + [h[1] for h in hits])
    log("WORST overlap %.4f" % worst)

    # ================================================================ save + exports
    fcstd = os.path.join(HERE, NAME + ".FCStd")
    if os.path.exists(fcstd):
        os.remove(fcstd)
    doc.saveAs(fcstd)
    log("saved %s" % fcstd)

    step = os.path.join(HERE, NAME + ".step")
    Import.export([asm], step)
    txt = open(step).read()
    labels = [l for l, _ in leaves]
    products = [p for p in re.findall(r"^#\d+ = PRODUCT\('([^']*)'", txt, re.M) if p in labels]
    breps = ["#" + n for n in re.findall(r"^#(\d+) = MANIFOLD_SOLID_BREP\(", txt, re.M)]
    if products == labels and len(breps) == sum(len(o.Shape.Solids) for _, o in leaves):
        ctx = re.search(r"^#\d+ = SHAPE_REPRESENTATION\('',\([^;]*?\),#(\d+)\);", txt, re.M | re.S).group(1)
        nid = max(int(n) for n in re.findall(r"^#(\d+) =", txt, re.M)) + 1
        ent, styled = [], []
        for label, o in leaves:
            col = colour_of(label)
            solids, breps = breps[:len(o.Shape.Solids)], breps[len(o.Shape.Solids):]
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
        open(step, "w").write(txt[:i] + "\n".join(ent) + "\n" + txt[i:])
        log("step: %d solids, coloured" % len(styled))
    else:
        log("step: colours skipped (products %s)" % products)

    s = 1.0 / 2.54
    out = ["#VRML V2.0 utf8", "# %s - generated by make_ltp01_assembly.py" % NAME]
    for label, o in leaves:
        verts, tris = o.Shape.tessellate(0.02)
        out.append("Shape { appearance Appearance { material Material {")
        out.append("  diffuseColor %.3f %.3f %.3f specularColor 0.2 0.2 0.2 shininess 0.3 } }" % colour_of(label))
        out.append("  geometry IndexedFaceSet { creaseAngle 0.5 coord Coordinate { point [")
        out.append(",\n".join("%.4f %.4f %.4f" % (v.x * s, v.y * s, v.z * s) for v in verts))
        out.append("] } coordIndex [")
        out.append(",\n".join("%d,%d,%d,-1" % tt for tt in tris))
        out.append("] } }  # " + label)
    with open(os.path.join(HERE, NAME + ".wrl"), "w") as f:
        f.write("\n".join(out) + "\n")

    # STL in print orientation: base and cutter as is, door lid-down (flip about X)
    stl_dir = os.path.join(HERE, "stl")
    if not os.path.isdir(stl_dir):
        os.makedirs(stl_dir)
    for body, fname, flip in ((base, "LTP01_paper_holder.stl", False), (door, "LTP01_platen_holder.stl", True),
                              (cut, "LTP01_cutter_holder.stl", False)):
        shp = body.Shape.copy()
        if flip:
            shp.rotate(V(0, 0, 0), V(1, 0, 0), 180)
        shp.translate(V(0, 0, -shp.BoundBox.ZMin))
        m = MeshPart.meshFromShape(Shape=shp, LinearDeflection=0.02, AngularDeflection=0.2, Relative=False)
        m.write(os.path.join(stl_dir, fname))
        # overhang report: mesh facets facing down more than 45 deg, not on the bed,
        # wider than a 6 mm bridge would cover (small hole tops are fine)
        over, bridge = 0.0, 0.0
        for fc in m.Facets:
            zs = [p[2] for p in fc.Points]
            if fc.Normal.z < -0.7072 and min(zs) > 0.2:
                if fc.Normal.z < -0.999:
                    bridge += fc.Area
                else:
                    over += fc.Area
        log("STL %s facets %d solid %s | sloped overhang %.1f mm2, flat (bridged) %.1f mm2" % (fname, m.CountFacets, m.isSolid(), over, bridge))
    log("done")


try:
    build()
except Exception:
    log(traceback.format_exc())
finally:
    with open(os.path.join(HERE, "make_ltp01_assembly.log"), "w") as fh:
        fh.write("\n".join(log_lines) + "\n")
    if App.GuiUp:
        os._exit(0)
