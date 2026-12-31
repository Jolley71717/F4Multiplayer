using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

// The quests, scenes, topics and lines of a whole Data folder (the masters, every DLC and the Creations Fallout4.ccc lists)
// as the plugin's shadow mode reads them from the game's memory (src/game/QuestClassifierGame.cpp), so its verdicts can be
// measured without a game (tests/QuestClassifierGameShapeTests.cpp). It is not questscan's -Facts, whose facts are only what
// questscan's own walk looked up: this one knows nothing of the walk. Shaped as the game has them:
// - form IDs by load order (an .esl's as FExxxyyy), the last plugin's record of a form its only one;
// - a quest's bound scripts apart from its stage fragments: the fragment script is named by the fragment table only, and its
//   properties come after the bound scripts'; an alias's scripts are left out, as the game's reader leaves them out;
// - no faction's editor ID (the game keeps none), only which forms are factions;
// - every scene's actions, speakers, phases' and timers' stages; every topic's lines with their stages, scene, shared line
//   and fragment script.
// Written with the game's script files, so into the build folder only, never into the repository.
public static class GameFacts
{
    static readonly string[] OFFICIAL = { "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm", "DLCworkshop03.esm", "DLCNukaWorld.esm", "DLCUltraHighResolution.esm" };

    class Alias { public int Id; public string Mark = ""; public uint Ref; public int Of = -1; public bool Tagged; }
    class Quest
    {
        public uint Form; public string Edid = "-"; public int Type; public int Flags; public int Objectives; public int Logs; public bool Named;
        public List<int> Stages = new List<int>(), Startup = new List<int>();
        public List<string> Bound = new List<string>();
        public List<string> Rows = new List<string>();  // stage item script function
        public List<string> AliasScripts = new List<string>();  // alias script, and its stage numbers ("StageToSet=20,...")
        public List<KeyValuePair<string, List<uint>>> Props = new List<KeyValuePair<string, List<uint>>>();
        public Dictionary<int, Alias> Aliases = new Dictionary<int, Alias>();
    }
    class Action { public int Kind; public int Alias = -1; public List<uint> Lines = new List<uint>(), Choices = new List<uint>(), Scenes = new List<uint>(); public List<int> Stages = new List<int>(); }
    class Scene
    {
        public uint Form; public string Edid = "-"; public uint Quest; public bool OnStart; public string Script = "-"; public List<string> Functions = new List<string>();
        public List<int> Stages = new List<int>(); public List<Action> Actions = new List<Action>(); public List<KeyValuePair<string, List<uint>>> Props = new List<KeyValuePair<string, List<uint>>>();
    }
    class Topic { public uint Form; public uint Quest; public int Type; public int Subtype; public List<uint> Infos = new List<uint>(); }
    class Info { public uint Form; public uint Topic; public string Script = "-"; public List<string> Functions = new List<string>(); public List<int> Stages = new List<int>(); public uint Scene; public uint Shared; public List<KeyValuePair<string, List<uint>>> Props = new List<KeyValuePair<string, List<uint>>>(); }

    static readonly Dictionary<string, uint> prefix = new Dictionary<string, uint>(StringComparer.OrdinalIgnoreCase);  // plugin -> its forms' high bits
    static readonly HashSet<string> light = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
    static readonly SortedDictionary<uint, Quest> quests = new SortedDictionary<uint, Quest>();
    static readonly SortedDictionary<uint, Scene> scenes = new SortedDictionary<uint, Scene>();
    static readonly SortedDictionary<uint, Topic> topics = new SortedDictionary<uint, Topic>();
    static readonly SortedDictionary<uint, Info> infos = new SortedDictionary<uint, Info>();
    static readonly SortedSet<uint> factions = new SortedSet<uint>();
    static readonly HashSet<uint> unique = new HashSet<uint>();
    static readonly Dictionary<uint, uint> baseOf = new Dictionary<uint, uint>();  // a placed NPC -> its base

    static uint Form(uint a_id, List<string> a_masters, string a_self)
    {
        if (a_id == 0) return 0;
        int high = (int)(a_id >> 24);
        var file = high < a_masters.Count ? a_masters[high] : a_self;
        uint p;
        if (!prefix.TryGetValue(file, out p)) return 0;
        return p | (a_id & (light.Contains(file) ? 0xFFFu : 0xFFFFFFu));
    }

    static void AddProps(ParentScan.Attached s, List<KeyValuePair<string, List<uint>>> a_into, Func<uint, uint> form)
    {
        if (s == null) return;
        foreach (var p in s.Props)
        {
            var forms = p.Forms.Select(form).Where(f => f != 0).ToList();
            if (forms.Count > 0 && !a_into.Any(o => o.Key.Equals(p.Name, StringComparison.OrdinalIgnoreCase))) a_into.Add(new KeyValuePair<string, List<uint>>(p.Name, forms));
        }
    }

    static void Once(List<int> a_list, int a_stage) { if (a_stage >= 0 && !a_list.Contains(a_stage)) a_list.Add(a_stage); }
    static void Once(List<uint> a_list, uint a_form) { if (a_form != 0 && !a_list.Contains(a_form)) a_list.Add(a_form); }

    static void Plugin(string a_path, string a_file)
    {
        var all = File.ReadAllBytes(a_path);
        var masters = new List<string>();
        int hsize = (int)BitConverter.ToUInt32(all, 4);
        for (int s = 24; s < 24 + hsize; s += 6 + BitConverter.ToUInt16(all, s + 4))
            if (Encoding.ASCII.GetString(all, s, 4) == "MAST") masters.Add(Encoding.ASCII.GetString(all, s + 6, BitConverter.ToUInt16(all, s + 4) - 1));
        Func<uint, uint> form = id => Form(id, masters, a_file);
        uint topic = 0;
        for (int pos = 24 + hsize; pos < all.Length;)
        {
            var type = Encoding.ASCII.GetString(all, pos, 4);
            int size = (int)BitConverter.ToUInt32(all, pos + 4);
            if (type == "GRUP") { if (BitConverter.ToUInt32(all, pos + 12) == 7) topic = form(BitConverter.ToUInt32(all, pos + 8)); pos += 24; continue; }
            uint flags = BitConverter.ToUInt32(all, pos + 8), key = form(BitConverter.ToUInt32(all, pos + 12));
            int at = pos + 24, next = at + size;
            pos = next;
            if (type != "QUST" && type != "SCEN" && type != "DIAL" && type != "INFO" && type != "NPC_" && type != "ACHR" && type != "FACT") continue;
            if ((flags & 0x20) != 0) { quests.Remove(key); scenes.Remove(key); infos.Remove(key); continue; }  // deleted
            if ((flags & 0x4000) != 0) continue;  // a partial form: a DLC's empty copy (Min01, BoS203, BoS301), which leaves the record as it was
            if (type == "FACT") { factions.Add(key); continue; }
            byte[] b = all; int end = next;
            if ((flags & 0x40000) != 0) { int n = (int)BitConverter.ToUInt32(all, at); b = GearScan.Inflate(all, at + 4, size - 4, n); at = 0; end = n; }
            Quest q = null; Scene sc = null; Topic t = null; Info info = null; Action act = null; Alias alias = null;
            if (type == "QUST") quests[key] = q = new Quest { Form = key };
            else if (type == "SCEN") scenes[key] = sc = new Scene { Form = key };
            else if (type == "DIAL") { if (!topics.TryGetValue(key, out t)) topics[key] = t = new Topic { Form = key }; }
            else if (type == "INFO") infos[key] = info = new Info { Form = key, Topic = topic };
            int big = -1, d, ss;
            for (int s = at; s < end; s = d + ss)
            {
                var st = Encoding.ASCII.GetString(b, s, 4);
                ss = BitConverter.ToUInt16(b, s + 4);
                d = s + 6;
                if (big >= 0) { ss = big; big = -1; }
                if (st == "XXXX") { big = (int)BitConverter.ToUInt32(b, d); continue; }
                int start = d;
                Func<uint> F = () => form(BitConverter.ToUInt32(b, start));
                if (type == "NPC_") { if (st == "ACBS") { if ((BitConverter.ToUInt32(b, d) & 0x20) != 0) unique.Add(key); else unique.Remove(key); } }
                else if (type == "ACHR") { if (st == "NAME") baseOf[key] = F(); }
                else if (st == "EDID" && ss > 1) { var e = Encoding.ASCII.GetString(b, d, ss - 1); if (q != null) q.Edid = e; else if (sc != null) sc.Edid = e; }
                else if (q != null)
                {
                    if (st == "DNAM" && ss >= 12) { q.Flags = BitConverter.ToUInt16(b, d); q.Type = b[d + 8]; }
                    else if (st == "INDX") { int n = BitConverter.ToUInt16(b, d); Once(q.Stages, n); if (ss >= 3 && (b[d + 2] & 2) != 0) Once(q.Startup, n); }
                    else if (st == "QOBJ") q.Objectives++;
                    else if (st == "CNAM" && ss >= 4) { if (BitConverter.ToUInt32(b, d) != 0) q.Logs++; }  // a stage's journal text
                    else if (st == "FULL" && alias == null && ss >= 4) q.Named = BitConverter.ToUInt32(b, d) != 0;
                    else if (st == "ALST" || st == "ALCS") { int id = BitConverter.ToInt32(b, d); q.Aliases[id] = alias = new Alias { Id = id, Mark = st == "ALCS" ? "ALCS" : "" }; }
                    else if (st == "ALLS" || st == "ALED") alias = null;
                    else if (alias != null && alias.Mark == "" && (st == "ALFR" || st == "ALUA" || st == "ALCO" || st == "ALEQ" || st == "ALFE" || st == "ALNA" || st == "ALFA")) { alias.Mark = st; if (st == "ALFR" || st == "ALUA" || st == "ALEQ") alias.Ref = F(); }
                    else if (alias != null && st == "ALRT") alias.Tagged = true;
                    else if (alias != null && st == "ALEA") alias.Of = BitConverter.ToInt32(b, d);
                    else if (st == "VMAD")
                    {
                        var v = new ParentScan.V { B = b, P = d, End = d + ss };
                        v.S16(); v.Format = v.S16();
                        foreach (var own in ParentScan.Scripts(v)) if (own != null) { q.Bound.Add(own.Script); AddProps(own, q.Props, form); }
                        if (v.P < v.End)
                        {
                            v.U8();
                            int rows = v.U16();
                            AddProps(ParentScan.ReadScript(v), q.Props, form);
                            for (int k = 0; k < rows; k++) { int stage = v.U16(); v.S16(); uint item = v.U32(); v.U8(); var script = v.W(); var fn = v.W(); if (script != "" && fn != "") q.Rows.Add(stage + " " + item + " " + script + " " + fn); }
                            int aliases = v.U16();
                            for (int k = 0; k < aliases; k++)
                            {
                                uint of; int id; v.Obj(out of, out id); v.S16(); v.Format = v.S16();
                                foreach (var s2 in ParentScan.Scripts(v)) if (s2 != null) q.AliasScripts.Add(id + " " + s2.Script + " " + Names(s2.Props.Where(p => p.Literal != null && p.Name.IndexOf("stage", StringComparison.OrdinalIgnoreCase) >= 0).Select(p => p.Name + "=" + p.Literal).ToList()));
                            }
                        }
                    }
                }
                else if (sc != null)
                {
                    if (st == "ANAM") { act = ss >= 2 ? new Action { Kind = BitConverter.ToUInt16(b, d) } : null; if (act != null) sc.Actions.Add(act); }
                    else if (st == "FNAM" && act == null && ss >= 4) sc.OnStart = (BitConverter.ToUInt32(b, d) & 1) != 0;
                    else if (st == "PNAM" && act == null && ss == 4) sc.Quest = F();
                    else if (st == "SCQS") for (int k = 0; k + 2 <= ss; k += 2) { int n = BitConverter.ToInt16(b, d + k); if (act == null) Once(sc.Stages, n); else if (act.Kind == 2) { Once(act.Stages, n); Once(sc.Stages, n); } }
                    else if (act != null && st == "ALID" && ss >= 4) act.Alias = BitConverter.ToInt32(b, d);
                    else if (act != null && st == "DATA" && ss == 4 && act.Kind == 0) Once(act.Lines, F());
                    else if (act != null && (st == "PTOP" || st == "NTOP" || st == "NETO" || st == "QTOP")) { if (act.Kind == 3) Once(act.Choices, F()); else if (act.Kind == 5) Once(act.Lines, F()); }
                    else if (act != null && act.Kind == 3 && (st == "NPOT" || st == "NNGT" || st == "NNUT" || st == "NQUT")) Once(act.Lines, F());
                    else if (act != null && act.Kind == 4 && st == "STSC") Once(act.Scenes, F());
                    else if (st == "VMAD")
                    {
                        var v = new ParentScan.V { B = b, P = d, End = d + ss };
                        v.S16(); v.Format = v.S16(); ParentScan.Scripts(v);
                        if (v.P < v.End)
                        {
                            v.U8(); int f = v.U8(); var e = ParentScan.ReadScript(v);
                            if (e != null) { sc.Script = e.Script; AddProps(e, sc.Props, form); }
                            for (int bit = 1; bit <= 2; bit *= 2) if ((f & bit) != 0) { v.U8(); v.W(); sc.Functions.Add(v.W()); }
                            int phases = v.U16();
                            for (int k = 0; k < phases; k++) { v.U8(); v.U8(); v.S16(); v.U8(); v.U8(); v.W(); sc.Functions.Add(v.W()); }
                        }
                    }
                }
                else if (t != null)
                {
                    if (st == "QNAM" && ss >= 4) t.Quest = F();
                    else if (st == "DATA" && ss >= 4) { t.Type = b[d + 1]; t.Subtype = BitConverter.ToUInt16(b, d + 2); }
                }
                else if (info != null)
                {
                    if (st == "TIQS" && ss >= 4) { Once(info.Stages, BitConverter.ToInt16(b, d)); Once(info.Stages, BitConverter.ToInt16(b, d + 2)); }
                    else if (st == "TSCE" && ss >= 4) info.Scene = F();
                    else if (st == "DNAM" && ss >= 4) info.Shared = F();
                    else if (st == "VMAD")
                    {
                        var v = new ParentScan.V { B = b, P = d, End = d + ss };
                        v.S16(); v.Format = v.S16(); ParentScan.Scripts(v);
                        if (v.P < v.End)
                        {
                            v.U8(); int f = v.U8(); var e = ParentScan.ReadScript(v);
                            if (e != null) { info.Script = e.Script; AddProps(e, info.Props, form); }
                            for (int bit = 1; bit <= 2; bit *= 2) if ((f & bit) != 0) { v.U8(); v.W(); info.Functions.Add(v.W()); }
                        }
                    }
                }
            }
        }
    }

    // As SpeakerOf in src/game/QuestClassifierGame.cpp
    static string Speaker(uint a_quest, int a_alias, int a_hops = 0)
    {
        Quest q; Alias a; uint npc;
        if (!quests.TryGetValue(a_quest, out q) || !q.Aliases.TryGetValue(a_alias, out a)) return "unknown";
        if (a.Mark == "ALFR") return a.Ref == 0 ? "unknown" : a.Ref == 0x14 ? "player" : baseOf.TryGetValue(a.Ref, out npc) && unique.Contains(npc) ? "unique" : "placed";
        if (a.Mark == "ALUA") return a.Ref == 7 ? "player" : "unique";
        if (a.Mark == "ALFA") return a.Tagged ? "generic" : "unknown";
        if (a.Mark == "ALEQ") return a.Ref != 0 && a_hops < 4 ? Speaker(a.Ref, a.Of, a_hops + 1) : "unknown";
        return "generic";
    }

    static string Ints(List<int> a) { return a.Count == 0 ? "-" : string.Join(",", a.Select(x => x.ToString()).ToArray()); }
    static string Forms(List<uint> a) { return a.Count == 0 ? "-" : string.Join(",", a.Select(x => x.ToString("X8")).ToArray()); }
    static string Names(List<string> a) { return a.Count == 0 ? "-" : string.Join(",", a.ToArray()); }
    static string Dash(uint a) { return a == 0 ? "-" : a.ToString("X8"); }

    // a_dir gets world.txt (the facts, common/QuestFacts.h's format), game.txt (what the reader needs besides: "quest <form>
    // <plugin> <objectives> <stages> <bound scripts> <stages with journal text> <1: it has a name>", "row <quest> <stage> <item> <script> <function>",
    // "alias-script <quest> <alias> <script> <its stage numbers>", "aliases <quest> <fill=count,...>") and scripts.bin
    // (every script file: name length and name, size and bytes).
    public static string Run(string a_data, string a_dir) { return Run(a_data, a_dir, new string[0]); }

    // a_more: plugins loaded after the Data folder's, by their full paths, each with its scripts' archive ("<plugin> - Main.ba2")
    // beside it: a mod kept outside the game.
    public static string Run(string a_data, string a_dir, string[] a_more)
    {
        var ccc = Path.Combine(Path.GetDirectoryName(a_data.TrimEnd('\\', '/')), "Fallout4.ccc");
        var files = OFFICIAL.Concat(File.Exists(ccc) ? File.ReadAllLines(ccc).Select(l => l.Trim()) : new string[0]).Where(f => f.Length > 0 && File.Exists(Path.Combine(a_data, f))).ToList();
        var where = files.ToDictionary(f => f, f => a_data, StringComparer.OrdinalIgnoreCase);
        foreach (var m in a_more) { files.Add(Path.GetFileName(m)); where[Path.GetFileName(m)] = Path.GetDirectoryName(m); }
        uint full = 0, esl = 0;
        foreach (var f in files)
            if (f.EndsWith(".esl", StringComparison.OrdinalIgnoreCase)) { light.Add(f); prefix[f] = 0xFE000000u | esl++ << 12; } else prefix[f] = full++ << 24;
        baseOf[0x14] = 7;
        foreach (var f in files) Plugin(Path.Combine(where[f], f), f);
        foreach (var i in infos.Values) { Topic t; if (topics.TryGetValue(i.Topic, out t)) t.Infos.Add(i.Form); }

        using (var w = new StreamWriter(Path.Combine(a_dir, "world.txt"), false, Encoding.ASCII))
        using (var g = new StreamWriter(Path.Combine(a_dir, "game.txt"), false, Encoding.ASCII))
        {
            w.WriteLine("facts 1");
            foreach (var q in quests.Values)
            {
                w.WriteLine("quest {0:X8} {1} {2} {3:X4} {4}", q.Form, q.Edid, q.Type, q.Flags, Ints(q.Startup));
                foreach (var p in q.Props) w.WriteLine("prop {0:X8} {1} {2}", q.Form, p.Key, Forms(p.Value));
                var file = files.First(f => prefix[f] == (q.Form & (q.Form >= 0xFE000000u ? 0xFFFFF000u : 0xFF000000u)));
                q.Stages.Sort();
                g.WriteLine("quest {0:X8} {1} {2} {3} {4} {5} {6}", q.Form, file, q.Objectives, Ints(q.Stages), Names(q.Bound), q.Logs, q.Named ? 1 : 0);
                foreach (var r in q.Rows) g.WriteLine("row {0:X8} {1}", q.Form, r);
                foreach (var a in q.AliasScripts) g.WriteLine("alias-script {0:X8} {1}", q.Form, a);
                if (q.Aliases.Count > 0) g.WriteLine("aliases {0:X8} {1}", q.Form, Names(q.Aliases.Values.GroupBy(a => a.Mark == "" ? "conditions" : a.Mark).Select(a => a.Key + "=" + a.Count()).ToList()));
            }
            foreach (var once in quests.Values.SelectMany(q => q.Bound.Distinct(StringComparer.OrdinalIgnoreCase).Select(s => new { s, q.Form })).GroupBy(x => x.s, StringComparer.OrdinalIgnoreCase).Where(x => x.Count() == 1))
                w.WriteLine("script-quest {0} {1:X8}", once.Key, once.First().Form);
            foreach (var f in factions) w.WriteLine("faction {0:X8} -{0:X8}", f);
            foreach (var s in scenes.Values)
            {
                w.WriteLine("scene {0:X8} {1} {2} {3} {4}", s.Form, s.Edid, Dash(s.Quest), s.Script, Ints(s.Stages));
                w.WriteLine("scene-detail {0:X8} {1} {2}", s.Form, s.OnStart ? 1 : 0, Names(s.Functions));
                foreach (var a in s.Actions.Where(a => a.Alias >= 0 && a.Kind != 2 && a.Kind != 4).Select(a => a.Alias).Distinct()) w.WriteLine("scene-speaker {0:X8} {1} {2}", s.Form, a, Speaker(s.Quest, a));
                foreach (var a in s.Actions) w.WriteLine("scene-action {0:X8} {1} {2} {3} {4} {5} {6}", s.Form, a.Kind, a.Alias < 0 || a.Kind == 2 || a.Kind == 4 ? "-" : a.Alias.ToString(), Forms(a.Lines), Forms(a.Choices), Forms(a.Scenes), Ints(a.Stages));
                foreach (var p in s.Props) w.WriteLine("detail-prop {0:X8} {1} {2}", s.Form, p.Key, Forms(p.Value));
            }
            foreach (var t in topics.Values)
            {
                w.WriteLine("topic {0:X8} {1} {2} {3}", t.Form, Dash(t.Quest), t.Type, t.Subtype);
                foreach (var i in t.Infos.Select(x => infos[x]))
                {
                    w.WriteLine("info {0:X8} {1:X8} {2} {3} {4} {5} {6}", i.Form, t.Form, i.Script, Names(i.Functions), Ints(i.Stages), Dash(i.Scene), Dash(i.Shared));
                    foreach (var p in i.Props) w.WriteLine("detail-prop {0:X8} {1} {2}", i.Form, p.Key, Forms(p.Value));
                }
            }
            w.WriteLine("dialogue-read");
        }
        var scripts = new SortedDictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var f in files)
            foreach (var ba2 in new[] { f == "Fallout4.esm" ? "Fallout4 - Misc.ba2" : Path.GetFileNameWithoutExtension(f) + " - Main.ba2" }.Select(x => Path.Combine(where[f], x)).Where(File.Exists))
                foreach (var kv in GearScan.Ba2(ba2, n => n.EndsWith(".pex", StringComparison.OrdinalIgnoreCase))) scripts[kv.Key.Replace('/', '\\')] = kv.Value;
        using (var w = new BinaryWriter(File.Create(Path.Combine(a_dir, "scripts.bin"))))
            foreach (var kv in scripts)
            {
                var name = kv.Key.StartsWith("scripts\\", StringComparison.OrdinalIgnoreCase) ? kv.Key.Substring(8) : kv.Key;
                var n = Encoding.ASCII.GetBytes(name.Substring(0, name.Length - 4).ToLowerInvariant());
                w.Write((ushort)n.Length); w.Write(n); w.Write(kv.Value.Length); w.Write(kv.Value);
            }
        return string.Format("{0} plugins, {1} quests ({2} with a script bound, {3} with fragments), {4} scenes, {5} topics, {6} lines, {7} scripts", files.Count, quests.Count,
            quests.Values.Count(q => q.Bound.Count > 0), quests.Values.Count(q => q.Rows.Count > 0), scenes.Count, topics.Count, infos.Count, scripts.Count);
    }
}
