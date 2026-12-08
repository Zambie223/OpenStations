using System.Globalization;
using System.Text;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;

/// Writes LOD0 of a static mesh as Wavefront OBJ. Positions stay in raw Unreal space
/// (centimetres, Z-up, left-handed); the remix scripts own any axis conversion so it is done in one place.
/// Each vertex carries its UV0 and normal (vertex i = vt i = vn i). Each section starts a group whose usemtl names the
/// section's material by its full object path, so an importer can point the slot at the game's own material.
static class ObjWriter
{
    public static string Write(UStaticMesh mesh, string path)
    {
        var lod = mesh.RenderData?.LODs?.FirstOrDefault() ?? throw new InvalidDataException($"{mesh.Name}: no render data");
        var verts = lod.PositionVertexBuffer!.Verts;
        var uvs = lod.VertexBuffer!.UV;
        var idx = lod.IndexBuffer!;
        var inv = CultureInfo.InvariantCulture;
        var sb = new StringBuilder();
        sb.AppendLine($"# {mesh.Name} LOD0, raw UE coordinates (cm, Z-up, left-handed)");
        foreach (var v in verts) sb.AppendLine(string.Create(inv, $"v {v.X} {v.Y} {v.Z}"));
        foreach (var uv in uvs) sb.AppendLine(string.Create(inv, $"vt {uv.UV[0].U} {1 - uv.UV[0].V}"));
        foreach (var uv in uvs)
        {
            var n = (CUE4Parse.UE4.Objects.Core.Math.FVector) uv.Normal[2]; // TangentZ = the vertex normal
            sb.AppendLine(string.Create(inv, $"vn {n.X} {n.Y} {n.Z}"));
        }
        var materials = mesh.StaticMaterials ?? Array.Empty<FStaticMaterial>();
        int tris = 0;
        foreach (var section in lod.Sections)
        {
            var material = section.MaterialIndex < materials.Length
                ? materials[section.MaterialIndex].MaterialInterface?.ResolvedObject?.GetPathName() ?? "None"
                : "None";
            sb.AppendLine($"g material_{section.MaterialIndex}");
            sb.AppendLine($"usemtl {material}");
            for (int t = 0; t < section.NumTriangles; t++)
            {
                int b = section.FirstIndex + t * 3;
                int a0 = idx[b] + 1, a1 = idx[b + 1] + 1, a2 = idx[b + 2] + 1;
                sb.AppendLine($"f {a0}/{a0}/{a0} {a1}/{a1}/{a1} {a2}/{a2}/{a2}");
                tris++;
            }
        }
        File.WriteAllText(path, sb.ToString());
        var bounds = mesh.RenderData!.Bounds!;
        return string.Create(inv, $"{verts.Length} verts, {tris} tris, {lod.Sections.Length} sections, bounds origin {bounds.Origin} extent {bounds.BoxExtent}");
    }
}
