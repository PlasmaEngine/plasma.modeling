#pragma once

#include <ModelingPlugin/Modeling/MeshUV.h>

/// \brief Shared pieces of the UV library (MeshUV.cpp, MeshUVAtlas.cpp). Not exported.
namespace plMeshUVInternal
{
  /// \brief Two faces touching along (a piece of) an edge. Exact shared edges and T-junctions (one long
  /// edge against several short ones) both produce links; m_vP0..m_vP1 is the shared segment.
  struct Link
  {
    plUInt32 m_uiFaceA = 0;
    plUInt32 m_uiCornerA = 0; ///< edge from corner to corner + 1
    plUInt32 m_uiFaceB = 0;
    plUInt32 m_uiCornerB = 0;
    plVec3 m_vP0;
    plVec3 m_vP1;
    float m_fA0 = 0.0f; ///< position of P0 along face A's edge, 0..1
    float m_fA1 = 1.0f;
    float m_fB0 = 0.0f; ///< position of P0 along face B's edge, 0..1
    float m_fB1 = 1.0f;
  };

  /// \brief Every link of the mesh. Internal faces take no part.
  void BuildLinks(const plEditableMesh& mesh, plDynamicArray<Link>& out_links);

  /// \brief UV at a point of a face's edge (linear between the corner UVs, as the rasterizer interpolates).
  inline plVec2 EdgeUV(const plMeshUVLayout& layout, plUInt32 uiFace, plUInt32 uiCorner, float fT)
  {
    const auto& uvs = layout.m_FaceUVs[uiFace];
    const plVec2& a = uvs[uiCorner];
    const plVec2& b = uvs[(uiCorner + 1) % uvs.GetCount()];
    return a + (b - a) * fT;
  }

  inline bool IsInternal(const plBrushFace& face) { return (face.m_uiFlags & plBrushFaceFlags::Internal) != 0; }

  /// \brief Union-find over face indices.
  struct UnionFind
  {
    plDynamicArray<plUInt32> m_Parent;

    void Init(plUInt32 uiCount)
    {
      m_Parent.SetCountUninitialized(uiCount);
      for (plUInt32 i = 0; i < uiCount; ++i)
        m_Parent[i] = i;
    }

    plUInt32 Find(plUInt32 x)
    {
      while (m_Parent[x] != x)
      {
        m_Parent[x] = m_Parent[m_Parent[x]];
        x = m_Parent[x];
      }
      return x;
    }

    void Unite(plUInt32 a, plUInt32 b)
    {
      a = Find(a);
      b = Find(b);

      // the lower index becomes the root, so results never depend on visiting order
      if (a < b)
        m_Parent[b] = a;
      else if (b < a)
        m_Parent[a] = b;
    }
  };

  /// \brief Turns union-find roots into islands, ordered by their lowest face index.
  void CollectIslands(const plEditableMesh& mesh, UnionFind& ref_uf, plMeshUVIslands& out_islands);

  /// \brief Charts from xatlas over the mesh's triangulated faces, as one chart index per face
  /// (plInvalidIndex for internal faces). False when xatlas produced nothing usable.
  bool ComputeAtlasCharts(const plEditableMesh& mesh, plDynamicArray<plUInt32>& out_chartOfFace);

  /// \brief One island handed to the packer: its UV triangles (corner UVs, three per triangle).
  struct PackIsland
  {
    plDynamicArray<plVec2> m_Triangles;
  };

  /// \brief Packs islands with xatlas into 0..1 (uniform scale for all, optional rotation per island) and
  /// returns the transform of each. False when xatlas could not fit them into one atlas.
  bool PackWithAtlas(plArrayPtr<const PackIsland> islands, const plMeshUVPackOptions& options, plDynamicArray<plMeshUVTransform>& out_transforms);

  /// \brief Least-squares 2D affine transform from points to points (pairs in order).
  plMeshUVTransform FitTransform2D(plArrayPtr<const plVec2> from, plArrayPtr<const plVec2> to);

  /// \brief Whether two UV triangles (three points each) overlap; touching does not count.
  bool UvTrianglesOverlap(const plVec2* a, const plVec2* b);
} // namespace plMeshUVInternal
