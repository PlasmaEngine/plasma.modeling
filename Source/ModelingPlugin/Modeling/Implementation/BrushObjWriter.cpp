#include <ModelingPlugin/ModelingPluginPCH.h>

#include <Core/Graphics/Geometry.h>
#include <ModelingPlugin/Modeling/BrushObjWriter.h>

plVec3 plBrushObjWriter::ToObj(const plVec3& v)
{
  return plVec3(-v.y, v.z, v.x);
}

void plBrushObjWriter::Write(plArrayPtr<const plBrushObjMesh> meshes, plArrayPtr<const plString> materialNames, plStringView sMtlFileName, plStringBuilder& out_sObj)
{
  out_sObj.Clear();
  out_sObj.Append("# Written by the Plasma modeling package. Right-handed, Y up, metres.\n");
  out_sObj.AppendFormat("mtllib {}\n", sMtlFileName);

  plUInt32 uiVertexBase = 1;

  for (const plBrushObjMesh& mesh : meshes)
  {
    if (!CanExport(mesh.m_Transform))
    {
      out_sObj.Clear();
      return;
    }

    const bool bMirrored = mesh.m_Transform.HasMirrorScaling();
    const auto& verts = mesh.m_pGeometry->GetVertices();

    out_sObj.AppendFormat("o {}\n", mesh.m_sName);

    for (const auto& v : verts)
    {
      const plVec3 p = ToObj(mesh.m_Transform.TransformPosition(v.m_vPosition));
      out_sObj.AppendFormat("v {} {} {}\n", plArgF(p.x, 6), plArgF(p.y, 6), plArgF(p.z, 6));
    }

    for (const auto& v : verts)
    {
      // OBJ texture space has V pointing up
      out_sObj.AppendFormat("vt {} {}\n", plArgF(v.m_vTexCoord.x, 6), plArgF(1.0f - v.m_vTexCoord.y, 6));
    }

    for (const auto& v : verts)
    {
      const plVec3 n = ToObj(TransformNormal(mesh.m_Transform, v.m_vNormal));
      out_sObj.AppendFormat("vn {} {} {}\n", plArgF(n.x, 5), plArgF(n.y, 5), plArgF(n.z, 5));
    }

    for (plUInt32 r = 0; r < mesh.m_Ranges.GetCount(); ++r)
    {
      const plBrushSubMeshRange& range = mesh.m_Ranges[r];
      const plUInt32 uiMaterial = r < mesh.m_RangeMaterials.GetCount() ? mesh.m_RangeMaterials[r] : 0;
      const plStringView sMaterial = uiMaterial < materialNames.GetCount() ? materialNames[uiMaterial].GetView() : plStringView("Material");

      out_sObj.AppendFormat("usemtl m{}_{}\n", uiMaterial, sMaterial);

      for (plUInt32 t = range.m_uiFirstTriangle; t < range.m_uiFirstTriangle + range.m_uiNumTriangles; ++t)
      {
        const auto& poly = mesh.m_pGeometry->GetPolygons()[t];

        // OBJ reverses handedness. A mirrored owner cancels that reversal.
        const plUInt32 a = uiVertexBase + poly.m_Vertices[bMirrored ? 0 : 2];
        const plUInt32 b = uiVertexBase + poly.m_Vertices[1];
        const plUInt32 c = uiVertexBase + poly.m_Vertices[bMirrored ? 2 : 0];
        out_sObj.AppendFormat("f {0}/{0}/{0} {1}/{1}/{1} {2}/{2}/{2}\n", a, b, c);
      }
    }

    uiVertexBase += verts.GetCount();
  }
}


PL_STATICLINK_FILE(ModelingPlugin, ModelingPlugin_Modeling_Implementation_BrushObjWriter);
