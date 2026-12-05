# -*- coding: utf-8 -*-
"""
FreeCAD assembly (Assembly workbench, FreeCAD 1.1) of everything modelled for the
LTP01-245-11 printer:
    LTP01-245-11 mechanism        ../LTP01-245-11/LTP01-245-11.step
    paper holder + platen holder  ../LTP01-holders/LTP01_holders_assembly.step

Run the two generator scripts first. This one needs the FreeCAD GUI (for part
colours), so run it with an off-screen Qt platform - no window appears:
    $env:QT_QPA_PLATFORM = "offscreen"
    & "C:\\Program Files\\FreeCAD 1.1\\bin\\freecad.exe" make_ltp01_assembly.py
Output next to this script:
    LTP01_printer_assembly.FCStd   the assembly - open it in FreeCAD
    LTP01_printer_assembly.step    same, exported (coloured, nested)
    LTP01_printer_assembly.wrl     same, KiCad-scaled VRML
    make_ltp01_assembly.log        what the run did

Assembly tree:
    LTP01_Printer_Assembly
        Joints
            Ground_LTP01      mechanism grounded
            Ground_Paper      paper holder grounded (printer screws onto it)
            Hinge             revolute: platen holder <-> paper holder hinge hole
        LTP01-245-11          App::Part, 20 parts
        PaperHolder
        PlatenHolder          drag it in FreeCAD to swing the door open
All parts keep the shared coordinates of the source models (printer mounting face Z = 0).
"""
import os
import re
import traceback

import FreeCAD as App

HERE = os.path.dirname(os.path.abspath(__file__))
MECH_STEP = os.path.normpath(os.path.join(HERE, "..", "LTP01-245-11", "LTP01-245-11.step"))
HOLD_STEP = os.path.normpath(os.path.join(HERE, "..", "LTP01-holders", "LTP01_holders_assembly.step"))
NAME = "LTP01_printer_assembly"
HINGE_GAP = 0.3          # door hinge plate <-> base ear clearance (GAP in make_ltp01_holders.py)
PIN_R = 1.6              # hinge hole radius (PIN_HOLE / 2 in make_ltp01_holders.py)

# colours by part-name prefix (same as make_ltp01_245_11.py) + printed parts
COLOURS = [
    ("GearHousing", (0.16, 0.16, 0.17)), ("Frame", (0.72, 0.73, 0.76)),
    ("PlatenShaft", (0.72, 0.73, 0.76)), ("PlatenRoller", (0.05, 0.05, 0.05)),
    ("PlatenGear", (0.92, 0.92, 0.88)), ("PlatenBearing", (0.92, 0.92, 0.88)),
    ("HeadCeramic", (0.92, 0.92, 0.88)), ("HeadHeatsink", (0.82, 0.83, 0.85)),
    ("HeadIC", (0.05, 0.05, 0.05)), ("MotorCan", (0.78, 0.78, 0.80)),
    ("MotorCap", (0.92, 0.92, 0.88)), ("MotorBoss", (0.78, 0.78, 0.80)),
    ("FPCStiffener", (0.70, 0.60, 0.40)), ("FPCContacts", (0.95, 0.76, 0.30)),
    ("FPC", (0.86, 0.55, 0.12)),
    ("PaperHolder", (0.86, 0.86, 0.82)), ("PlatenHolder", (0.25, 0.42, 0.68)),
]

log_lines = []


def log(msg):
    log_lines.append(str(msg))
    print(msg)


def colour_of(label):
    for prefix, col in COLOURS:
        if label.startswith(prefix):
            return col
    raise KeyError(label)


def load(path):
    """Import a STEP into a scratch document; return [(label, shape)] of its leaf parts."""
    import Import
    d = App.newDocument("src%d" % len(App.listDocuments()))
    Import.insert(path, d.Name)
    out = [(o.Label, o.Shape.copy()) for o in d.Objects
           if o.TypeId == "Part::Feature" and o.Shape.Solids]
    App.closeDocument(d.Name)
    return out


def hinge_edge(shape, pick):
    """Name of the hinge-hole circle edge (radius PIN_R, axis along X) chosen by `pick`."""
    cands = []
    for i, e in enumerate(shape.Edges):
        c = e.Curve
        if c.TypeId == "Part::GeomCircle" and abs(c.Radius - PIN_R) < 1e-6 and abs(abs(c.Axis.x) - 1) < 1e-6:
            cands.append((c.Center.x, "Edge%d" % (i + 1)))
    return pick(cands)[1], cands


def colour_step(path, leaves):
    """FreeCAD's STEP export drops the colours: add one AP214 STYLED_ITEM per solid."""
    txt = open(path).read()
    labels = [l for l, _ in leaves]
    products = [p for p in re.findall(r"^#\d+ = PRODUCT\('([^']*)'", txt, re.M) if p in labels]
    assert products == labels, (products, labels)
    breps = ["#" + n for n in re.findall(r"^#(\d+) = MANIFOLD_SOLID_BREP\(", txt, re.M)]
    assert len(breps) == sum(len(s.Solids) for _, s in leaves), len(breps)
    ctx = re.search(r"^#\d+ = SHAPE_REPRESENTATION\('',\([^;]*?\),#(\d+)\);", txt, re.M | re.S).group(1)
    nid = max(int(n) for n in re.findall(r"^#(\d+) =", txt, re.M)) + 1
    ent, styled = [], []
    for label, shape in leaves:
        col = colour_of(label)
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
    open(path, "w").write(txt[:i] + "\n".join(ent) + "\n" + txt[i:])


def build():
    import Import
    import Part
    import JointObject
    import UtilsAssembly  # noqa: F401  (loads the Assembly module)

    mech = []
    for label, shape in load(MECH_STEP):
        base = re.sub(r"\d{3}$", "", label)
        if mech and base == "FPCContacts" and mech[-1][0] == "FPCContacts":   # importer splits the 30 pads
            mech[-1] = ("FPCContacts", Part.makeCompound(mech[-1][1].Solids + shape.Solids))
        else:
            mech.append((base, shape))
    holders = [(l, s) for l, s in load(HOLD_STEP) if l in ("PaperHolder", "PlatenHolder")]
    assert [l for l, _ in holders] == ["PaperHolder", "PlatenHolder"], holders
    assert len(mech) == 20, [l for l, _ in mech]

    doc = App.newDocument("LTP01_Printer_Assembly")
    asm = doc.addObject("Assembly::AssemblyObject", "LTP01_Printer_Assembly")
    asm.Type = "Assembly"                           # as the GUI command does; the solver needs it
    joints = asm.newObject("Assembly::JointGroup", "Joints")

    def feature(label, shape, parent):
        o = doc.addObject("Part::Feature", label)
        o.Label = label
        o.Shape = shape
        parent.addObject(o)
        o.ViewObject.ShapeAppearance = [App.Material(DiffuseColor=colour_of(label))]
        return o

    sub = doc.addObject("App::Part", "LTP01_245_11")
    sub.Label = "LTP01-245-11"
    asm.addObject(sub)
    leaves = [(l, s) for l, s in mech]
    for label, shape in mech:
        feature(label, shape, sub)
    paper = feature("PaperHolder", holders[0][1], asm)
    door = feature("PlatenHolder", holders[1][1], asm)
    leaves += holders
    doc.recompute()

    for name, obj in (("Ground_LTP01", sub), ("Ground_Paper", paper)):
        g = joints.newObject("App::FeaturePython", name)
        JointObject.GroundedJoint(g, obj)
        if App.GuiUp:
            JointObject.ViewProviderGroundedJoint(g.ViewObject)

    # hinge: door plate inner face (x < 0, largest) on the base ear outer face (smallest x)
    e_door, c_door = hinge_edge(door.Shape, lambda c: max(x for x in c if x[0] < 0))
    e_paper, c_paper = hinge_edge(paper.Shape, min)
    log("hinge edges door %s %s / paper %s %s" % (e_door, c_door, e_paper, c_paper))
    hinge = joints.newObject("App::FeaturePython", "Hinge")
    JointObject.Joint(hinge, 1)                     # 1 = Revolute
    if App.GuiUp:
        JointObject.ViewProviderJoint(hinge.ViewObject)
    refs = [[paper, [e_paper, e_paper]], [door, [e_door, e_door]]]   # circle edge twice = its centre
    c_door_local = door.Shape.getElement(e_door).Curve.Center
    c_paper = paper.Shape.getElement(e_paper).Curve.Center

    def misfit():
        """Hinge-hole centre of the door vs the base ear: (axis offset, off-axis error)."""
        c = door.Placement.multVec(c_door_local)
        return c.x - c_paper.x, ((c.y - c_paper.y) ** 2 + (c.z - c_paper.z) ** 2) ** 0.5

    chosen = None
    for dz in (HINGE_GAP, -HINGE_GAP):              # circle axes may point either way
        hinge.Offset2 = App.Placement(App.Vector(0, 0, dz), App.Rotation())
        hinge.Proxy.setJointConnectors(hinge, refs)
        # start from a wrong pose: the joint must pull the door back onto the hinge axis
        door.Placement = App.Placement(App.Vector(0, 4, 6), App.Rotation(App.Vector(1, 0, 0), 25))
        asm.solve()
        ax, off = misfit()
        log("offset %+.1f: from a wrong pose -> axis offset %.3f, off-axis %.4f, door %s"
            % (dz, ax, off, door.Placement))
        if abs(abs(ax) - HINGE_GAP) < 1e-3 and off < 1e-3 and ax < 0:
            chosen = dz
            break
    assert chosen is not None, "hinge joint does not hold the door on its axis"
    door.Placement = App.Placement()                # closed, as modelled
    asm.solve()
    log("final door placement %s, misfit %s" % (door.Placement, misfit()))
    doc.recompute()

    fcstd = os.path.join(HERE, NAME + ".FCStd")
    if os.path.exists(fcstd):
        os.remove(fcstd)                            # else FreeCAD leaves a .FCBak backup
    doc.saveAs(fcstd)
    log("saved %s" % fcstd)

    step = os.path.join(HERE, NAME + ".step")
    Import.export([asm], step)
    colour_step(step, leaves)
    txt = open(step).read()
    log("step: %d solids, %d colours" % (txt.count("MANIFOLD_SOLID_BREP("), txt.count("COLOUR_RGB(")))

    s = 1.0 / 2.54
    out = ["#VRML V2.0 utf8", "# %s - generated by make_ltp01_assembly.py" % NAME]
    for label, shape in leaves:
        verts, tris = shape.tessellate(0.02)
        out.append("Shape { appearance Appearance { material Material {")
        out.append("  diffuseColor %.3f %.3f %.3f specularColor 0.2 0.2 0.2 shininess 0.3 } }" % colour_of(label))
        out.append("  geometry IndexedFaceSet { creaseAngle 0.5 coord Coordinate { point [")
        out.append(",\n".join("%.4f %.4f %.4f" % (v.x * s, v.y * s, v.z * s) for v in verts))
        out.append("] } coordIndex [")
        out.append(",\n".join("%d,%d,%d,-1" % t for t in tris))
        out.append("] } }  # " + label)
    with open(os.path.join(HERE, NAME + ".wrl"), "w") as f:
        f.write("\n".join(out) + "\n")
    log("done")


try:
    build()
except Exception:
    log(traceback.format_exc())
finally:
    with open(os.path.join(HERE, "make_ltp01_assembly.log"), "w") as f:
        f.write("\n".join(log_lines) + "\n")
    if App.GuiUp:
        os._exit(0)
