// Writes F4MPTest.esp and its archive (tools/rig/testmod/README.md): a small quest plugin of ours for tests, from nothing but
// this file and the compiled scripts beside it. It names a few records of Fallout4.esm by id and holds none of them.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

public static class TestMod
{
    // Fallout4.esm: three markers in three interiors, the player's faction, a cat to place, a neutral emotion, a screen held at black
    const uint DUGOUT = 0x0013FDFB, VAULT81 = 0x00024AFC, THIRD_RAIL = 0x000518CF, PLAYER_FACTION = 0x0001C21C, CAT = 0x001BE407, NEUTRAL = 0x000FA854, HELD_BLACK = 0x000449D0;
    // Fallout4.esm: a washer, a dryer and a chair. The Dugout Inn (DmndDugoutInn01) has three, three and five of them
    const uint WASHER = 0x000913F6, DRYER = 0x000913F7, CHAIR = 0x00004CD4;
    const uint OURS = 0x01000000;
    const uint STORY = OURS | 0x800, CHOICE = OURS | 0x801, SCENE = OURS | 0x802, TOPIC = OURS | 0x803, LINE = OURS | 0x804, FOES = OURS | 0x805, GOALS = OURS | 0x806, PICKS = OURS | 0x807, NEAR = OURS | 0x808, BOARDING = OURS | 0x809, NEXT = 0x810;

    class W
    {
        readonly MemoryStream m = new MemoryStream();
        public W U8(int v) { m.WriteByte((byte)v); return this; }
        public W U16(int v) { return Raw(BitConverter.GetBytes((ushort)v)); }
        public W U32(uint v) { return Raw(BitConverter.GetBytes(v)); }
        public W U64(ulong v) { return Raw(BitConverter.GetBytes(v)); }
        public W F32(float v) { return Raw(BitConverter.GetBytes(v)); }
        public W Raw(byte[] v) { m.Write(v, 0, v.Length); return this; }
        public W Tag(string v) { return Raw(Encoding.ASCII.GetBytes(v)); }
        public W Str(string v) { return U16(v.Length).Tag(v); }                   // a VMAD's
        public W Sub(string tag, W v) { var b = v.Bytes(); return Tag(tag).U16(b.Length).Raw(b); }
        public W Z(string tag, string v) { return Sub(tag, new W().Tag(v).U8(0)); }  // text ending in a zero
        public byte[] Bytes() { return m.ToArray(); }
    }

    static int records;

    static byte[] Record(string type, uint id, W body)
    {
        ++records;
        var b = body.Bytes();
        return new W().Tag(type).U32((uint)b.Length).U32(0).U32(id).U32(0).U16(131).U16(0).Raw(b).Bytes();
    }

    static byte[] Group(uint label, int kind, params byte[][] inside)
    {
        ++records;
        int size = 24;
        foreach (var i in inside) size += i.Length;
        var w = new W().Tag("GRUP").U32((uint)size).U32(label).U32((uint)kind).U32(0).U32(0);
        foreach (var i in inside) w.Raw(i);
        return w.Bytes();
    }

    static byte[] Top(string type, params byte[][] inside) { return Group(BitConverter.ToUInt32(Encoding.ASCII.GetBytes(type), 0), 0, inside); }

    // A script with its properties, each a form
    static W Script(W w, string name, params object[] props)
    {
        w.Str(name).U8(0).U16(props.Length / 2);
        for (int k = 0; k < props.Length; k += 2) w.Str((string)props[k]).U8(1).U8(1).U16(0).U16(0xFFFF).U32((uint)props[k + 1]);
        return w;
    }

    // The stage with three entries, each with its script: the game refuses the first and the last by their conditions
    const int ENTRIES = 96;
    static int EntriesOf(int stage) { return stage == ENTRIES ? 3 : 1; }
    static bool Refused(int stage, int entry) { return stage == ENTRIES && entry != 1; }

    static W QuestScripts(Action<W> bound, int count, string stages, int[] numbers, params object[] props)
    {
        var w = new W().U16(6).U16(2).U16(count);
        bound(w);
        int entries = 0;
        foreach (var n in numbers) entries += EntriesOf(n);
        w.U8(3).U16(entries);
        Script(w, stages, props);
        foreach (var n in numbers)
            for (int k = 0; k < EntriesOf(n); k++) w.U16(n).U16(0).U32((uint)k).U8(1).Str(stages).Str(string.Format("Fragment_Stage_{0:0000}_Item_{1:00}", n, k));
        return w.U16(0);
    }

    static W Fragment(string script, params object[] props)
    {
        var w = new W().U16(6).U16(2).U16(0).U8(3).U8(1);
        Script(w, script, props);
        return w.U8(1).Str(script).Str("Fragment_Begin");
    }

    static W Quest(string id, string name, W scripts, int[] stages, int last, string journal, params object[] objectives)
    {
        var w = new W().Z("EDID", id).Sub("VMAD", scripts).Z("FULL", name)
            .Sub("DNAM", new W().U16(0x0110).U8(50).U8(0).F32(0).U8(0).U8(0).U16(0))  // run once, filed under no type
            .Sub("NEXT", new W());
        foreach (var n in stages)
        {
            w.Sub("INDX", new W().U16(n).U8(0).U8(0));
            for (int k = 0; k < EntriesOf(n); k++)
            {
                w.Sub("QSDT", new W().U8(n == last ? 1 : 0));
                // GetStageDone(the story, its end) == 1: never so while the quest runs
                if (Refused(n, k)) w.Sub("CTDA", new W().U32(0).F32(1).U16(59).U16(0).U32(STORY).U32((uint)last).U32(0).U32(0).U32(0xFFFFFFFF));
            }
            if (n == stages[0]) w.Z("CNAM", journal);
        }
        // each objective's number and its text
        for (int k = 0; k < objectives.Length; k += 2) w.Sub("QOBJ", new W().U16((int)objectives[k])).Sub("FNAM", new W().U32(0)).Z("NNAM", (string)objectives[k + 1]);
        return w.Sub("ANAM", new W().U32(0));
    }

    // A thing found near the player as the quest starts, by what it is (GetIsID), as Vault 88's fourth quest finds its boards
    static W Near(W w, int id, string name, uint what)
    {
        return w.Sub("ALST", new W().U32((uint)id)).Z("ALID", name).Sub("FNAM", new W().U32(0x20))  // in the loaded area
            .Sub("CTDA", new W().U32(0).F32(1).U16(72).U16(0).U32(what).U32(0).U32(0).U32(0).U32(0xFFFFFFFF))
            .Sub("VTCK", new W().U32(0)).Sub("ALED", new W());
    }

    // F4MPTestPicks: its one objective points at three things, each found near the player
    static W PicksQuest(int[] stages)
    {
        var w = new W().Z("EDID", "F4MPTestPicks").Sub("VMAD", QuestScripts(x => { }, 0, "F4MPTest:PicksStages", stages)).Z("FULL", "F4MP test: the picks")
            .Sub("DNAM", new W().U16(0x0110).U8(50).U8(0).F32(0).U8(0).U8(0).U16(0)).Sub("NEXT", new W());
        foreach (var n in stages)
        {
            w.Sub("INDX", new W().U16(n).U8(0).U8(0)).Sub("QSDT", new W().U8(0));
            if (n == stages[0]) w.Z("CNAM", "Picks of F4Multiplayer's test.");
        }
        w.Sub("QOBJ", new W().U16(10)).Sub("FNAM", new W().U32(0)).Z("NNAM", "Do the washing");
        for (uint k = 0; k < 3; k++) w.Sub("QSTA", new W().U32(k).U32(0).U32(0));
        w.Sub("ANAM", new W().U32(3));
        return Near(Near(Near(w, 0, "Washer", WASHER), 1, "Dryer", DRYER), 2, "Seat", CHAIR);
    }

    // A scene of the story with one phase and a script that runs as it begins
    static byte[] Scene(uint id, string name, W fragment, uint number)
    {
        return Record("SCEN", id, new W().Z("EDID", name).Sub("VMAD", fragment.U16(0)).Sub("FNAM", new W().U32(0))
            .Sub("HNAM", new W()).Sub("NAM0", new W().U8(0)).Sub("NEXT", new W()).Sub("NEXT", new W()).Sub("WNAM", new W().U32(350)).Sub("HNAM", new W())
            .Sub("PNAM", new W().U32(STORY)).Sub("INAM", new W().U32(number)).Sub("VNAM", new W().U32(3).U32(3).U32(3).U32(3)).Sub("XNAM", new W().U32(0)));
    }

    static byte[] Plugin()
    {
        records = 0;
        int[] story = { 10, 20, 21, 22, 23, 24, 25, 50, 60, 70, 80, 90, 95, 96, 97, 98, 100 }, choice = { 10, 20, 30 }, goals = { 10, 12, 20, 30, 40, 50 }, picks = { 10, 50, 100 };
        // A scene's topic: the game takes its quest from any other of the player's kind that has no dialogue branch (+674C50, ID 2207835)
        var topic = new W().Z("EDID", "F4MPTestTopic").Sub("PNAM", new W().F32(50)).Sub("QNAM", new W().U32(STORY)).Sub("DATA", new W().U8(0).U8(2).U16(17)).Sub("SNAM", new W().Tag("SCEN")).Sub("TIFC", new W().U32(1));
        var line = new W().Sub("VMAD", Fragment("F4MPTest:LineMove", "Place", THIRD_RAIL)).Sub("ENAM", new W().U32(0)).Sub("PNAM", new W().U32(0))
            .Sub("TRDA", new W().U32(NEUTRAL).U8(1).U8(0).U16(0).U32(0).U32(0xFFFFFFFF).U32(0xFFFFFFFF)).Z("NAM1", "Off we go.").Z("NAM2", "").Z("NAM3", "").Z("NAM4", "").Z("NAM0", "").Sub("INAM", new W().U32(1));
        var body = new W();
        body.Raw(Top("FACT", Record("FACT", FOES, new W().Z("EDID", "F4MPTestFoes").Sub("DATA", new W().U32(0)))));
        body.Raw(Top("QUST",
            Record("QUST", STORY, Quest("F4MPTestStory", "F4MP test: the story",
                QuestScripts(w => Script(w, "F4MPTest:StoryQuest", "TestFoes", FOES, "Foe", CAT, "MovingScene", SCENE, "MovingLine", TOPIC, "NearScene", NEAR, "BoardingScene", BOARDING, "PlaceA", DUGOUT, "HeldBlack", HELD_BLACK), 1, "F4MPTest:StoryStages", story, "PlaceA", DUGOUT, "PlaceB", VAULT81, "TestFoes", FOES, "PlayerFaction", PLAYER_FACTION),
                story, 100, "A test quest of F4Multiplayer.", 10, "Test the shared moves")),
            Group(STORY, 10, Scene(SCENE, "F4MPTestScene", Fragment("F4MPTest:SceneMove", "Place", VAULT81), 1), Scene(NEAR, "F4MPTestNear", Fragment("F4MPTest:SceneNear"), 2),
                Scene(BOARDING, "F4MPTestBoarding", Fragment("F4MPTest:SceneNear"), 3), Record("DIAL", TOPIC, topic), Group(TOPIC, 7, Record("INFO", LINE, line))),
            Record("QUST", CHOICE, Quest("F4MPTestChoice", "F4MP test: the choice", QuestScripts(w => { }, 0, "F4MPTest:ChoiceStages", choice), choice, -1, "A choice of F4Multiplayer's test.", 10, "Choose")),
            Record("QUST", GOALS, Quest("F4MPTestGoals", "F4MP test: the goals", QuestScripts(w => Script(w, "F4MPTest:GoalsQuest"), 1, "F4MPTest:GoalsStages", goals), goals, -1, "Three goals of F4Multiplayer's test.",
                12, "Pay a cap", 20, "The first goal", 30, "The second goal", 40, "The third goal")),
            Record("QUST", PICKS, PicksQuest(picks))));
        int count = records;
        var head = new W().Sub("HEDR", new W().F32(1.0f).U32((uint)count).U32(NEXT)).Z("CNAM", "F4Multiplayer").Z("SNAM", "A test plugin. Not for play.").Z("MAST", "Fallout4.esm").Sub("DATA", new W().U64(0));
        return new W().Raw(Record("TES4", 0, head)).Raw(body.Bytes()).Bytes();
    }

    // The archive's name hash: a CRC-32 begun at 0 and not turned over at its end
    static uint Hash(string s)
    {
        uint h = 0;
        foreach (char c in s.ToLowerInvariant()) { h ^= (byte)c; for (int k = 0; k < 8; k++) h = (h & 1) != 0 ? (h >> 1) ^ 0xEDB88320u : h >> 1; }
        return h;
    }

    // A compiled script without the times, the user's and the PC's names the compiler writes in it
    static byte[] Nameless(byte[] pex)
    {
        int p = 16;  // the magic, the version, the game, the time
        p += 2 + BitConverter.ToUInt16(pex, p);  // the source's name
        for (int k = 0; k < 2; k++) p += 2 + BitConverter.ToUInt16(pex, p);
        var rest = new byte[pex.Length - p];
        Array.Copy(pex, p, rest, 0, rest.Length);
        int at = 2;  // over the string table, to the debug part: 1 and the source's time, when there is one
        for (int k = BitConverter.ToUInt16(rest, 0); k > 0; k--) at += 2 + BitConverter.ToUInt16(rest, at);
        if (rest[at] == 1) Array.Clear(rest, at + 1, 8);
        var head = new byte[8];
        Array.Copy(pex, head, 8);
        return new W().Raw(head).U64(0).U16(0).U16(0).U16(0).Raw(rest).Bytes();
    }

    static byte[] Archive(string dir)
    {
        var files = Directory.GetFiles(dir, "*.pex");
        Array.Sort(files, StringComparer.OrdinalIgnoreCase);
        const string FOLDER = "Scripts\\F4MPTest";
        ulong at = (ulong)(24 + 36 * files.Length);
        W rows = new W(), data = new W(), names = new W();
        foreach (var f in files)
        {
            var b = Nameless(File.ReadAllBytes(f));
            rows.U32(Hash(Path.GetFileNameWithoutExtension(f))).Tag("pex").U8(0).U32(Hash(FOLDER)).U32(0x00100100).U64(at).U32(0).U32((uint)b.Length).U32(0xBAADF00D);
            data.Raw(b);
            names.Str(FOLDER + "\\" + Path.GetFileName(f));
            at += (ulong)b.Length;
        }
        return new W().Tag("BTDX").U32(1).Tag("GNRL").U32((uint)files.Length).U64(at).Raw(rows.Bytes()).Raw(data.Bytes()).Raw(names.Bytes()).Bytes();
    }

    public static void Write(string scripts, string into)
    {
        File.WriteAllBytes(Path.Combine(into, "F4MPTest.esp"), Plugin());
        File.WriteAllBytes(Path.Combine(into, "F4MPTest - Main.ba2"), Archive(scripts));
    }
}
