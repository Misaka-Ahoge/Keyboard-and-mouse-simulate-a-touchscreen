"""Build the enclosure reference and the matching EasyEDA component model."""
import argparse
from pathlib import Path
from OCP.BRep import BRep_Builder
from OCP.BRepAlgoAPI import BRepAlgoAPI_Cut
from OCP.BRepPrimAPI import BRepPrimAPI_MakeBox, BRepPrimAPI_MakeCylinder
from OCP.IFSelect import IFSelect_RetDone
from OCP.Quantity import Quantity_Color, Quantity_TOC_sRGB
from OCP.STEPCAFControl import STEPCAFControl_Writer
from OCP.TCollection import TCollection_ExtendedString as Ext
from OCP.TDataStd import TDataStd_Name
from OCP.TDocStd import TDocStd_Document
from OCP.TopLoc import TopLoc_Location
from OCP.TopoDS import TopoDS_Compound
from OCP.XCAFDoc import XCAFDoc_ColorGen, XCAFDoc_DocumentTool
from OCP.gp import gp_Ax2, gp_Dir, gp_Pnt, gp_Trsf, gp_Vec

MIL = .0254
WIDTH, LENGTH, PCB_T = 2830*MIL, 2924.6824*MIL, 1.6
INSET, FIRST_X = 80*MIL, 265*MIL
# The bottom row is 75 mil from the DevKit PCB's USB edge.
FIRST_Y, ORIGIN_Y = 75*MIL, 1125*MIL
PITCH, ROW_GAP, KIT_GAP = 2.54, 25.4, 33.02
HEADER_DRILL = 35.434*MIL
KIT_BODY_WIDTH = 1100*MIL  # Width of the new footprint body outline.
KIT_BODY_LENGTH = ORIGIN_Y + 1360*MIL  # Envelope includes the antenna outline.
# Photo positions calibrated from the rows. Y is measured from the carrier front edge.
BOOT = (5.17, FIRST_Y + 26.58)
RESET = (5.44, FIRST_Y + 32.04)
RGB = (-5.46, FIRST_Y + 16.39)
MALE_SPACER_HEIGHT = 2.54  # Plastic strip between the socket and the DevKitC PCB (mm).
GREEN, BLACK, STEEL, GOLD = (.06,.38,.26), (.16,.17,.20), (.70,.74,.77), (.76,.56,.22)


def box(x, y, z, w, d, h):
    return BRepPrimAPI_MakeBox(gp_Pnt(x,y,z),w,d,h).Shape()


def compound(shapes):
    b, c = BRep_Builder(), TopoDS_Compound()
    b.MakeCompound(c)
    for s in shapes:
        b.Add(c,s)
    return c


def cut(shape, tool):
    result = BRepAlgoAPI_Cut(shape,tool)
    if not result.IsDone() or result.Shape().IsNull():
        raise RuntimeError('Boolean cut failed')
    return result.Shape()


def carrier():
    holes = [(x,y,1.1) for x in (INSET,WIDTH-INSET) for y in (INSET,LENGTH-INSET)]
    holes += [(FIRST_X+kit+row,FIRST_Y+i*PITCH,HEADER_DRILL/2)
              for kit in (0,KIT_GAP) for row in (0,ROW_GAP) for i in range(22)]
    return cut(box(0,0,0,WIDTH,LENGTH,PCB_T),compound(
        BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(x,y,-.1),gp_Dir(0,0,1)),r,PCB_T+.2).Shape()
        for x,y,r in holes))


def kit_parts(h):
    y, first = -ORIGIN_Y, FIRST_Y-ORIGIN_Y
    z = h+MALE_SPACER_HEIGHT
    top = z+PCB_T
    yield 'DevKitC PCB envelope', box(-KIT_BODY_WIDTH/2,y,z,KIT_BODY_WIDTH,KIT_BODY_LENGTH,PCB_T), BLACK
    yield 'ESP32-S3 module envelope', box(-9,y+37.3,top,18,25.4,3.1), STEEL
    for name,x in [('USB',-6.7),('COM',6.7)]:
        shell = box(x-4.5,y-.9,top,9,7.4,3.2)
        mouth = box(x-4.15,y-1,top+.37,8.3,6.4,2.46)
        yield name+' Type-C shell',cut(shell,mouth),STEEL
        yield name+' Type-C tongue',box(x-3.25,y+.25,top+1.3,6.5,5.5,.6),BLACK
    for name, (x, center_y) in [('BOOT', BOOT), ('RESET', RESET)]:
        yield name+' button envelope', box(x-2.1,center_y-ORIGIN_Y-1.5,top,4.2,3,2.5), STEEL
    x, center_y = RGB
    yield 'RGB LED', box(x-2.5,center_y-ORIGIN_Y-2.5,top,5,5,1.6), (.85,.84,.72)
    for side,x in [('L',-ROW_GAP/2),('R',ROW_GAP/2)]:
        ys = [first+i*PITCH for i in range(22)]
        length = 22*PITCH
        body = box(x-1.27,first-1.27,0,2.54,length,h)
        slots = compound(box(x-.43,v-.43,h-4,.86,.86,4.1) for v in ys)
        yield 'Female socket '+side+' 1x22',cut(body,slots),BLACK
        yield 'Female solder tails '+side,compound(box(x-.32,v-.32,-3,.64,.64,3) for v in ys),GOLD
        yield 'Male header spacer '+side,box(x-1.27,first-1.27,h,2.54,length,MALE_SPACER_HEIGHT),BLACK
        yield 'Male pins '+side,compound(s for v in ys for s in (
            box(x-.32,v-.32,h-3.8,.64,.64,3.8), box(x-.32,v-.32,top,.64,.64,.65))),GOLD


def write_step(path,h,full):
    doc = TDocStd_Document(Ext('MDTV-XCAF'))
    st = XCAFDoc_DocumentTool.ShapeTool_s(doc.Main())
    ct = XCAFDoc_DocumentTool.ColorTool_s(doc.Main())

    def name(label,value):
        TDataStd_Name.Set_s(label,Ext(value))

    def add(parent,part):
        label = st.AddShape(part[1],False)
        name(label,part[0])
        ct.SetColor(label,Quantity_Color(*part[2],Quantity_TOC_sRGB),XCAFDoc_ColorGen)
        st.AddComponent(parent,label,TopLoc_Location())

    kit = st.NewShape()
    name(kit,'DevKitC with male pins and female sockets')
    for part in kit_parts(h):
        add(kit,part)
    if full:
        root = st.NewShape()
        name(root,'Dual ESP32-S3 carrier assembly')
        add(root,('Carrier PCB with 4 mounting holes',carrier(),GREEN))
        for index in range(2):
            tr = gp_Trsf()
            tr.SetTranslation(gp_Vec(FIRST_X+ROW_GAP/2+index*KIT_GAP,ORIGIN_Y,PCB_T))
            name(st.AddComponent(root,kit,TopLoc_Location(tr)),f'ESP32-S3 #{index+1}')
    st.UpdateAssemblies()
    writer = STEPCAFControl_Writer()
    if not writer.Transfer(doc) or writer.Write(str(path)) != IFSelect_RetDone:
        raise RuntimeError(f'STEP export failed: {path}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--socket-height',type=float,default=8.5,help='female housing height above carrier (mm)')
    args = parser.parse_args()
    if not 4.1 <= args.socket_height <= 25:
        parser.error('socket height must be in 4.1 to 25 mm')
    output = Path(__file__).resolve().parent
    write_step(output/'esp322-assembly.step',args.socket_height,True)
    write_step(output/'esp32-devkitc-with-sockets.step',args.socket_height,False)
