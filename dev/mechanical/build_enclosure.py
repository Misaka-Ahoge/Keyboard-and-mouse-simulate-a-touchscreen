"""Generate the dual ESP32 carrier case and its assembly. Dimensions are in mm."""
from math import pi
from pathlib import Path
from struct import iter_unpack, pack

from OCP.Bnd import Bnd_Box
from OCP.BRepAlgoAPI import BRepAlgoAPI_Common, BRepAlgoAPI_Fuse
from OCP.BRepBndLib import BRepBndLib
from OCP.BRepBuilderAPI import BRepBuilderAPI_MakeEdge, BRepBuilderAPI_MakeFace, BRepBuilderAPI_MakeWire
from OCP.BRepCheck import BRepCheck_Analyzer
from OCP.BRepGProp import BRepGProp
from OCP.BRepMesh import BRepMesh_IncrementalMesh
from OCP.BRepPrimAPI import (
    BRepPrimAPI_MakeCone, BRepPrimAPI_MakeCylinder, BRepPrimAPI_MakePrism,
    BRepPrimAPI_MakeSphere,
)
from OCP.GC import GC_MakeArcOfCircle
from OCP.GProp import GProp_GProps
from OCP.IFSelect import IFSelect_RetDone
from OCP.Quantity import Quantity_Color, Quantity_TOC_sRGB
from OCP.STEPCAFControl import STEPCAFControl_Writer
from OCP.StlAPI import StlAPI_Writer
from OCP.TCollection import TCollection_ExtendedString as Ext
from OCP.TDataStd import TDataStd_Name
from OCP.TDocStd import TDocStd_Document
from OCP.TopAbs import TopAbs_SOLID
from OCP.TopExp import TopExp_Explorer
from OCP.TopLoc import TopLoc_Location
from OCP.XCAFDoc import XCAFDoc_ColorGen, XCAFDoc_DocumentTool
from OCP.gp import gp_Ax1, gp_Ax2, gp_Dir, gp_Pnt, gp_Trsf, gp_Vec

from build_assembly import (
    FIRST_X, GREEN, INSET, KIT_GAP, LENGTH, ORIGIN_Y, RGB,
    PCB_T, ROW_GAP, WIDTH, box, carrier, compound, cut, kit_parts,
)


WALL, MARGIN, CORNER = 3.2, .65, 4.4
FLOOR, FLOOR_TOP, SEAM, RIM_TOP, TOP = -6.3, -3.35, 8.8, 10.6, 22.4
RIM_INSET, RIM_CLEARANCE = 1.75, .25
ROOF = 2.6
CEILING = TOP - ROOF
SUPPORT_RADIUS, PIN_RADIUS, PIN_PROJECTION = 1.9, .95, 3.0
SLEEVE_RADIUS, GRIP_BORE = 2.5, .92
SLEEVE_ENTRY, ENTRY_HEIGHT, BORE_DEPTH = 1.24, .65, 3.7
SLOT_WIDTH, SLOT_HEIGHT = 1.0, 5.5
SOCKET_HEIGHT = 8.5
KIT_X = FIRST_X + ROW_GAP / 2
MOUNTS = [(x, y) for x in (INSET, WIDTH-INSET) for y in (INSET, LENGTH-INSET)]


def axis(x, y, z):
    return gp_Ax2(gp_Pnt(x, y, z), gp_Dir(0, 0, 1))


def cylinder(x, y, z, r, h):
    return BRepPrimAPI_MakeCylinder(axis(x, y, z), r, h).Shape()


def rounded_prism(inset, z, height):
    offset = WALL + MARGIN - inset
    x0, y0, x1, y1 = -offset, -offset, WIDTH + offset, LENGTH + offset
    r = CORNER - inset
    d = r * (1 - 2**-0.5)
    segments = [
        ((x0+r, y0), (x1-r, y0), (x1-d, y0+d), (x1, y0+r)),
        ((x1, y0+r), (x1, y1-r), (x1-d, y1-d), (x1-r, y1)),
        ((x1-r, y1), (x0+r, y1), (x0+d, y1-d), (x0, y1-r)),
        ((x0, y1-r), (x0, y0+r), (x0+d, y0+d), (x0+r, y0)),
    ]
    wire = BRepBuilderAPI_MakeWire()
    for xy in segments:
        a, b, mid, c = (gp_Pnt(x, y, z) for x, y in xy)
        wire.Add(BRepBuilderAPI_MakeEdge(a, b).Edge())
        wire.Add(BRepBuilderAPI_MakeEdge(GC_MakeArcOfCircle(b, mid, c).Value()).Edge())
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire.Wire()).Face(), gp_Vec(0, 0, height)).Shape()


def fuse(shape, pieces):
    for piece in pieces:
        operation = BRepAlgoAPI_Fuse(shape, piece)
        if not operation.IsDone() or operation.Shape().IsNull():
            raise RuntimeError('Union failed')
        shape = operation.Shape()
    return shape


def port_slots(width, z, height):
    return [box(KIT_X+i*KIT_GAP-width/2, -WALL-MARGIN-.1, z,
                width, WALL+MARGIN+.3, height) for i in range(2)]


def base():
    body = fuse(rounded_prism(0, FLOOR, SEAM-FLOOR),
                [rounded_prism(RIM_INSET, SEAM-.05, RIM_TOP-SEAM+.05)])
    body = cut(body, rounded_prism(WALL, FLOOR_TOP, RIM_TOP-FLOOR_TOP+.1))
    nose_z = PCB_T + PIN_PROJECTION - PIN_RADIUS
    for x, y in MOUNTS:
        support = cylinder(x,y,FLOOR_TOP-.05,SUPPORT_RADIUS,-FLOOR_TOP+.05)
        pin = cylinder(x,y,-.05,PIN_RADIUS,nose_z+.05)
        nose = BRepPrimAPI_MakeSphere(axis(x,y,nose_z),PIN_RADIUS,0.,pi/2).Shape()
        body = fuse(body, [support, pin, nose])
    return cut(body, compound(port_slots(25.8, SEAM, RIM_TOP-SEAM+.1)))


def sleeve(x, y):
    post = cylinder(x,y,PCB_T,SLEEVE_RADIUS,CEILING-PCB_T+.05)
    post = cut(post, cylinder(x,y,PCB_T-.05,GRIP_BORE,BORE_DEPTH+.05))
    entry = BRepPrimAPI_MakeCone(axis(x,y,PCB_T),SLEEVE_ENTRY,GRIP_BORE,ENTRY_HEIGHT).Shape()
    post = cut(post, entry)
    # The two halves flex separately. The rounded end relieves stress at the slot root.
    start_x = x-SLEEVE_RADIUS-.1
    span = 2*SLEEVE_RADIUS+.2
    slot = box(start_x,y-SLOT_WIDTH/2,PCB_T-.1,span,SLOT_WIDTH,SLOT_HEIGHT+.1)
    slot_axis = gp_Ax2(gp_Pnt(start_x,y,PCB_T+SLOT_HEIGHT),gp_Dir(1,0,0))
    end = BRepPrimAPI_MakeCylinder(slot_axis,SLOT_WIDTH/2,span).Shape()
    return cut(post, fuse(slot, [end]))


def led_windows(radius):
    return [cylinder(KIT_X + index * KIT_GAP + RGB[0], RGB[1], CEILING - .1,
                     radius, ROOF + .2) for index in range(2)]


def lid():
    shell = cut(rounded_prism(0,SEAM,TOP-SEAM), rounded_prism(WALL,SEAM-.1,CEILING-SEAM+.1))
    shell = cut(shell, rounded_prism(RIM_INSET-RIM_CLEARANCE,SEAM-.1,RIM_TOP-SEAM+.35))
    shell = fuse(shell, [sleeve(x,y) for x,y in MOUNTS])
    cuts = port_slots(25.8, SEAM-.1, CEILING-SEAM+.13)
    cuts.extend(led_windows(4.5))
    for cutter in cuts:
        shell = cut(shell, cutter)
    return shell


def translated(shape, x, y, z):
    transform = gp_Trsf()
    transform.SetTranslation(gp_Vec(x, y, z))
    return shape.Moved(TopLoc_Location(transform))


def equipment():
    yield 'Carrier PCB', carrier(), GREEN
    for i in range(2):
        for name, part, color in kit_parts(SOCKET_HEIGHT):
            yield f'#{i+1} {name}', translated(part,KIT_X+i*KIT_GAP,ORIGIN_Y,PCB_T), color


def volume(shape):
    props = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, props)
    return abs(props.Mass())


def overlap(a, b):
    for shape in (a, b):
        if shape.IsNull():
            raise RuntimeError('Missing interference-check operand')
    result = BRepAlgoAPI_Common(a, b)
    if not result.IsDone():
        raise RuntimeError('Interference check failed')
    return volume(result.Shape()) > .001


def verify_mounts(lower, upper):
    if SLEEVE_RADIUS-SLEEVE_ENTRY <= 1.2:
        raise RuntimeError('Socket entry wall must exceed 1.2 mm')
    grip_zones = []
    for x, y in MOUNTS:
        # Check that both sides of each socket bear on the PCB, even at slotted corners.
        for dy in (-1.6, 1.6):
            for shell, z in ((lower,-.15), (upper,PCB_T)):
                probe = cylinder(x,y+dy,z,.16,.15)
                if volume(cut(probe, shell)) > .001:
                    raise RuntimeError(f'Missing PCB bearing surface at {(x, y)}')
        pin_tip = PCB_T + PIN_PROJECTION
        if overlap(cylinder(x,y,pin_tip,.6,.5), upper):
            raise RuntimeError(f'Pin can bottom out at {(x, y)}')
        engagement = cylinder(x,y,PCB_T+ENTRY_HEIGHT,PIN_RADIUS,
                              PIN_PROJECTION-PIN_RADIUS-ENTRY_HEIGHT)
        if not overlap(engagement, upper):
            raise RuntimeError(f'Clip has no grip at {(x, y)}')
        # The split sleeves flex to accommodate the nominal interference.
        grip_zones.append(cylinder(x,y,PCB_T,PIN_RADIUS+.01,PIN_PROJECTION+.01))
    if overlap(cut(lower, compound(grip_zones)), upper):
        raise RuntimeError('Base and lid overlap outside the four flex clips')


def verify(lower, upper, parts):
    for name, part in [('base',lower), ('lid',upper)]:
        solids = TopExp_Explorer(part, TopAbs_SOLID)
        if not solids.More() or not BRepCheck_Analyzer(part).IsValid():
            raise RuntimeError(f'Invalid {name} geometry')
        solids.Next()
        if solids.More():
            raise RuntimeError(f'{name} is not a single solid')
    verify_mounts(lower, upper)
    for name, part, _ in parts:
        if overlap(part, lower) or overlap(part, upper):
            raise RuntimeError(f'Case touches {name} with positive overlap')
    for board, window in enumerate(led_windows(4.45), start=1):
        if overlap(window, upper):
            raise RuntimeError(f'LED window blocked on board #{board}')
    for probe in port_slots(25, 11, 8.5):
        if overlap(probe, lower) or overlap(probe, upper):
            raise RuntimeError('USB-C access corridor blocked')


def write_stl(path, shape):
    bounds = Bnd_Box()
    BRepBndLib.AddOptimal_s(shape, bounds, False, False)
    printable = translated(shape, 0, 0, -bounds.CornerMin().Z())
    BRepMesh_IncrementalMesh(printable, .035, False, .15, True)
    writer = StlAPI_Writer()
    writer.ASCIIMode = False
    if not writer.Write(printable, str(path)):
        raise RuntimeError(f'STL export failed: {path}')
    # The OCCT STL writer can repeat a vertex at a spherical pole.
    data = path.read_bytes()
    faces = [data[84+50*i:134+50*i] for i, triangle in enumerate(iter_unpack('<12fH', data[84:]))
             if len({triangle[3:6], triangle[6:9], triangle[9:12]}) == 3]
    if len(data) != 84 + 50*len(faces):
        path.write_bytes(data[:80] + pack('<I', len(faces)) + b''.join(faces))


def write_step(path, parts):
    doc = TDocStd_Document(Ext('MDTV-XCAF'))
    shapes = XCAFDoc_DocumentTool.ShapeTool_s(doc.Main())
    colors = XCAFDoc_DocumentTool.ColorTool_s(doc.Main())
    root = shapes.NewShape()
    TDataStd_Name.Set_s(root, Ext('Dual ESP32-S3 with enclosure'))
    for name, part, color in parts:
        label = shapes.AddShape(part, False)
        TDataStd_Name.Set_s(label, Ext(name))
        colors.SetColor(label, Quantity_Color(*color, Quantity_TOC_sRGB), XCAFDoc_ColorGen)
        shapes.AddComponent(root, label, TopLoc_Location())
    shapes.UpdateAssemblies()
    writer = STEPCAFControl_Writer()
    if not writer.Transfer(doc) or writer.Write(str(path)) != IFSelect_RetDone:
        raise RuntimeError(f'STEP export failed: {path}')


def main():
    lower, upper, parts = base(), lid(), list(equipment())
    verify(lower, upper, parts)
    output = Path(__file__).resolve().parent / 'enclosure'
    output.mkdir(exist_ok=True)
    write_step(output/'esp322-enclosed-assembly.step',
               [('Case base',lower,(.16,.21,.26)), ('Case lid',upper,(.66,.75,.80)), *parts])
    write_stl(output/'esp322-base.stl', lower)
    rotation = gp_Trsf()
    rotation.SetRotation(gp_Ax1(gp_Pnt(0,LENGTH/2,0),gp_Dir(1,0,0)), pi)
    write_stl(output/'esp322-lid.stl', upper.Moved(TopLoc_Location(rotation)))
    print(f'Case dimensions: {WIDTH+2*(WALL+MARGIN):.2f} x {LENGTH+2*(WALL+MARGIN):.2f} x {TOP-FLOOR:.2f} mm')


if __name__ == '__main__':
    main()
