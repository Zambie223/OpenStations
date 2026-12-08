using System.Text;

/// Satisfactory's shipped CommunityResources/FactoryGame.usmap (usmap v1, uncompressed) writes
/// OptionalProperty (type 0x1C) with no inner type, while CUE4Parse expects one. CUE4Parse then
/// misreads every struct after the first optional property. This rewrites a copy where each optional property
/// gets an explicit Unknown (0xFF) inner type. The game's own file is never modified.
static class UsmapFixer
{
    const byte Array = 8, Struct = 9, Map = 24, Set = 25, Enum = 26, Optional = 28, Unknown = 0xFF;

    public static string EnsureFixedCopy(string source, string cacheDir)
    {
        Directory.CreateDirectory(cacheDir);
        var dest = Path.Combine(cacheDir, "FactoryGame.cue4parse.usmap");
        if (File.Exists(dest) && File.GetLastWriteTimeUtc(dest) >= File.GetLastWriteTimeUtc(source))
            return dest;
        File.WriteAllBytes(dest, Fix(File.ReadAllBytes(source), out var count));
        Console.Error.WriteLine($"usmap: wrote CUE4Parse-compatible copy ({count} optional properties patched) -> {dest}");
        return dest;
    }

    static byte[] Fix(byte[] d, out int patched)
    {
        var r = new BinaryReader(new MemoryStream(d));
        if (r.ReadUInt16() != 0x30C4) throw new InvalidDataException("usmap: bad magic");
        var version = r.ReadByte();
        if (version != 1) throw new InvalidDataException($"usmap: expected version 1, got {version}; re-check the format before patching");
        if (r.ReadInt32() != 0) { r.ReadInt32(); r.ReadInt32(); var n = r.ReadInt32(); r.BaseStream.Position += n * 20L; r.ReadUInt32(); }
        var compPos = r.BaseStream.Position;
        if (r.ReadByte() != 0) throw new InvalidDataException("usmap: compressed payloads are not handled");
        var size = r.ReadUInt32();
        if (r.ReadUInt32() != size) throw new InvalidDataException("usmap: size mismatch");
        var bodyStart = (int) r.BaseStream.Position;
        var body = new BinaryReader(new MemoryStream(d, bodyStart, (int) size));
        var outBody = new MemoryStream();
        var w = new BinaryWriter(outBody);
        int count = 0;

        // names
        var names = body.ReadUInt32(); w.Write(names);
        for (var i = 0; i < names; i++) { var len = body.ReadByte(); w.Write(len); w.Write(body.ReadBytes(len)); }
        // enums
        var enums = body.ReadUInt32(); w.Write(enums);
        for (var i = 0; i < enums; i++) { w.Write(body.ReadInt32()); var k = body.ReadByte(); w.Write(k); w.Write(body.ReadBytes(4 * k)); }
        // structs
        var structs = body.ReadUInt32(); w.Write(structs);
        for (var i = 0; i < structs; i++)
        {
            w.Write(body.ReadInt32()); w.Write(body.ReadInt32());
            w.Write(body.ReadUInt16()); var serializable = body.ReadUInt16(); w.Write(serializable);
            for (var j = 0; j < serializable; j++)
            {
                w.Write(body.ReadUInt16()); w.Write(body.ReadByte()); w.Write(body.ReadInt32());
                CopyType(body, w, ref count);
            }
        }
        // anything after the structs (extensions) is copied unchanged
        w.Write(body.ReadBytes((int) (body.BaseStream.Length - body.BaseStream.Position)));

        var output = new MemoryStream();
        output.Write(d, 0, (int) compPos);
        var ow = new BinaryWriter(output);
        ow.Write((byte) 0); ow.Write((uint) outBody.Length); ow.Write((uint) outBody.Length);
        outBody.Position = 0; outBody.CopyTo(output);
        output.Write(d, bodyStart + (int) size, d.Length - bodyStart - (int) size);
        patched = count;
        return output.ToArray();
    }

    static void CopyType(BinaryReader r, BinaryWriter w, ref int count)
    {
        var t = r.ReadByte(); w.Write(t);
        switch (t)
        {
            case Enum: CopyType(r, w, ref count); w.Write(r.ReadInt32()); break;
            case Struct: w.Write(r.ReadInt32()); break;
            case Array: case Set: CopyType(r, w, ref count); break;
            case Map: CopyType(r, w, ref count); CopyType(r, w, ref count); break;
            case Optional: w.Write(Unknown); count++; break;
        }
    }
}
