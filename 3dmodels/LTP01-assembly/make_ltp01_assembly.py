# -*- coding: utf-8 -*-
"""
Combined assembly of everything modelled so far for the LTP01-245-11 printer:
    LTP01-245-11 mechanism        ../LTP01-245-11/LTP01-245-11.step
    paper holder + platen holder  ../LTP01-holders/LTP01_holders_assembly.step
Run the two generator scripts first, then:
    "C:\\Program Files\\FreeCAD 1.1\\bin\\freecadcmd.exe" make_ltp01_assembly.py
Writes LTP01_printer_assembly.step (nested assembly, coloured) and
LTP01_printer_assembly.wrl (KiCad-scaled VRML) next to this script.

Structure:
    LTP01_Printer_Assembly
        LTP01-245-11      (mechanism, 20 parts)
        PaperHolder       (printed base)
        PlatenHolder      (printed door, shown closed)
All parts keep the shared coordinates of the source models (printer mounting face Z = 0).
"""
import os
import re

import FreeCAD as App
import Import
import Part

HERE = os.path.dirname(os.path.abspath(__file__))
MECH_STEP = os.path.normpath(os.path.join(HERE, "..", "LTP01-245-11", "LTP01-245-11.step"))
HOLD_STEP = os.path.normpath(os.path.join(HERE, "..", "LTP01-holders", "LTP01_holders_assembly.step"))
NAME = "LTP01_printer_assembly"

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


def colour_of(label):
    for prefix, col in COLOURS:
        if label.startswith(prefix):
            return col
    raise KeyError(label)


def load(path):
    """Import a STEP into a scratch document; return [(label, shape)] of its leaf parts."""
    d = App.newDocument("src%d" % len(App.listDocuments()))
    Import.insert(path, d.Name)
    out = [(o.Label, o.Shape.copy()) for o in d.Objects
           if o.TypeId == "Part::Feature" and o.Shape.Solids]
    App.closeDocument(d.Name)
    return out


# mechanism: the importer splits the 30 FPC contacts into separate parts -> regroup
mech = []
for label, shape in load(MECH_STEP):
    base = re.sub(r"\d{3}$", "", label)
    if mech and base == "FPCContacts" and mech[-1][0] == "FPCContacts":
        mech[-1] = ("FPCContacts", Part.makeCompound(mech[-1][1].Solids + shape.Solids))
    else:
        mech.append((base, shape))
holders = [(l, s) for l, s in load(HOLD_STEP) if l in ("PaperHolder", "PlatenHolder")]
assert [l for l, _ in holders] == ["PaperHolder", "PlatenHolder"], holders
assert len(mech) == 20, [l for l, _ in mech]

# ------------------------------------------------------------------ build nested document
doc = App.newDocument("LTP01_Printer_Assembly")
top = doc.addObject("App::Part", "LTP01_Printer_Assembly")
sub = doc.addObject("App::Part", "LTP01_245_11")
sub.Label = "LTP01-245-11"
top.addObject(sub)
leaves = []                       # (label, shape) in export order
for label, shape in mech:
    o = doc.addObject("Part::Feature", label)
    o.Label = label
    o.Shape = shape
    sub.addObject(o)
    leaves.append((label, shape))
for label, shape in holders:
    o = doc.addObject("Part::Feature", label)
    o.Label = label
    o.Shape = shape
    top.addObject(o)
    leaves.append((label, shape))
doc.recompute()

step_path = os.path.join(HERE, NAME + ".step")
Import.export([top], step_path)


def colour_step(path):
    """freecadcmd writes no colours: add one AP214 STYLED_ITEM per solid, in export order."""
    txt = open(path).read()
    products = re.findall(r"^#\d+ = PRODUCT\('([^']*)'", txt, re.M)
    leaf_products = [p for p in products if p not in ("LTP01_Printer_Assembly", "LTP01-245-11", "LTP01_245_11")]
    assert leaf_products == [l for l, _ in leaves], (products, [l for l, _ in leaves])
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
    return len(styled)


n_styled = colour_step(step_path)


def write_wrl(path):
    """VRML 2.0 for KiCad (1 unit = 2.54 mm), one coloured mesh per part."""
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
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")


write_wrl(os.path.join(HERE, NAME + ".wrl"))
bb = Part.makeCompound([s for _, s in leaves]).BoundBox
print("PARTS %d  SOLIDS %d  STYLED %d" % (len(leaves), sum(len(s.Solids) for _, s in leaves), n_styled))
print("BBOX X %.2f..%.2f  Y %.2f..%.2f  Z %.2f..%.2f" % (bb.XMin, bb.XMax, bb.YMin, bb.YMax, bb.ZMin, bb.ZMax))
print("WROTE", step_path)
