// The parts of a Fallout4.exe the matcher reads: its sections, its functions (.pdata, with each function's chained
// pieces put together, and the leaf functions calls point at) and a small x64 instruction decoder, enough to tell the
// bytes that move between builds (branch targets, RIP-relative displacements) from the rest.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

public struct Insn
{
    public int Rva;
    public byte Len;
    public uint Op;        // what it does, with registers, displacements and immediates left out
    public byte RelAt, RelSize;    // a branch's relative target
    public byte DispAt, DispSize;  // a ModRM displacement
    public byte ImmAt, ImmSize;
    public bool RipRel;
    public int Target;     // the RVA a branch or a RIP-relative operand points at, or 0
    public long Imm;
    public int Disp;
    public byte Base;      // the displacement's base register, 255 for none
    public bool Call, Jump, Cond, Ret;
}

public sealed class Function
{
    public int Rva;
    public List<Insn> Insns = new List<Insn>();
    public int Bytes;
    public List<int> Calls = new List<int>();      // in order, tail jumps out of the function included
    public List<int> Data = new List<int>();       // RIP-relative targets in order (strings, globals, vtables, functions taken as pointers)
    public List<string> Strings = new List<string>();
    public HashSet<long> Imms = new HashSet<long>();
    public HashSet<int> Disps = new HashSet<int>();
    public ulong Masked;   // every byte, with branch targets and RIP displacements zeroed
    public ulong Shape;    // the operations alone
    public List<int> Callers = new List<int>();
}

public sealed class Image
{
    public byte[] File;
    public string Name;
    struct Section { public string Name; public int Va, Size, Raw, RawSize; public bool Code; }
    readonly List<Section> sections = new List<Section>();
    public Dictionary<int, Function> Functions = new Dictionary<int, Function>();
    public int[] Starts;
    public int EntropyProbe;

    public Image(string path)
    {
        Name = Path.GetFileName(path);
        File = System.IO.File.ReadAllBytes(path);
        int pe = BitConverter.ToInt32(File, 0x3C);
        int count = BitConverter.ToUInt16(File, pe + 6), optional = BitConverter.ToUInt16(File, pe + 20);
        for (int i = 0; i < count; i++)
        {
            int at = pe + 24 + optional + i * 40;
            sections.Add(new Section
            {
                Name = Encoding.ASCII.GetString(File, at, 8).TrimEnd('\0'),
                Size = BitConverter.ToInt32(File, at + 8), Va = BitConverter.ToInt32(File, at + 12),
                RawSize = BitConverter.ToInt32(File, at + 16), Raw = BitConverter.ToInt32(File, at + 20),
                Code = (BitConverter.ToUInt32(File, at + 36) & 0x20000000) != 0
            });
        }
    }

    public int Offset(int rva)
    {
        foreach (var s in sections)
            if (rva >= s.Va && rva < s.Va + Math.Min(s.Size, s.RawSize)) return rva - s.Va + s.Raw;
        return -1;
    }

    public bool IsCode(int rva) { return sections.Any(s => s.Code && rva >= s.Va && rva < s.Va + s.Size); }
    public bool Has(int rva) { return sections.Any(s => rva >= s.Va && rva < s.Va + s.Size); }
    public string SectionName(int rva) { foreach (var s in sections) if (rva >= s.Va && rva < s.Va + s.Size) return s.Name; return ""; }

    // The entropy of the first code section, in bits a byte: an exe still wrapped by Steam reads near 8.
    public double CodeEntropy()
    {
        var s = sections.First(x => x.Code);
        var n = new long[256];
        int len = Math.Min(s.RawSize, 4 << 20);
        for (int i = 0; i < len; i++) n[File[s.Raw + i]]++;
        double e = 0;
        foreach (var c in n) if (c > 0) { double p = (double)c / len; e -= p * Math.Log(p, 2); }
        return e;
    }

    public string StringAt(int rva)
    {
        if (IsCode(rva)) return null;
        int at = Offset(rva);
        if (at < 0) return null;
        int end = at;
        while (end < File.Length && end - at < 200 && File[end] >= 0x20 && File[end] < 0x7F) end++;
        if (end - at < 4 || end >= File.Length || File[end] != 0) return null;
        return Encoding.ASCII.GetString(File, at, end - at);
    }

    public ulong QwordAt(int rva) { int at = Offset(rva); return at < 0 || at + 8 > File.Length ? 0 : BitConverter.ToUInt64(File, at); }

    // ---- functions

    public void LoadFunctions()
    {
        var pdata = sections.First(s => s.Name == ".pdata");
        var pieces = new SortedDictionary<int, List<int[]>>();  // the function's start -> its [begin, end) pieces
        for (int at = pdata.Raw; at + 12 <= pdata.Raw + Math.Min(pdata.Size, pdata.RawSize); at += 12)
        {
            int begin = BitConverter.ToInt32(File, at), end = BitConverter.ToInt32(File, at + 4), unwind = BitConverter.ToInt32(File, at + 8);
            if (begin == 0) break;
            int root = begin;
            // a chained piece names the piece it continues after its unwind codes
            for (int depth = 0; depth < 32; depth++)
            {
                int u = Offset(unwind);
                if (u < 0 || (File[u] >> 3 & 4) == 0) break;
                int codes = File[u + 2];
                int chain = u + 4 + ((codes + 1) & ~1) * 2;
                root = BitConverter.ToInt32(File, chain);
                unwind = BitConverter.ToInt32(File, chain + 8);
            }
            List<int[]> list;
            if (!pieces.TryGetValue(root, out list)) pieces[root] = list = new List<int[]>();
            list.Add(new[] { begin, end });
        }
        foreach (var p in pieces)
            Functions[p.Key] = Decode(p.Key, p.Value.OrderBy(x => x[0] == p.Key ? 0 : x[0]).ToList());

        // leaf functions have no unwind data: whatever a call or a tail jump points at outside every known function
        var covered = pieces.Values.SelectMany(v => v).OrderBy(x => x[0]).ToArray();
        var begins = covered.Select(x => x[0]).ToArray();
        Func<int, bool> inside = rva =>
        {
            int i = Array.BinarySearch(begins, rva);
            if (i >= 0) return true;
            i = ~i - 1;
            return i >= 0 && rva < covered[i][1];
        };
        var queue = new Queue<int>(Functions.Values.SelectMany(f => f.Calls).Distinct());
        while (queue.Count > 0)
        {
            int rva = queue.Dequeue();
            if (Functions.ContainsKey(rva) || inside(rva) || !IsCode(rva) || Offset(rva) < 0) continue;
            var f = Decode(rva, null);
            Functions[rva] = f;
            foreach (var c in f.Calls) queue.Enqueue(c);
        }
        Starts = Functions.Keys.OrderBy(x => x).ToArray();
        foreach (var f in Functions.Values)
            foreach (var c in f.Calls.Distinct())
            {
                Function g;
                if (Functions.TryGetValue(c, out g)) g.Callers.Add(f.Rva);
            }
    }

    // A leaf function found by its address alone (a target nothing calls directly).
    public Function Leaf(int rva)
    {
        Function f;
        if (Functions.TryGetValue(rva, out f)) return f;
        if (!IsCode(rva) || Offset(rva) < 0) return null;
        return Functions[rva] = Decode(rva, null);
    }

    Function Decode(int start, List<int[]> pieces)
    {
        var f = new Function { Rva = start };
        if (pieces != null)
        {
            foreach (var piece in pieces)
                for (int rva = piece[0]; rva < piece[1];)
                {
                    var i = DecodeOne(rva);
                    if (i.Len == 0) break;
                    f.Insns.Add(i);
                    rva += i.Len;
                }
        }
        else
        {
            // no unwind data: to the first return or jump that no earlier branch jumps past
            int reach = start;
            for (int rva = start; rva < start + 0x1000;)
            {
                var i = DecodeOne(rva);
                if (i.Len == 0) break;
                f.Insns.Add(i);
                rva += i.Len;
                if (i.Jump && i.RelSize > 0 && i.Target > reach && i.Target < start + 0x1000) reach = i.Target;
                if ((i.Ret || (i.Jump && !i.Cond)) && rva > reach) break;
            }
        }
        Summarize(f, pieces);
        return f;
    }

    void Summarize(Function f, List<int[]> pieces)
    {
        ulong masked = 14695981039346656037UL, shape = 14695981039346656037UL;
        Func<int, bool> own = rva => pieces == null ? f.Insns.Count > 0 && rva >= f.Rva && rva <= f.Insns[f.Insns.Count - 1].Rva : pieces.Any(p => rva >= p[0] && rva < p[1]);
        foreach (var i in f.Insns)
        {
            f.Bytes += i.Len;
            masked = HashInsn(masked, i);
            shape = Hash(shape, i.Op);
            if (i.Call && i.Target != 0 && !i.RipRel) f.Calls.Add(i.Target);
            else if (i.Jump && !i.Cond && i.RelSize == 4 && !own(i.Target)) f.Calls.Add(i.Target);
            if (i.RipRel && i.Target != 0)
            {
                f.Data.Add(i.Target);
                var s = StringAt(i.Target);
                if (s != null) f.Strings.Add(s);
            }
            if (i.ImmSize > 0 && (i.Imm > 0x40 || i.Imm < -0x40) && !i.Call && !i.Jump) f.Imms.Add(i.Imm);
            if (i.DispSize > 0 && !i.RipRel && i.Base != 4 && i.Base != 5 && i.Disp > 0x10) f.Disps.Add(i.Disp);
        }
        f.Masked = masked;
        f.Shape = shape;
    }

    public static ulong Hash(ulong h, ulong v) { return unchecked((h ^ v) * 1099511628211UL); }

    public ulong HashInsn(ulong h, Insn i)
    {
        int at = Offset(i.Rva);
        for (int k = 0; k < i.Len; k++)
        {
            bool mask = (i.RelSize > 0 && k >= i.RelAt && k < i.RelAt + i.RelSize) || (i.RipRel && k >= i.DispAt && k < i.DispAt + 4);
            h = Hash(h, mask ? 0x100UL : File[at + k]);
        }
        return h;
    }

    // ---- the decoder

    static readonly bool[] One = Table(new[] {
        "00-03", "08-0B", "10-13", "18-1B", "20-23", "28-2B", "30-33", "38-3B", "63", "69", "6B", "80-8F", "C0-C1", "C6-C7", "D0-D3", "D8-DF", "F6-F7", "FE-FF" });
    static readonly bool[] TwoNoModRm = Table(new[] { "05-09", "0B", "0E", "30-37", "77", "80-8F", "A0-A2", "A8-AA", "C8-CF" });

    static bool[] Table(string[] ranges)
    {
        var t = new bool[256];
        foreach (var r in ranges)
        {
            var p = r.Split('-');
            int a = Convert.ToInt32(p[0], 16), b = p.Length > 1 ? Convert.ToInt32(p[1], 16) : a;
            for (int i = a; i <= b; i++) t[i] = true;
        }
        return t;
    }

    public Insn DecodeOne(int rva)
    {
        var i = new Insn { Rva = rva, Base = 255 };
        int start = Offset(rva);
        if (start < 0 || start + 16 > File.Length) return i;
        int p = start;
        bool opSize = false, rexW = false, vex = false;
        int rex = 0, map = 0, prefix = 0;
        for (; p < start + 14; p++)
        {
            byte b = File[p];
            if (b == 0x66) { opSize = true; prefix = prefix == 0 ? 0x66 : prefix; }
            else if (b == 0xF2 || b == 0xF3) prefix = b;
            else if (b == 0x67 || b == 0xF0 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65) { }
            else break;
        }
        if ((File[p] & 0xF0) == 0x40) { rex = File[p]; rexW = (rex & 8) != 0; p++; }
        byte op = File[p++];
        if (op == 0xC4 || op == 0xC5)
        {
            vex = true;
            if (op == 0xC5) { map = 1; int b1 = File[p++]; prefix = b1 & 3; }
            else { int b1 = File[p++], b2 = File[p++]; map = b1 & 0x1F; rexW = (b2 & 0x80) != 0; prefix = b2 & 3; rex = (b1 & 0x20) == 0 ? 1 : 0; }
            op = File[p++];
        }
        else if (op == 0x0F)
        {
            op = File[p++];
            if (op == 0x38) { map = 2; op = File[p++]; }
            else if (op == 0x3A) { map = 3; op = File[p++]; }
            else map = 1;
        }

        bool modrm;
        int imm = 0, rel = 0, immz = opSize ? 2 : 4;
        if (map == 0)
        {
            modrm = One[op];
            if (op < 0x40 && (op & 7) == 4) imm = 1;
            else if (op < 0x40 && (op & 7) == 5) imm = immz;
            else if (op == 0x68 || op == 0x69 || op == 0x81 || op == 0xA9 || op == 0xC7) imm = immz;
            else if (op == 0x6A || op == 0x6B || op == 0x80 || op == 0x82 || op == 0x83 || op == 0xA8 || op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xCD || (op >= 0xB0 && op <= 0xB7) || (op >= 0xE4 && op <= 0xE7)) imm = 1;
            else if (op >= 0xB8 && op <= 0xBF) imm = rexW ? 8 : immz;
            else if (op >= 0xA0 && op <= 0xA3) imm = 8;
            else if (op == 0xC2 || op == 0xCA) imm = 2;
            else if (op == 0xC8) imm = 3;
            else if ((op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3) || op == 0xEB) rel = 1;
            else if (op == 0xE8 || op == 0xE9) rel = 4;
        }
        else if (map == 1)
        {
            modrm = !TwoNoModRm[op];
            if ((op >= 0x70 && op <= 0x73) || op == 0xA4 || op == 0xAC || op == 0xBA || op == 0xC2 || (op >= 0xC4 && op <= 0xC6)) imm = 1;
            else if (op >= 0x80 && op <= 0x8F && !vex) rel = 4;
        }
        else { modrm = true; if (map == 3) imm = 1; }

        int reg = 0, mod = 3;
        if (modrm)
        {
            byte m = File[p++];
            mod = m >> 6;
            reg = (m >> 3) & 7;
            int rm = m & 7, disp = 0;
            if (mod != 3)
            {
                i.Base = (byte)(rm | ((rex & 1) << 3));
                if (rm == 4)
                {
                    byte sib = File[p++];
                    i.Base = (byte)((sib & 7) | ((rex & 1) << 3));
                    if (mod == 0 && (sib & 7) == 5) { disp = 4; i.Base = 255; }
                }
                else if (mod == 0 && rm == 5) { disp = 4; i.RipRel = true; i.Base = 255; }
                if (mod == 1) disp = 1;
                if (mod == 2) disp = 4;
            }
            if (disp > 0)
            {
                i.DispAt = (byte)(p - start); i.DispSize = (byte)disp;
                i.Disp = disp == 1 ? (sbyte)File[p] : BitConverter.ToInt32(File, p);
                p += disp;
            }
            if (map == 0 && (op == 0xF6 || op == 0xF7) && reg < 2) imm = op == 0xF6 ? 1 : immz;
        }
        if (imm > 0)
        {
            i.ImmAt = (byte)(p - start); i.ImmSize = (byte)imm;
            i.Imm = imm == 1 ? (sbyte)File[p] : imm == 2 ? BitConverter.ToInt16(File, p) : imm == 8 ? BitConverter.ToInt64(File, p) : BitConverter.ToInt32(File, p);
            p += imm;
        }
        if (rel > 0)
        {
            i.RelAt = (byte)(p - start); i.RelSize = (byte)rel;
            int d = rel == 1 ? (sbyte)File[p] : BitConverter.ToInt32(File, p);
            p += rel;
            i.Target = rva + (p - start) + d;
        }
        i.Len = (byte)(p - start);
        if (i.RipRel) i.Target = rva + i.Len + i.Disp;
        i.Call = map == 0 && (op == 0xE8 || (op == 0xFF && reg == 2));
        i.Jump = (map == 0 && (op == 0xE9 || op == 0xEB || (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3) || (op == 0xFF && reg == 4))) || (map == 1 && op >= 0x80 && op <= 0x8F && !vex);
        i.Cond = i.Jump && op != 0xE9 && op != 0xEB && !(map == 0 && op == 0xFF);
        i.Ret = map == 0 && (op == 0xC3 || op == 0xC2);
        // the operation: opcode, map, the group's extension, 64-bit or not, register or memory
        bool group = map == 0 && (op == 0x80 || op == 0x81 || op == 0x83 || op == 0xC0 || op == 0xC1 || (op >= 0xD0 && op <= 0xD3) || op == 0xF6 || op == 0xF7 || op == 0xFF || op == 0xFE) || (map == 1 && op == 0xBA);
        uint opcode = op;
        if (map == 0 && op == 0x81) opcode = 0x83;                      // the same operation with a longer constant
        if (map == 0 && op == 0xEB) opcode = 0xE9;                      // short and near jumps
        if (map == 0 && op >= 0x70 && op <= 0x7F) { opcode = (uint)(0x80 + (op & 15)); map = 1; }
        if (map == 0 && op >= 0x50 && op <= 0x5F) opcode = (uint)(op & 0xF8);
        if (map == 0 && op >= 0xB0 && op <= 0xBF) opcode = (uint)(op & 0xF8);
        i.Op = opcode | (uint)map << 8 | (uint)(group ? reg + 1 : 0) << 11 | (rexW ? 1u << 15 : 0) | (modrm && mod == 3 ? 1u << 16 : 0) | (uint)(vex ? prefix + 1 : prefix == 0xF2 ? 6 : prefix == 0xF3 ? 7 : prefix == 0x66 ? 8 : 0) << 17 | (vex ? 1u << 21 : 0);
        return i;
    }
}
