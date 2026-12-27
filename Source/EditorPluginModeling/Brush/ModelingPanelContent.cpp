#include <EditorPluginModeling/EditorPluginModelingPCH.h>

#include <EditorPluginModeling/Brush/BrushToolContext.h>
#include <EditorPluginModeling/Brush/ModelingPanelContent.h>
#include <ModelingPlugin/Modeling/BrushGenerators.h>

namespace
{
  using Cmd = plModelingCommand;

  const plModelingPanelContent::Shape c_Shapes[] = {
    {"Box", plBrushShape::Box, "ShapeBox"},
    {"Ramp X", plBrushShape::RampX, "ShapeRampX"},
    {"Ramp Y", plBrushShape::RampY, "ShapeRampY"},
    {"Column", plBrushShape::Column, "ShapeColumn"},
    {"Stairs X", plBrushShape::StairsX, "ShapeStairsX"},
    {"Stairs Y", plBrushShape::StairsY, "ShapeStairsY"},
    {"Arch X", plBrushShape::ArchX, "ShapeArchX"},
    {"Arch Y", plBrushShape::ArchY, "ShapeArchY"},
    {"Spiral", plBrushShape::SpiralStairs, "ShapeSpiral"},
    {"Sphere", plBrushShape::Sphere, "ShapeSphere"},
    {"Cone", plBrushShape::Cone, "ShapeCone"},
    {"Pyramid", plBrushShape::Pyramid, "ShapePyramid"},
  };

  const Cmd::Enum c_SelectCommands[] = {Cmd::SelectAll, Cmd::SelectNone, Cmd::SelectInvert, Cmd::SelectGrow, Cmd::SelectShrink, Cmd::SelectSameMaterial, Cmd::SelectLoop, Cmd::SelectRing};

  const Cmd::Enum c_EditCommands[] = {Cmd::Extrude, Cmd::Inset, Cmd::Bevel, Cmd::LoopCut, Cmd::Bridge, Cmd::Weld, Cmd::Flip, Cmd::Subdivide, Cmd::Detach, Cmd::Delete, Cmd::FillHole, Cmd::Connect, Cmd::Triangulate, Cmd::Flatten};

  const Cmd::Enum c_CsgCommands[] = {Cmd::ToggleCutter, Cmd::Hollow, Cmd::Union, Cmd::Clip, Cmd::Decompose, Cmd::Group, Cmd::BakeCuts};

  const Cmd::Enum c_PivotCommands[] = {Cmd::EditPivot, Cmd::PivotToCenter, Cmd::PivotToBottom, Cmd::PivotToSelection};

  const Cmd::Enum c_UvCommands[] = {Cmd::UvEditor, Cmd::UvUnwrap, Cmd::UvAutoUnwrap, Cmd::UvPack, Cmd::UvProjectBox, Cmd::UvProjectPlanar, Cmd::UvProjectCylinder, Cmd::UvReset,
    Cmd::UvMarkSeam, Cmd::UvClearSeam, Cmd::UvSelectSeams, Cmd::UvSeamsFromHardEdges, Cmd::UvClearAllSeams};

  const plModelingPanelContent::CommandGroup c_Groups[] = {
    {"Select", c_SelectCommands},
    {"Edit", c_EditCommands},
    {"CSG", c_CsgCommands},
    {"Pivot", c_PivotCommands},
    {"UV", c_UvCommands},
  };

  const plModelingPanelContent::JustifyMode c_Justify[] = {
    {'L', "JustifyLeft", "Justify left: move the texture so a tile starts at the face's left edge"},
    {'R', "JustifyRight", "Justify right: move the texture so a tile ends at the face's right edge"},
    {'T', "JustifyTop", "Justify top: move the texture so a tile starts at the face's top edge"},
    {'B', "JustifyBottom", "Justify bottom: move the texture so a tile ends at the face's bottom edge"},
    {'C', "JustifyCenter", "Centre: move the texture so a tile is centred on the face"},
    {'F', "JustifyFit", "Fit: stretch one tile over the whole face"},
  };

  const plModelingPanelContent::Output c_Outputs[] = {
    {"Export .obj", "ExportObj", "Write the selected brushes (as rendered, cuts included) to an OBJ file with an MTL sidecar next to the scene."},
    {"Bake to mesh", "BakeMesh", "Replace selected additive brushes with mesh assets under Blockout/. Cutters stay in the scene. Set up collision, navigation and occlusion separately."},
    {"Grey Boxing \xE2\x86\x92 Brush", "GreyboxToBrush", "Convert all supported Grey Boxing objects in this scene as one undo step. Sloped objects remain unchanged."},
    {"Mesh \xE2\x86\x92 Brush", "MeshToBrush", "Turn the selected mesh components into editable brushes, keeping their UVs and materials."},
  };
} // namespace

plArrayPtr<const plModelingPanelContent::Shape> plModelingPanelContent::GetShapes()
{
  return c_Shapes;
}

plArrayPtr<const plModelingPanelContent::CommandGroup> plModelingPanelContent::GetCommandGroups()
{
  return c_Groups;
}

plArrayPtr<const plModelingPanelContent::JustifyMode> plModelingPanelContent::GetJustifyModes()
{
  return c_Justify;
}

plArrayPtr<const plModelingPanelContent::Output> plModelingPanelContent::GetOutputs()
{
  return c_Outputs;
}

const char* plModelingPanelContent::GetCommandIcon(plModelingCommand::Enum cmd)
{
  switch (cmd)
  {
    // clang-format off
    case Cmd::ModeObject: return "ModeObject";
    case Cmd::ModeVertex: return "ModeVertex";
    case Cmd::ModeEdge: return "ModeEdge";
    case Cmd::ModeFace: return "ModeFace";
    case Cmd::SelectAll: return "SelectAll";
    case Cmd::SelectNone: return "SelectNone";
    case Cmd::SelectInvert: return "SelectInvert";
    case Cmd::SelectGrow: return "SelectGrow";
    case Cmd::SelectShrink: return "SelectShrink";
    case Cmd::SelectLoop: return "SelectLoop";
    case Cmd::SelectRing: return "SelectRing";
    case Cmd::SelectSameMaterial: return "SelectSameMaterial";
    case Cmd::Extrude: return "Extrude";
    case Cmd::Inset: return "Inset";
    case Cmd::Bevel: return "Bevel";
    case Cmd::LoopCut: return "LoopCut";
    case Cmd::Bridge: return "Bridge";
    case Cmd::Weld: return "Weld";
    case Cmd::Flip: return "Flip";
    case Cmd::Subdivide: return "Subdivide";
    case Cmd::Detach: return "Detach";
    case Cmd::Delete: return "Delete";
    case Cmd::FillHole: return "FillHole";
    case Cmd::Connect: return "Connect";
    case Cmd::Triangulate: return "Triangulate";
    case Cmd::Flatten: return "Flatten";
    case Cmd::ToggleCutter: return "ToggleCutter";
    case Cmd::BakeCuts: return "Carve";
    case Cmd::Hollow: return "Hollow";
    case Cmd::Union: return "Union";
    case Cmd::Clip: return "Clip";
    case Cmd::Decompose: return "Decompose";
    case Cmd::Group: return "Group";
    case Cmd::EditPivot: return "EditPivot";
    case Cmd::PivotToCenter: return "PivotCenter";
    case Cmd::PivotToBottom: return "PivotBottom";
    case Cmd::PivotToSelection: return "PivotSelection";
    case Cmd::UvUnwrap: return "UvUnwrap";
    case Cmd::UvAutoUnwrap: return "UvAutoUnwrap";
    case Cmd::UvProjectBox: return "UvProjectBox";
    case Cmd::UvProjectPlanar: return "UvProjectPlanar";
    case Cmd::UvProjectCylinder: return "UvProjectCylinder";
    case Cmd::UvPack: return "UvPack";
    case Cmd::UvReset: return "UvReset";
    case Cmd::UvMarkSeam: return "UvMarkSeam";
    case Cmd::UvClearSeam: return "UvClearSeam";
    case Cmd::UvSeamsFromHardEdges: return "UvSeamsFromHardEdges";
    case Cmd::UvClearAllSeams: return "UvClearAllSeams";
    case Cmd::UvSelectSeams: return "UvSelectSeams";
    case Cmd::UvEditor: return "UvEditor";
    default: return nullptr;
      // clang-format on
  }
}

const char* plModelingPanelContent::GetSectionTitle(Section section)
{
  switch (section)
  {
    // clang-format off
    case Section::Draw: return "Draw";
    case Section::Select: return "Select";
    case Section::Edit: return "Edit";
    case Section::Csg: return "CSG";
    case Section::Pivot: return "Pivot";
    case Section::Texture: return "Texture";
    case Section::Output: return "Output";
    case Section::Health: return "Health";
    case Section::Uv: return "UV";
    default: return "";
      // clang-format on
  }
}

plArrayPtr<const plModelingPanelContent::Section> plModelingPanelContent::GetModeSections(plInt32 iMode)
{
  static const Section s_Object[] = {Section::Draw, Section::Csg, Section::Pivot, Section::Uv, Section::Output};
  static const Section s_Vertex[] = {Section::Select, Section::Edit};
  static const Section s_Edge[] = {Section::Select, Section::Edit, Section::Uv};
  static const Section s_Face[] = {Section::Select, Section::Edit, Section::Csg, Section::Texture, Section::Uv};

  switch (iMode)
  {
    case plBrushSubMode::Vertex:
      return s_Vertex;
    case plBrushSubMode::Edge:
      return s_Edge;
    case plBrushSubMode::Face:
      return s_Face;
    default:
      return s_Object;
  }
}

plModelingPanelContent::Section plModelingPanelContent::GetDefaultSection(plInt32 iMode)
{
  return iMode == plBrushSubMode::Object ? Section::Draw : Section::Edit;
}

plInt32 plModelingPanelContent::GetSectionGroup(Section section)
{
  switch (section)
  {
    case Section::Select:
      return 0;
    case Section::Edit:
      return 1;
    case Section::Csg:
      return 2;
    case Section::Pivot:
      return 3;
    case Section::Uv:
      return 4;
    default:
      return -1;
  }
}

bool plModelingPanelContent::AppliesToMode(plModelingCommand::Enum cmd, plInt32 iMode)
{
  const bool bVertex = iMode == plBrushSubMode::Vertex;
  const bool bEdge = iMode == plBrushSubMode::Edge;
  const bool bFace = iMode == plBrushSubMode::Face;

  switch (cmd)
  {
    case Cmd::SelectLoop:
    case Cmd::SelectRing:
    case Cmd::Bevel:
    case Cmd::LoopCut:
    case Cmd::FillHole:
      return bEdge;

    case Cmd::SelectSameMaterial:
    case Cmd::Extrude:
    case Cmd::Inset:
    case Cmd::Bridge:
    case Cmd::Flip:
    case Cmd::Subdivide:
    case Cmd::Detach:
    case Cmd::Triangulate:
    case Cmd::Flatten:
      return bFace;

    case Cmd::Weld:
      return bVertex || bEdge;

    case Cmd::Connect:
      return bVertex;

    // seams are edges; the rest works on the whole brush or (in Face mode) the selected faces
    case Cmd::UvMarkSeam:
    case Cmd::UvClearSeam:
      return bEdge;

    case Cmd::UvUnwrap:
    case Cmd::UvAutoUnwrap:
    case Cmd::UvProjectBox:
    case Cmd::UvProjectPlanar:
    case Cmd::UvProjectCylinder:
    case Cmd::UvPack:
    case Cmd::UvReset:
      return !bEdge && !bVertex;

    default:
      return true;
  }
}

plString plModelingPanelContent::GetLineIconPath(plStringView sName)
{
  return plStringBuilder(":/ModelingIcons/Line/", sName, ".svg");
}

plString plModelingPanelContent::GetCommandTooltip(plModelingCommand::Enum cmd)
{
  const plString sKey = plBrushActions::GetShortcutText(cmd);

  plStringBuilder sTooltip = plBrushActions::GetDisplayName(cmd);
  if (!sKey.IsEmpty())
    sTooltip.AppendFormat(" ({})", sKey);

  return sTooltip;
}


PL_STATICLINK_FILE(EditorPluginModeling, EditorPluginModeling_Brush_ModelingPanelContent);
