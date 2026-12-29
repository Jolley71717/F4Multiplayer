// Matches the engine addresses the plugin uses in one Fallout4.exe (1.11.240) to another (old-gen 1.10.163), and
// sorts them: (a) already known on old-gen (CommonLibF4's numbers, or the same ID in old-gen's Address Library),
// (b) found by this tool, (c) left to reverse by hand. It reads the two exes and Address Libraries where they are and
// writes IDs, names and counts only: nothing of either game goes into its output. run.ps1 builds and runs it.
//
// Two ways of matching, reported apart:
//   signatures: a function's bytes with branch targets and RIP-relative displacements blanked: the whole function, its
//               first instructions, or runs of instructions inside it, found once only in the other exe.
//   graph:      from those and other sure pairs (IDs both libraries share, strings one function uses, RTTI vtables),
//               what a matched pair calls, reads and is called by, in order, round after round.
// Accuracy is measured against pairs the tool never sees: CommonLibF4's own old-gen and Anniversary numbers.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;

public sealed class Library
{
    public Dictionary<long, int> Rva = new Dictionary<long, int>();
    public Dictionary<int, long> Id = new Dictionary<int, long>();
    public Library(string path)
    {
        using (var r = new BinaryReader(System.IO.File.OpenRead(path)))
        {
            ulong n = r.ReadUInt64();
            for (ulong i = 0; i < n; i++)
            {
                long id = r.ReadInt64();
                int rva = (int)r.ReadInt64();
                Rva[id] = rva;
                if (!Id.ContainsKey(rva)) Id[rva] = id;
            }
        }
    }
}

public sealed class Target
{
    public long Ae;
    public long Og;          // CommonLibF4's or the plugin's own old-gen number, 0 for none
    public string Name = "";
    public string Source = "";  // plugin, commonlib, vtable
    public string Where = "";
}

public sealed class Pairing
{
    public int New, Old;
    public HashSet<string> Evidence = new HashSet<string>();
}

public static class Program
{
    static Image N, O;
    static Library NL, OL;
    static readonly Dictionary<int, Pairing> byNew = new Dictionary<int, Pairing>();
    static readonly Dictionary<int, Pairing> byOld = new Dictionary<int, Pairing>();

    public static int Main(string[] args)
    {
        var a = new Dictionary<string, string>();
        for (int i = 0; i + 1 < args.Length; i += 2) a[args[i].TrimStart('-')] = args[i + 1];
        foreach (var need in new[] { "repo", "new-exe", "old-exe", "new-bin", "old-bin", "out" })
            if (!a.ContainsKey(need)) { Console.Error.WriteLine("missing -" + need); return 2; }

        NL = new Library(a["new-bin"]);
        OL = new Library(a["old-bin"]);
        N = new Image(a["new-exe"]);
        O = new Image(a["old-exe"]);
        if (O.CodeEntropy() > 7.5)
        {
            Console.Error.WriteLine("The old exe's code is encrypted (Steam's wrapper): give a copy with its code decoded (tools/oldgen/README.md).");
            return 2;
        }
        Directory.CreateDirectory(a["out"]);

        var truth = new List<Target>();
        var targets = Inventory(a["repo"], a.ContainsKey("dll") ? a["dll"] : null, truth);
        Console.WriteLine("IDs: " + targets.Count + " (" + string.Join(", ", targets.GroupBy(t => t.Source).Select(g => g.Count() + " " + g.Key)) + ")");

        N.LoadFunctions();
        O.LoadFunctions();
        Console.WriteLine("functions: new " + N.Functions.Count + ", old " + O.Functions.Count);

        var functionTargets = targets.Where(t => NL.Rva.ContainsKey(t.Ae) && N.IsCode(NL.Rva[t.Ae])).ToList();
        var targetRvas = functionTargets.Select(t => NL.Rva[t.Ae]).Distinct().ToList();
        foreach (var r in targetRvas) N.Leaf(r);
        // the truth pairs: CommonLibF4's two numbers, both code, and not a shared ID (those are seeds)
        var pairs = truth.Where(t => t.Og != 0 && t.Og != t.Ae && NL.Rva.ContainsKey(t.Ae) && OL.Rva.ContainsKey(t.Og) && !OL.Rva.ContainsKey(t.Ae))
            .Select(t => new[] { NL.Rva[t.Ae], OL.Rva[t.Og] })
            .Where(p => N.IsCode(p[0]) && O.IsCode(p[1]))
            .GroupBy(p => p[0]).Where(g => g.Select(p => p[1]).Distinct().Count() == 1).Select(g => g.First()).ToList();
        foreach (var p in pairs) { N.Leaf(p[0]); O.Leaf(p[1]); }

        // ---- signatures alone
        var asked = targetRvas.Union(pairs.Select(p => p[0])).Where(r => N.Functions.ContainsKey(r)).ToList();
        var signatures = Signatures(asked);
        var report = new StringBuilder();
        report.AppendLine("truth pairs (CommonLibF4's old-gen and 1.11.240 numbers): " + pairs.Count);
        Score(report, "signatures", targetRvas, pairs, r => signatures.ContainsKey(r) ? signatures[r] : (int?)null);
        foreach (var kind in new[] { "bytes", "start", "inside" })
            report.AppendLine("  by " + kind + ": " + targetRvas.Count(r => sigKind.ContainsKey(r) && sigKind[r] == kind) + " of the plugin's and CommonLibF4's functions");

        // ---- seeds and the graph
        int carried = 0;
        foreach (var kv in NL.Rva)
        {
            int old;
            if (OL.Rva.TryGetValue(kv.Key, out old) && N.Functions.ContainsKey(kv.Value) && O.Functions.ContainsKey(old)) { Take(kv.Value, old, "id"); carried++; }
        }
        report.AppendLine("seeds: " + carried + " IDs both libraries share");
        // signatures over the whole exe for the seeds (only full-length ones are sure enough)
        foreach (var s in WholeFunctionMatches()) Take(s.Key, s.Value, "bytes");
        foreach (var s in signatures) Take(s.Key, s.Value, "sig");
        Console.WriteLine("after signatures: " + byNew.Count);
        SeedStrings();
        Console.WriteLine("after strings: " + byNew.Count);
        SeedVtables();
        Console.WriteLine("after vtables: " + byNew.Count);
        for (int round = 0; round < 30; round++)
        {
            int got = Propagate();
            Console.WriteLine("round " + round + ": +" + got + " = " + byNew.Count);
            if (got == 0) break;
        }

        Func<int, int?> found = r => byNew.ContainsKey(r) ? byNew[r].Old : (int?)null;
        Score(report, "with the graph", targetRvas, pairs, found);
        foreach (var level in new[] { "high", "medium", "low" })
        {
            var at = pairs.Where(p => byNew.ContainsKey(p[0]) && Confidence(p[0]) == level).ToList();
            report.AppendLine("  " + level + " confidence: " + at.Count(p => byNew[p[0]].Old == p[1]) + " right of " + at.Count + " checked");
        }

        Write(a["out"], targets, report);
        var sites = a.ContainsKey("sites") ? a["sites"] : Path.Combine(a["repo"], "tools", "oldgen", "sites.tsv");
        if (System.IO.File.Exists(sites)) Sites(a["out"], sites, report);
        var slots = Path.Combine(a["repo"], "tools", "oldgen", "slots.tsv");
        if (System.IO.File.Exists(slots)) CheckSlots(a["out"], slots, report);
        System.IO.File.WriteAllText(Path.Combine(a["out"], "report.txt"), report.ToString());
        Console.WriteLine();
        Console.WriteLine(report.ToString());
        return 0;
    }

    static void Score(StringBuilder report, string name, List<int> targets, List<int[]> pairs, Func<int, int?> found)
    {
        int mapped = targets.Count(r => found(r) != null);
        var checkedPairs = pairs.Where(p => found(p[0]) != null).ToList();
        int right = checkedPairs.Count(p => found(p[0]) == p[1]);
        report.AppendLine(name + ": " + mapped + " of " + targets.Count + " target functions mapped (" + Percent(mapped, targets.Count) + "); on truth pairs " +
            right + " right of " + checkedPairs.Count + " mapped (" + Percent(right, checkedPairs.Count) + " precision, " + Percent(right, pairs.Count) + " found)");
    }

    static string Percent(int a, int b) { return b == 0 ? "-" : (100.0 * a / b).ToString("0.0") + "%"; }

    // ---- the inventory

    static List<Target> Inventory(string repo, string dll, List<Target> truth)
    {
        var all = new Dictionary<string, Target>();
        var byAe = new Dictionary<long, Target>();

        // CommonLibF4's tables: VariantID{ og, ae } or { og, ng, ae } for functions and globals, ID(n) for vtables and RTTI
        var library = new List<Target>();
        var include = Path.Combine(repo, "lib", "commonlibf4", "include", "RE");
        var entry = new Regex(@"inline\s+constexpr\s+REL::VariantID\s+(\w+)\s*\{\s*([\d,\s]+)\}");
        var space = new Regex(@"^\s*namespace\s+(\w+)");
        var stack = new List<string>();
        foreach (var line in System.IO.File.ReadAllLines(Path.Combine(include, "IDs.h")))
        {
            var ns = space.Match(line);
            if (ns.Success) { stack.Add(ns.Groups[1].Value); continue; }
            if (line.Trim() == "}" && stack.Count > 0) { stack.RemoveAt(stack.Count - 1); continue; }
            var m = entry.Match(line);
            if (!m.Success) continue;
            var v = m.Groups[2].Value.Split(',').Where(x => x.Trim() != "").Select(x => long.Parse(x.Trim())).ToArray();
            var t = new Target { Og = v.Length > 1 ? v[0] : 0, Ae = v[v.Length - 1], Name = string.Join("::", stack.Skip(1).Concat(new[] { m.Groups[1].Value })), Source = "commonlib" };
            library.Add(t);
            truth.Add(t);
        }
        // a number fork maps for the plugin's own IDs too
        var mapped = library.Where(t => t.Og != 0).GroupBy(t => t.Ae).ToDictionary(g => g.Key, g => g.First().Og);

        // the plugin's own: every number in its source (comments left out) that 1.11.240's Address Library knows as an
        // ID, written as an ID or as a row of a table of IDs
        var named = new Regex(@"([A-Za-z_]\w*)\s*(?:=\s*|[\{\(]\s*)(?:\d+\s*,\s*\d+\s*,\s*)?$");
        var number = new Regex(@"(?<![\w.'])(\d{5,7})(?![\w.'])");
        var three = new Regex(@"(\d+)\s*,\s*\d+\s*,\s*$");
        // (not the version check's own table, EngineIds, which repeats them beside other games' numbers)
        foreach (var file in Directory.GetFiles(Path.Combine(repo, "src"), "*.*", SearchOption.AllDirectories).Where(f => f.EndsWith(".cpp") || f.EndsWith(".h")).Where(f => !Path.GetFileName(f).StartsWith("EngineIds") && !Path.GetFileName(f).StartsWith("EngineCheck")).OrderBy(f => f))
        {
            var text = System.IO.File.ReadAllText(file);
            text = Regex.Replace(text, @"/\*.*?\*/", m => new string('\n', m.Value.Count(c => c == '\n')), RegexOptions.Singleline);
            var lines = text.Split('\n');
            for (int n = 0; n < lines.Length; n++)
            {
                var line = Regex.Replace(lines[n], @"//.*$", "");
                foreach (Match m in number.Matches(line))
                {
                    long id = long.Parse(m.Groups[1].Value);
                    var before = line.Substring(0, m.Index);
                    bool asId = Regex.IsMatch(before, @"REL::ID\b[^;]*[\{\(]\s*(\d+\s*,\s*\d+\s*,\s*)?$") || (id >= 2000000 && id < 5000000 && Regex.IsMatch(before, @"(\b[A-Z_]*ID[A-Z_]*\s*=\s*|IS_VALID_IMPACT\s*=\s*|\{\s*|,\s*)$")) ||
                                (id >= 2000000 && id < 5000000 && Regex.IsMatch(line, @"std::uint64_t\s+\w+\s*=\s*\d+"));
                    if (!asId || !NL.Rva.ContainsKey(id) || byAe.ContainsKey(id)) continue;
                    var name = named.Match(before);
                    var og = three.Match(before);
                    var rel = file.Substring(repo.Length).TrimStart('\\', '/').Replace('\\', '/');
                    var t = new Target { Ae = id, Name = name.Success && name.Groups[1].Value != "ID" ? name.Groups[1].Value : "", Source = "plugin", Where = rel + ":" + (n + 1) };
                    if (og.Success && og.Groups[1].Value != "0") t.Og = long.Parse(og.Groups[1].Value);
                    else if (mapped.ContainsKey(id)) t.Og = mapped[id];
                    byAe[id] = t;
                }
            }
            // vtables the plugin names
            var vt = new Regex(@"RE::VTABLE::(\w+)(?:\[(\d+)\])?");
            foreach (var line in lines.Select(l => Regex.Replace(l, @"//.*$", "")))
                foreach (Match m in vt.Matches(line))
                    all["vtable:" + m.Groups[1].Value + ":" + (m.Groups[2].Success ? m.Groups[2].Value : "0")] = new Target { Name = m.Groups[1].Value + "[" + (m.Groups[2].Success ? m.Groups[2].Value : "*") + "]", Source = "vtable", Where = file.Substring(repo.Length).TrimStart('\\', '/').Replace('\\', '/') };
        }
        var vtables = new Regex(@"inline\s+constexpr\s+std::array<REL::ID,\s*\d+>\s+(\w+)\s*\{(.*)\}");
        var ids = System.IO.File.ReadAllLines(Path.Combine(include, "IDs_VTABLE.h")).Select(l => vtables.Match(l)).Where(m => m.Success)
            .ToDictionary(m => m.Groups[1].Value, m => Regex.Matches(m.Groups[2].Value, @"REL::ID\((\d+)\)").Cast<Match>().Select(x => long.Parse(x.Groups[1].Value)).ToArray());
        var vtableTargets = new Dictionary<long, Target>();
        foreach (var kv in all)
        {
            var p = kv.Key.Split(':');
            long[] list;
            if (!ids.TryGetValue(p[1], out list)) continue;
            int index = int.Parse(p[2]);
            // a name used without an index (a whole array) stands for each of its vtables
            var want = kv.Value.Name.EndsWith("[*]") ? list : index < list.Length ? new[] { list[index] } : new long[0];
            for (int k = 0; k < want.Length; k++)
                vtableTargets[want[k]] = new Target { Ae = want[k], Name = p[1] + "[" + Array.IndexOf(list, want[k]) + "]", Source = "vtable", Where = kv.Value.Where };
        }

        var result = new Dictionary<long, Target>(byAe);
        foreach (var t in vtableTargets.Values) if (!result.ContainsKey(t.Ae)) result[t.Ae] = t;

        // what of CommonLibF4 the built plugin holds: its number is in the DLL
        if (dll != null)
        {
            var image = new Image(dll);
            image.LoadFunctions();
            var seen = new HashSet<long>(image.Functions.Values.SelectMany(f => f.Imms));
            for (int i = 0; i + 8 <= image.File.Length; i += 8) seen.Add(BitConverter.ToInt64(image.File, i));
            var rng = new Random(1);
            int chance = 0;
            for (int i = 0; i < 20000; i++) if (seen.Contains(rng.Next(2000000, 4900000))) chance++;
            Console.WriteLine("DLL scan: a number of no ID is found by chance " + (chance / 200.0).ToString("0.00") + "% of the time");
            foreach (var t in library)
                if (t.Ae > 0 && seen.Contains(t.Ae) && !result.ContainsKey(t.Ae)) result[t.Ae] = t;
        }
        return result.Values.OrderBy(t => t.Source).ThenBy(t => t.Ae).ToList();
    }

    // ---- signatures

    static readonly Dictionary<int, string> sigKind = new Dictionary<int, string>();
    const int Window = 12;

    static ulong[] Hashes(Image img, Function f)
    {
        var h = new ulong[f.Insns.Count];
        for (int i = 0; i < h.Length; i++) h[i] = img.HashInsn(14695981039346656037UL, f.Insns[i]);
        return h;
    }

    static ulong Fold(ulong[] h, int from, int count)
    {
        ulong x = 14695981039346656037UL;
        for (int i = from; i < from + count; i++) x = Image.Hash(x, h[i]);
        return x;
    }

    static Dictionary<int, int> Signatures(List<int> asked)
    {
        var want = asked.ToDictionary(r => r, r => Hashes(N, N.Functions[r]));
        // the signatures looked for, then one pass over the old exe
        var whole = new Dictionary<ulong, List<int>>();
        var starts = new Dictionary<int, Dictionary<ulong, List<int>>>();
        var lengths = new[] { 8, 12, 16, 24, 32, 48, 64 };
        foreach (var k in lengths) starts[k] = new Dictionary<ulong, List<int>>();
        var windows = new Dictionary<ulong, List<int>>();
        foreach (var w in want)
        {
            whole[N.Functions[w.Key].Masked] = new List<int>();
            foreach (var k in lengths) if (w.Value.Length >= k) starts[k][Fold(w.Value, 0, k)] = new List<int>();
            for (int i = 0; i + Window <= w.Value.Length; i++) windows[Fold(w.Value, i, Window)] = new List<int>();
        }
        foreach (var f in O.Functions.Values)
        {
            List<int> list;
            if (whole.TryGetValue(f.Masked, out list)) list.Add(f.Rva);
            var h = Hashes(O, f);
            foreach (var k in lengths) if (h.Length >= k && starts[k].TryGetValue(Fold(h, 0, k), out list)) list.Add(f.Rva);
            for (int i = 0; i + Window <= h.Length; i++)
                if (windows.TryGetValue(Fold(h, i, Window), out list) && list.Count < 8) list.Add(f.Rva);
        }
        var newWhole = N.Functions.Values.GroupBy(f => f.Masked).ToDictionary(g => g.Key, g => g.Count());
        var result = new Dictionary<int, int>();
        foreach (var w in want)
        {
            var f = N.Functions[w.Key];
            var list = whole[f.Masked];
            if (list.Count == 1 && newWhole[f.Masked] == 1 && f.Insns.Count >= 4) { result[w.Key] = list[0]; sigKind[w.Key] = "bytes"; continue; }
            foreach (var k in lengths)
            {
                if (w.Value.Length < k) break;
                list = starts[k][Fold(w.Value, 0, k)];
                if (list.Count == 1) { result[w.Key] = list[0]; sigKind[w.Key] = "start"; break; }
                if (list.Count == 0) break;
            }
            if (result.ContainsKey(w.Key)) continue;
            var votes = new Dictionary<int, int>();
            for (int i = 0; i + Window <= w.Value.Length; i++)
            {
                list = windows[Fold(w.Value, i, Window)];
                if (list.Count == 1) votes[list[0]] = (votes.ContainsKey(list[0]) ? votes[list[0]] : 0) + 1;
            }
            var best = votes.OrderByDescending(v => v.Value).Take(2).ToList();
            if (best.Count > 0 && best[0].Value >= 3 && (best.Count == 1 || best[0].Value >= 3 * best[1].Value)) { result[w.Key] = best[0].Key; sigKind[w.Key] = "inside"; }
        }
        return result;
    }

    // every function whose whole masked bytes are one of a kind in both exes
    static IEnumerable<KeyValuePair<int, int>> WholeFunctionMatches()
    {
        var old = O.Functions.Values.Where(f => f.Insns.Count >= 8).GroupBy(f => f.Masked).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => g.First().Rva);
        foreach (var g in N.Functions.Values.Where(f => f.Insns.Count >= 8).GroupBy(f => f.Masked).Where(g => g.Count() == 1))
        {
            int o;
            if (old.TryGetValue(g.Key, out o)) yield return new KeyValuePair<int, int>(g.First().Rva, o);
        }
    }

    // ---- seeds and propagation

    static bool Take(int n, int o, string why)
    {
        Pairing m;
        if (byNew.TryGetValue(n, out m)) { if (m.Old == o) m.Evidence.Add(why); return false; }
        if (byOld.ContainsKey(o)) return false;
        m = new Pairing { New = n, Old = o };
        m.Evidence.Add(why);
        byNew[n] = m;
        byOld[o] = m;
        return true;
    }

    static Function Fn(Image img, int rva) { Function f; img.Functions.TryGetValue(rva, out f); return f; }

    static void SeedStrings()
    {
        Func<Image, Dictionary<string, int>> once = img => img.Functions.Values.SelectMany(f => f.Strings.Distinct().Select(s => new { s, f.Rva }))
            .GroupBy(x => x.s).Where(g => g.Count() == 1).ToDictionary(g => g.Key, g => g.First().Rva);
        var a = once(N);
        var b = once(O);
        foreach (var s in a)
        {
            int o;
            if (b.TryGetValue(s.Key, out o) && Similarity(N.Functions[s.Value], O.Functions[o]) >= 0.3) Take(s.Value, o, "string");
        }
    }

    // class name and the object's offset in it -> the vtable's RVA
    static Dictionary<string, int> Vtables(Image img)
    {
        var result = new Dictionary<string, int>();
        ulong imageBase = BitConverter.ToUInt64(img.File, BitConverter.ToInt32(img.File, 0x3C) + 24 + 24);
        int pe = BitConverter.ToInt32(img.File, 0x3C);
        int count = BitConverter.ToUInt16(img.File, pe + 6), optional = BitConverter.ToUInt16(img.File, pe + 20);
        for (int s = 0; s < count; s++)
        {
            int at = pe + 24 + optional + s * 40;
            if (Encoding.ASCII.GetString(img.File, at, 8).TrimEnd('\0') != ".rdata") continue;
            int va = BitConverter.ToInt32(img.File, at + 12), size = BitConverter.ToInt32(img.File, at + 8);
            for (int rva = va; rva + 16 <= va + size; rva += 8)
            {
                ulong p = img.QwordAt(rva);
                if (p < imageBase || p - imageBase > int.MaxValue) continue;
                int col = (int)(p - imageBase);
                int f = img.Offset(col);
                if (f < 0 || f + 24 > img.File.Length || BitConverter.ToInt32(img.File, f) != 1 || BitConverter.ToInt32(img.File, f + 20) != col) continue;
                int td = img.Offset(BitConverter.ToInt32(img.File, f + 12));
                if (td < 0) continue;
                int end = td + 16;
                while (end < img.File.Length && img.File[end] != 0) end++;
                result[Encoding.ASCII.GetString(img.File, td + 16, end - td - 16) + "+" + BitConverter.ToInt32(img.File, f + 4)] = rva + 8;
            }
        }
        return result;
    }

    static List<int> Slots(Image img, int vtable)
    {
        ulong imageBase = BitConverter.ToUInt64(img.File, BitConverter.ToInt32(img.File, 0x3C) + 24 + 24);
        var r = new List<int>();
        for (int i = 0; i < 1024; i++)
        {
            ulong p = img.QwordAt(vtable + 8 * i);
            if (p < imageBase || p - imageBase > int.MaxValue || !img.IsCode((int)(p - imageBase))) break;
            r.Add((int)(p - imageBase));
        }
        return r;
    }

    static Dictionary<string, int> newVtables, oldVtables;
    static readonly Dictionary<int, int> dataPairs = new Dictionary<int, int>();

    static void SeedVtables()
    {
        newVtables = Vtables(N);
        oldVtables = Vtables(O);
        foreach (var v in newVtables)
        {
            int old;
            if (!oldVtables.TryGetValue(v.Key, out old)) continue;
            dataPairs[v.Value] = old;
            var a = Slots(N, v.Value);
            var b = Slots(O, old);
            foreach (var r in a) N.Leaf(r);
            foreach (var r in b) O.Leaf(r);
            foreach (var p in Align(a.Count, b.Count, (i, j) => Score(a[i], b[j], 0.45)))
                if (Similarity(Fn(N, a[p[0]]), Fn(O, b[p[1]])) >= 0.45) Take(a[p[0]], b[p[1]], "vtable");
        }
    }

    static double Ratio(double x, double y) { return x == 0 && y == 0 ? 1 : Math.Min(x, y) / Math.Max(x, y); }

    static double Jaccard<T>(HashSet<T> x, HashSet<T> y)
    {
        if (x.Count == 0 && y.Count == 0) return -1;
        int i = x.Count(y.Contains);
        return (double)i / (x.Count + y.Count - i);
    }

    static readonly Dictionary<int, HashSet<string>> stringSets = new Dictionary<int, HashSet<string>>(), oldStringSets = new Dictionary<int, HashSet<string>>();

    static HashSet<string> StringsOf(Dictionary<int, HashSet<string>> cache, Function f)
    {
        HashSet<string> s;
        if (!cache.TryGetValue(f.Rva, out s)) cache[f.Rva] = s = new HashSet<string>(f.Strings);
        return s;
    }

    static double Similarity(Function n, Function o)
    {
        if (n == null || o == null) return 0;
        double s = 2 * Ratio(n.Bytes, o.Bytes), w = 2;
        s += Ratio(n.Calls.Count, o.Calls.Count); w += 1;
        double j = Jaccard(StringsOf(stringSets, n), StringsOf(oldStringSets, o)); if (j >= 0) { s += 3 * j; w += 3; }
        j = Jaccard(n.Imms, o.Imms); if (j >= 0) { s += 1.5 * j; w += 1.5; }
        j = Jaccard(n.Disps, o.Disps); if (j >= 0) { s += 1.5 * j; w += 1.5; }
        int agree = 0, known = 0;
        foreach (var c in n.Calls.Distinct())
        {
            Pairing m;
            if (byNew.TryGetValue(c, out m)) { known++; if (o.Calls.Contains(m.Old)) agree++; }
        }
        if (known > 0) { s += 3.0 * agree / known; w += 3; }
        if (n.Shape == o.Shape && n.Insns.Count > 4) { s += 2; w += 2; }
        return s / w;
    }

    // Needleman-Wunsch: the best order-keeping pairing of two sequences; score <= 0 pairs are never taken
    static List<int[]> Align(int n, int m, Func<int, int, double> score)
    {
        var r = new List<int[]>();
        if ((long)n * m > 16000000 || n == 0 || m == 0) return r;
        var d = new float[n + 1, m + 1];
        var bt = new byte[n + 1, m + 1];
        for (int i = 1; i <= n; i++) bt[i, 0] = 1;
        for (int j = 1; j <= m; j++) bt[0, j] = 2;
        for (int i = 1; i <= n; i++)
            for (int j = 1; j <= m; j++)
            {
                float best = d[i - 1, j - 1] + (float)score(i - 1, j - 1);
                byte k = 0;
                if (d[i - 1, j] > best) { best = d[i - 1, j]; k = 1; }
                if (d[i, j - 1] > best) { best = d[i, j - 1]; k = 2; }
                d[i, j] = best;
                bt[i, j] = k;
            }
        for (int i = n, j = m; i > 0 || j > 0;)
        {
            byte k = bt[i, j];
            if (i > 0 && j > 0 && k == 0) { if (score(i - 1, j - 1) > 0) r.Add(new[] { i - 1, j - 1 }); i--; j--; }
            else if (i > 0 && (k == 1 || j == 0)) i--;
            else j--;
        }
        r.Reverse();
        return r;
    }

    static double Score(int n, int o, double min)
    {
        Pairing m;
        if (byNew.TryGetValue(n, out m)) return m.Old == o ? 3 : -1;
        if (byOld.ContainsKey(o)) return -1;
        double s = Similarity(Fn(N, n), Fn(O, o));
        return s >= min ? s : -0.3;
    }

    static List<KeyValuePair<int, int>> AlignInsns(Function n, Function o)
    {
        return Align(n.Insns.Count, o.Insns.Count, (i, j) =>
        {
            var a = n.Insns[i];
            var b = o.Insns[j];
            if (a.Op != b.Op) return -1;
            if (a.Target != 0 && b.Target != 0 && (a.Call || a.RipRel))
            {
                Pairing m;
                if (byNew.TryGetValue(a.Target, out m)) return m.Old == b.Target ? 4 : 0.2;
            }
            return (a.DispSize > 0 && !a.RipRel && a.Disp == b.Disp) || (a.ImmSize > 0 && a.Imm == b.Imm) ? 2 : 1;
        }).Select(p => new KeyValuePair<int, int>(p[0], p[1])).ToList();
    }

    static readonly HashSet<int> aligned = new HashSet<int>();
    static readonly Dictionary<int, Dictionary<int, double>> votes = new Dictionary<int, Dictionary<int, double>>();

    static void Vote(int n, int o, double w)
    {
        Dictionary<int, double> v;
        if (!votes.TryGetValue(n, out v)) votes[n] = v = new Dictionary<int, double>();
        double had;
        v.TryGetValue(o, out had);
        v[o] = had + w;
    }

    static int Propagate()
    {
        votes.Clear();
        foreach (var m in byNew.Values.ToList())
        {
            var n = Fn(N, m.New);
            var o = Fn(O, m.Old);
            if (n == null || o == null) continue;
            if (n.Calls.All(byNew.ContainsKey) && n.Data.All(d => byNew.ContainsKey(d) || dataPairs.ContainsKey(d)) && n.Callers.All(byNew.ContainsKey)) continue;
            // what each calls, in order
            var nc = n.Calls.Distinct().ToList();
            var oc = o.Calls.Distinct().ToList();
            foreach (var p in Align(nc.Count, oc.Count, (i, j) => Score(nc[i], oc[j], 0.35)))
                if (!byNew.ContainsKey(nc[p[0]]) && !byOld.ContainsKey(oc[p[1]])) Vote(nc[p[0]], oc[p[1]], 1 + Similarity(Fn(N, nc[p[0]]), Fn(O, oc[p[1]])));
            // functions taken as pointers, in order
            var nd = n.Data.Where(d => N.IsCode(d)).Distinct().ToList();
            var od = o.Data.Where(d => O.IsCode(d)).Distinct().ToList();
            foreach (var p in Align(nd.Count, od.Count, (i, j) => { N.Leaf(nd[i]); O.Leaf(od[j]); return Score(nd[i], od[j], 0.45); }))
                if (!byNew.ContainsKey(nd[p[0]]) && !byOld.ContainsKey(od[p[1]])) Vote(nd[p[0]], od[p[1]], 1 + Similarity(Fn(N, nd[p[0]]), Fn(O, od[p[1]])));
            // its callers: the one clearly most alike
            var ncl = n.Callers.Where(x => !byNew.ContainsKey(x)).Distinct().ToList();
            var ocl = o.Callers.Where(x => !byOld.ContainsKey(x)).Distinct().ToList();
            if (ncl.Count == 0 || ocl.Count == 0 || ncl.Count > 40 || ocl.Count > 40) continue;
            foreach (var x in ncl)
            {
                double first = 0, second = 0;
                int by = 0;
                foreach (var y in ocl)
                {
                    double s = Similarity(Fn(N, x), Fn(O, y));
                    if (s > first) { second = first; first = s; by = y; }
                    else if (s > second) second = s;
                }
                if (by != 0 && first >= 0.55 && first - second >= 0.1) Vote(x, by, first);
            }
        }
        // taken where each side is the other's best by a clear margin
        var bestFor = new Dictionary<int, int>();
        var best = new Dictionary<int, double>();
        var next = new Dictionary<int, double>();
        foreach (var e in votes)
            foreach (var v in e.Value)
            {
                double b;
                best.TryGetValue(v.Key, out b);
                if (v.Value > b) { next[v.Key] = b; best[v.Key] = v.Value; bestFor[v.Key] = e.Key; }
                else { double s; next.TryGetValue(v.Key, out s); if (v.Value > s) next[v.Key] = v.Value; }
            }
        int got = 0;
        foreach (var e in votes)
        {
            double first = 0, second = 0;
            int by = 0;
            foreach (var v in e.Value)
            {
                if (v.Value > first) { second = first; first = v.Value; by = v.Key; }
                else if (v.Value > second) second = v.Value;
            }
            double rival;
            if (by == 0 || bestFor[by] != e.Key || first < 1.0 || second > first * 0.5 || (next.TryGetValue(by, out rival) && rival > first * 0.5)) continue;
            var fn = Fn(N, e.Key);
            var fo = Fn(O, by);
            if (fn == null || fo == null || (Similarity(fn, fo) < 0.3 && first < 3)) continue;
            if (Take(e.Key, by, first >= 3 ? "graph*" : "graph")) got++;
        }
        return got;
    }

    // high: the same ID in both libraries, or two independent reasons; medium: one good reason
    static string Confidence(int n)
    {
        var m = byNew[n];
        var f = Fn(N, m.New);
        var g = Fn(O, m.Old);
        double s = Similarity(f, g);
        int reasons = 0;
        if (m.Evidence.Contains("id")) reasons += 2;
        if (m.Evidence.Contains("bytes") || m.Evidence.Contains("sig")) reasons++;
        if (m.Evidence.Contains("string")) reasons++;
        if (m.Evidence.Contains("vtable")) reasons++;
        if (m.Evidence.Contains("graph*")) reasons++;
        int agree = 0, known = 0, callers = 0;
        foreach (var c in f.Calls.Distinct()) { Pairing x; if (byNew.TryGetValue(c, out x)) { known++; if (g.Calls.Contains(x.Old)) agree++; } }
        foreach (var c in f.Callers) { Pairing x; if (byNew.TryGetValue(c, out x) && g.Callers.Contains(x.Old)) callers++; }
        if (agree >= 2 && agree * 10 >= known * 6) reasons++;
        if (callers >= 2) reasons++;
        if (s >= 0.8) reasons++;
        return reasons >= 3 || (reasons >= 2 && s >= 0.5) ? "high" : reasons >= 2 || s >= 0.55 ? "medium" : "low";
    }

    // ---- what is written

    static readonly Dictionary<long, string[]> result = new Dictionary<long, string[]>();  // ae -> old rva, confidence

    static void Write(string dir, List<Target> targets, StringBuilder report)
    {
        // globals: what the matched functions read in their place
        var users = new Dictionary<int, List<int>>();
        foreach (var m in byNew.Values)
            foreach (var d in Fn(N, m.New).Data.Distinct())
            {
                if (N.IsCode(d)) continue;
                List<int> l;
                if (!users.TryGetValue(d, out l)) users[d] = l = new List<int>();
                l.Add(m.New);
            }
        var cache = new Dictionary<int, List<KeyValuePair<int, int>>>();
        Func<int, Tuple<int, int, int>> data = d =>
        {
            int known;
            if (dataPairs.TryGetValue(d, out known)) return Tuple.Create(known, 2, 2);
            var found = new Dictionary<int, int>();
            int seen = 0;
            List<int> list;
            if (users.TryGetValue(d, out list))
                foreach (var u in list.Take(24))
                {
                    var n = Fn(N, u);
                    var o = Fn(O, byNew[u].Old);
                    List<KeyValuePair<int, int>> pairs;
                    if (!cache.TryGetValue(u, out pairs)) cache[u] = pairs = AlignInsns(n, o);
                    foreach (var p in pairs)
                        if (n.Insns[p.Key].RipRel && n.Insns[p.Key].Target == d && o.Insns[p.Value].RipRel)
                        {
                            int t = o.Insns[p.Value].Target;
                            found[t] = (found.ContainsKey(t) ? found[t] : 0) + 1;
                            seen++;
                            break;
                        }
                }
            if (found.Count == 0) return null;
            var best = found.OrderByDescending(x => x.Value).First();
            return Tuple.Create(best.Key, best.Value, seen);
        };

        var lines = new List<string> { "ae_id\tsource\tname\tgroup\tog_id\thow\tdiffers\twhere" };
        var counts = new Dictionary<string, int>();
        foreach (var t in targets)
        {
            string group = "c", how = "", differs = "";
            long og = 0;
            int rva;
            bool inNew = NL.Rva.TryGetValue(t.Ae, out rva);
            if (t.Og != 0 && OL.Rva.ContainsKey(t.Og)) { group = "a"; og = t.Og; how = "CommonLibF4's old-gen number"; }
            else if (inNew && OL.Rva.ContainsKey(t.Ae)) { group = "a"; og = t.Ae; how = "same ID in old-gen's Address Library"; }
            else if (!inNew) how = "not in 1.11.240's Address Library";
            else if (N.IsCode(rva))
            {
                Pairing m;
                if (byNew.TryGetValue(rva, out m))
                {
                    var conf = Confidence(rva);
                    og = OL.Id.ContainsKey(m.Old) ? OL.Id[m.Old] : 0;
                    how = conf + ": " + string.Join("+", m.Evidence.OrderBy(x => x));
                    group = conf == "low" || og == 0 ? "c" : "b";
                    if (og == 0) how += " (no old-gen ID at +" + m.Old.ToString("X") + ")";
                    var f = Fn(N, rva);
                    var g = Fn(O, m.Old);
                    var d = new List<string>();
                    if (Ratio(f.Bytes, g.Bytes) < 0.8) d.Add("size " + g.Bytes + "->" + f.Bytes);
                    if (f.Calls.Count != g.Calls.Count) d.Add("calls " + g.Calls.Count + "->" + f.Calls.Count);
                    if (!f.Disps.SetEquals(g.Disps)) d.Add("offsets");
                    differs = string.Join(", ", d);
                }
                else how = "no match";
            }
            else
            {
                var found = data(rva);
                if (found != null)
                {
                    og = OL.Id.ContainsKey(found.Item1) ? OL.Id[found.Item1] : 0;
                    bool sure = found.Item2 >= 2 && found.Item2 * 10 >= found.Item3 * 8;
                    group = og != 0 ? "b" : "c";
                    how = (sure ? "high" : "medium") + ": read in the same place by " + found.Item2 + " of " + found.Item3 + " matched functions";
                    if (!sure && found.Item2 * 2 <= found.Item3) group = "c";
                }
                else how = "no matched function reads it";
            }
            result[t.Ae] = new[] { group, og.ToString() };
            counts[t.Source + " " + group] = (counts.ContainsKey(t.Source + " " + group) ? counts[t.Source + " " + group] : 0) + 1;
            lines.Add(string.Join("\t", new[] { t.Ae.ToString(), t.Source, t.Name, group, og == 0 ? "" : og.ToString(), how, differs, t.Where }));
        }
        var rows = lines.Skip(1).Select(l => l.Split('\t')).Where(x => x[1] != "commonlib").ToList();
        var matched = rows.Where(x => x[3] == "b").ToList();
        report.AppendLine();
        report.AppendLine("the plugin's own and its vtables, (b): " + matched.Count(x => x[5].StartsWith("high")) + " high confidence, " + matched.Count(x => x[5].StartsWith("medium")) +
            " medium; " + matched.Count(x => x[6].Contains("size") || x[6].Contains("calls")) + " of the matched functions differ in size or number of calls");
        report.AppendLine("(c) by file:");
        foreach (var g in rows.Where(x => x[3] == "c").GroupBy(x => x[7].Split(':')[0]).OrderByDescending(g => g.Count()))
            report.AppendLine("  " + g.Key + ": " + g.Count());
        System.IO.File.WriteAllLines(Path.Combine(dir, "map.tsv"), lines);
        report.AppendLine();
        report.AppendLine("source\t(a) known\t(b) matched\t(c) by hand\ttotal");
        foreach (var src in new[] { "plugin", "commonlib", "vtable" })
        {
            Func<string, int> c = g => counts.ContainsKey(src + " " + g) ? counts[src + " " + g] : 0;
            report.AppendLine(src + "\t" + c("a") + "\t" + c("b") + "\t" + c("c") + "\t" + (c("a") + c("b") + c("c")));
        }
    }

    // A vtable slot used by number: the old game's vtable of the same class has the matched function in the same slot, or
    // elsewhere (next-gen may have added virtuals), or nowhere found.
    static void CheckSlots(string dir, string file, StringBuilder report)
    {
        var lines = new List<string> { "class\toffset\tslot\twhat\told_slot\tstate" };
        var counts = new Dictionary<string, int>();
        foreach (var row in System.IO.File.ReadAllLines(file).Where(l => l.Length > 0 && !l.StartsWith("#") && !l.StartsWith("class")))
        {
            var x = row.Split('\t');
            int slot = Convert.ToInt32(x[2], 16), a, b;
            string key = x[0] + "+" + x[1], old = "", state = "vtable not found";
            if (newVtables.TryGetValue(key, out a) && oldVtables.TryGetValue(key, out b))
            {
                var ns = Slots(N, a);
                var os = Slots(O, b);
                Pairing m;
                if (slot >= ns.Count || !byNew.TryGetValue(ns[slot], out m)) state = "function not matched";
                else if (slot < os.Count && os[slot] == m.Old) { state = "same slot"; old = x[2]; }
                else
                {
                    int at = os.IndexOf(m.Old);
                    state = at < 0 ? "matched function not in the old vtable" : "moved";
                    if (at >= 0) old = at.ToString("X");
                }
            }
            counts[state] = (counts.ContainsKey(state) ? counts[state] : 0) + 1;
            lines.Add(row + "\t" + old + "\t" + state);
        }
        System.IO.File.WriteAllLines(Path.Combine(dir, "slots.tsv"), lines);
        report.AppendLine("vtable slots: " + string.Join(", ", counts.Select(c => c.Value + " " + c.Key)));
    }

    // A hook or patch at an offset inside a function: the instruction in the old function that stands where it does.
    static void Sites(string dir, string file, StringBuilder report)
    {
        var lines = new List<string> { "ae_id\toffset\tname\told_offset\tstate" };
        int total = 0, found = 0, same = 0;
        foreach (var row in System.IO.File.ReadAllLines(file).Where(l => l.Length > 0 && !l.StartsWith("#") && !l.StartsWith("ae_id")))
        {
            var x = row.Split('\t');
            long id = long.Parse(x[0]);
            int offset = Convert.ToInt32(x[1], 16), rva;
            total++;
            string old = "", state = "function not found";
            Pairing m;
            if (NL.Rva.TryGetValue(id, out rva) && byNew.TryGetValue(rva, out m))
            {
                var n = Fn(N, rva);
                var o = Fn(O, m.Old);
                var at = n.Insns.FindIndex(i => i.Rva == rva + offset);
                if (at < 0) state = "not an instruction's start";
                else
                {
                    var pair = AlignInsns(n, o).Where(p => p.Key == at).Select(p => (int?)p.Value).FirstOrDefault();
                    if (pair == null) state = "no instruction stands there";
                    else
                    {
                        var a = n.Insns[at];
                        var b = o.Insns[pair.Value];
                        old = (b.Rva - m.Old).ToString("X");
                        Pairing callee = null;
                        bool sameCall = !a.Call || a.Target == 0 || (byNew.TryGetValue(a.Target, out callee) && callee.Old == b.Target);
                        state = sameCall ? (a.Call ? "same call" : "same operation") : "a call of something else";
                        found++;
                        if (sameCall && a.Call) same++;
                    }
                }
            }
            lines.Add(x[0] + "\t" + x[1] + "\t" + (x.Length > 2 ? x[2] : "") + "\t" + old + "\t" + state);
        }
        System.IO.File.WriteAllLines(Path.Combine(dir, "sites.tsv"), lines);
        report.AppendLine();
        report.AppendLine("hook and patch sites: " + total + "; an instruction placed for " + found + ", " + same + " of them a call of the matched function; " + (total - found) + " not placed. Every site still needs reading in the old code.");
    }
}
