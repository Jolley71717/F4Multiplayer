// EngineAudit: checks, in the game's own code, every engine address the plugin's source names (tools/engine-audit/README.md).
// A Ghidra headless script, run by run.ps1 on an import of Fallout4.exe with no auto-analysis. Arguments: the repository
// (or worktree) to read, the Address Library file of that game version, the output folder.
//
// It reads every REL::ID in src/ and common/, and every hex offset constant, then for each ID:
//   - where it is (the Address Library's offset), whether that is the start of a function in the exe's unwind table
//     (.pdata), or data, and for data whether it is a vtable (and of which class, from the exe's RTTI);
//   - for a function: its parameter count (the decompiler's), the vtables it sits in (class, slot), what it calls (by
//     Address Library ID where the callee has one), the text it uses, and how many places call it;
//   - whether a "+XXXXXX" in its comment is where the Address Library puts it;
// and each hook site: an offset constant of the same file that lands inside one of that file's functions on a call or a
// jump, with what it calls and whether that matches the "+XXXXXX" of the offset's own comment.
//
// Output: facts.txt (deterministic: diff it between game versions or source changes), flags.txt (what looks wrong), and
// decomp/<id>.c, the decompiled functions, for reading only. The decompiled code is the game's: it is never committed.
//@category F4MP

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;
import java.util.stream.*;

public class EngineAudit extends GhidraScript {
	// ---- what the source says ----
	static class Use {
		String file;
		int line;
		String name;     // the constant's name, or "" for an inline REL::ID
		String comment;  // the line's // comment, or the line itself for an inline one
	}

	static class Offset {
		String file;
		int line;
		String name;
		long value;
		String comment;
	}

	Map<Long, List<Use>> idUses = new TreeMap<>();
	Map<String, List<Offset>> offsetsByFile = new TreeMap<>();
	Map<String, List<String>> fileLines = new TreeMap<>();
	Map<String, List<long[]>> literalsByFile = new TreeMap<>();  // per file: (id, literal offset) from NAME.address() + 0x..

	// ---- the game ----
	Map<Long, Long> idToRva = new HashMap<>();
	Map<Long, Long> rvaToId = new HashMap<>();
	Address base;
	List<long[]> pdata = new ArrayList<>();
	Set<Long> pdataBegins = new HashSet<>();
	Map<Long, List<String>> vtableSlots = new HashMap<>();  // function RVA -> "Class slot 0xN"
	Map<Long, String> vtableAt = new HashMap<>();           // vtable RVA -> class
	DecompInterface dec;
	List<String> flags = new ArrayList<>();
	Path outDir;

	static final Pattern NAMED_ID = Pattern.compile("REL::ID\\s+([A-Za-z_][A-Za-z_0-9]*)\\s*\\{\\s*(\\d+)\\s*\\}");
	static final Pattern INLINE_ID = Pattern.compile("REL::ID\\s*[\\{\\(]\\s*(\\d+)\\s*[\\}\\)]");
	static final Pattern OFFSET = Pattern.compile(
		"constexpr\\s+(?:inline\\s+)?[A-Za-z_:<>0-9]+\\s+([A-Za-z_][A-Za-z_0-9]*)\\s*(?:\\{\\s*(0x[0-9A-Fa-f]+)\\s*\\}|=\\s*(0x[0-9A-Fa-f]+)\\s*;)");
	static final Pattern LITERAL = Pattern.compile("([A-Za-z_][A-Za-z_0-9]*)\\.address\\(\\)\\s*\\+\\s*(0x[0-9A-Fa-f]+)");
	static final Pattern PLUS_HEX = Pattern.compile("\\+([0-9A-F]{5,7})\\b");

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		if (args.length < 3) {
			throw new IllegalArgumentException("EngineAudit <repo> <address library .bin> <out folder>");
		}
		Path repo = Paths.get(args[0]);
		readAddressLibrary(Paths.get(args[1]));
		outDir = Paths.get(args[2]);
		Files.createDirectories(outDir.resolve("decomp"));
		base = currentProgram.getImageBase();
		readSource(repo);
		readPdata();
		readVtables();
		dec = new DecompInterface();
		dec.openProgram(currentProgram);

		StringBuilder facts = new StringBuilder();
		facts.append("# Engine facts: every Address Library ID the plugin's source names, read in ").append(currentProgram.getName())
			.append(" (tools/engine-audit). Generated: do not edit.\n");
		Map<String, Long> nameToId = new HashMap<>();
		for (var e : idUses.entrySet()) {
			for (Use u : e.getValue()) {
				if (!u.name.isEmpty()) {
					nameToId.put(u.file + "#" + u.name, e.getKey());
				}
			}
			describeId(e.getKey(), e.getValue(), facts);
		}
		facts.append("\n# Hook sites: an offset constant that lands inside a function of its own file on a call or a jump\n");
		describeHooks(nameToId, facts);

		Files.writeString(outDir.resolve("facts.txt"), facts.toString(), StandardCharsets.UTF_8);
		Collections.sort(flags);
		Files.writeString(outDir.resolve("flags.txt"), String.join("\n", flags) + "\n", StandardCharsets.UTF_8);
		println("EngineAudit: " + idUses.size() + " ids, " + flags.size() + " flags, in " + outDir);
	}

	// ---- reading ----

	void readAddressLibrary(Path a_bin) throws IOException {
		ByteBuffer b = ByteBuffer.wrap(Files.readAllBytes(a_bin)).order(ByteOrder.LITTLE_ENDIAN);
		long count = b.getLong();
		for (long i = 0; i < count && b.remaining() >= 16; ++i) {
			long id = b.getLong();
			long off = b.getLong();
			idToRva.put(id, off);
			rvaToId.putIfAbsent(off, id);
		}
	}

	void readSource(Path a_repo) throws IOException {
		List<Path> files;
		try (Stream<Path> s = Stream.concat(Files.walk(a_repo.resolve("src")), Files.walk(a_repo.resolve("common")))) {
			files = s.filter(p -> p.toString().endsWith(".cpp") || p.toString().endsWith(".h")).sorted().collect(Collectors.toList());
		}
		for (Path p : files) {
			String rel = a_repo.relativize(p).toString().replace('\\', '/');
			List<String> lines = Files.readAllLines(p, StandardCharsets.UTF_8);
			fileLines.put(rel, lines);
			for (int i = 0; i < lines.size(); ++i) {
				String line = lines.get(i);
				String code = codeOf(line);
				String comment = commentOf(line);
				Matcher m = NAMED_ID.matcher(code);
				while (m.find()) {
					add(Long.parseLong(m.group(2)), rel, i + 1, m.group(1), comment);
				}
				m = INLINE_ID.matcher(code);
				while (m.find()) {
					add(Long.parseLong(m.group(1)), rel, i + 1, "", comment.isEmpty() ? line.trim() : comment);
				}
				m = OFFSET.matcher(code);
				while (m.find()) {
					Offset o = new Offset();
					o.file = rel;
					o.line = i + 1;
					o.name = m.group(1);
					o.value = Long.decode(m.group(2) != null ? m.group(2) : m.group(3));
					o.comment = comment;
					offsetsByFile.computeIfAbsent(rel, k -> new ArrayList<>()).add(o);
				}
				m = LITERAL.matcher(code);
				while (m.find()) {
					literalsByFile.computeIfAbsent(rel + "#" + m.group(1), k -> new ArrayList<>()).add(new long[] { Long.decode(m.group(2)), i + 1 });
				}
			}
		}
	}

	static String codeOf(String a_line) {
		int c = a_line.indexOf("//");
		return c < 0 ? a_line : a_line.substring(0, c);
	}

	static String commentOf(String a_line) {
		int c = a_line.indexOf("//");
		return c < 0 ? "" : a_line.substring(c + 2).trim();
	}

	void add(long a_id, String a_file, int a_line, String a_name, String a_comment) {
		Use u = new Use();
		u.file = a_file;
		u.line = a_line;
		u.name = a_name;
		u.comment = a_comment;
		idUses.computeIfAbsent(a_id, k -> new ArrayList<>()).add(u);
	}

	void readPdata() throws Exception {
		MemoryBlock b = currentProgram.getMemory().getBlock(".pdata");
		for (long i = 0; b != null && i < b.getSize() / 12; ++i) {
			Address a = b.getStart().add(i * 12);
			long begin = Integer.toUnsignedLong(getInt(a));
			long end = Integer.toUnsignedLong(getInt(a.add(4)));
			if (begin != 0) {
				pdata.add(new long[] { begin, end });
				pdataBegins.add(begin);
			}
		}
		pdata.sort((x, y) -> Long.compare(x[0], y[0]));
	}

	// Every vtable in the read-only data with an RTTI complete object locator in front of it: its class, and each slot.
	void readVtables() throws Exception {
		MemoryBlock rdata = currentProgram.getMemory().getBlock(".rdata");
		if (rdata == null) {
			return;
		}
		byte[] bytes = new byte[(int) rdata.getSize()];
		rdata.getBytes(rdata.getStart(), bytes);
		ByteBuffer b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
		long rdataRva = rva(rdata.getStart());
		long imageBase = base.getOffset();
		for (int i = 0; i + 16 <= bytes.length; i += 8) {
			long colVa = b.getLong(i);
			long colRva = colVa - imageBase;
			if (colRva < rdataRva || colRva + 0x18 > rdataRva + bytes.length) {
				continue;
			}
			int c = (int) (colRva - rdataRva);
			// x64 COL: signature 1, ..., the type descriptor's RVA at +0x0C, its own RVA at +0x14
			if (b.getInt(c) != 1 || Integer.toUnsignedLong(b.getInt(c + 0x14)) != colRva) {
				continue;
			}
			long first = b.getLong(i + 8) - imageBase;
			if (!isCode(first)) {
				continue;
			}
			String cls = className(Integer.toUnsignedLong(b.getInt(c + 0x0C)));
			int baseOffset = b.getInt(c + 4);
			String label = cls + (baseOffset != 0 ? "@0x" + Integer.toHexString(baseOffset) : "");
			long vtRva = rdataRva + i + 8;
			vtableAt.put(vtRva, label);
			for (int s = 0; i + 8 + s * 8 + 8 <= bytes.length; ++s) {
				long fn = b.getLong(i + 8 + s * 8) - imageBase;
				if (!isCode(fn)) {
					break;
				}
				vtableSlots.computeIfAbsent(fn, k -> new ArrayList<>()).add(label + " slot 0x" + Integer.toHexString(s));
			}
		}
	}

	String className(long a_tdRva) {
		try {
			String mangled = readCString(at(a_tdRva + 0x10), 200);
			if (mangled.startsWith(".?AV") || mangled.startsWith(".?AU")) {
				mangled = mangled.substring(4);
			}
			if (mangled.endsWith("@@")) {
				mangled = mangled.substring(0, mangled.length() - 2);
			}
			String[] parts = mangled.split("@");
			Collections.reverse(Arrays.asList(parts));
			return String.join("::", parts);
		} catch (Exception e) {
			return "?";
		}
	}

	// ---- describing ----

	void describeId(long a_id, List<Use> a_uses, StringBuilder a_out) throws Exception {
		a_out.append('\n');
		Long r = idToRva.get(a_id);
		String names = a_uses.stream().map(u -> (u.name.isEmpty() ? "(inline)" : u.name) + " " + u.file + ":" + u.line).distinct()
			.collect(Collectors.joining(", "));
		if (r == null) {
			a_out.append("ID ").append(a_id).append(": NOT IN THE ADDRESS LIBRARY (").append(names).append(")\n");
			flag(a_id, "not in the Address Library", a_uses.get(0));
			return;
		}
		long rva = r;
		a_out.append("ID ").append(a_id).append(" +").append(hex(rva)).append("  ").append(names).append('\n');
		for (Use u : a_uses) {
			if (!u.comment.isEmpty()) {
				a_out.append("  says: ").append(u.comment).append('\n');
			}
			Matcher m = PLUS_HEX.matcher(u.comment);
			if (m.find() && Long.parseLong(m.group(1), 16) != rva) {
				flag(a_id, "its comment says +" + m.group(1) + ", the Address Library has +" + hex(rva), u);
			}
		}
		if (!isCode(rva)) {
			String vt = vtableAt.get(rva);
			a_out.append("  data").append(vt != null ? ": the vtable of " + vt : "").append('\n');
			return;
		}
		// A function's start: its unwind entry's, or a leaf function's (one that calls nothing needs no unwind entry): an
		// address in no entry's range, right after padding (CC) or a return (C3).
		long inside = containing(rva);
		boolean entry = pdataBegins.contains(rva);
		boolean leaf = !entry && inside < 0 && afterPadding(rva);
		if (entry) {
			a_out.append("  code, a function's start\n");
		} else if (leaf) {
			a_out.append("  code, a leaf function's start (no unwind entry)\n");
		} else if (inside >= 0) {
			a_out.append("  code, NOT a function's start (inside +").append(hex(inside)).append(")\n");
			flag(a_id, "is inside a function (+" + hex(inside) + "), not at a function's start", a_uses.get(0));
		} else {
			a_out.append("  code, NOT a function's start (no unwind entry, and not after padding or a return)\n");
			flag(a_id, "is code in no function's range, and not after padding or a return", a_uses.get(0));
		}
		for (String slot : vtableSlots.getOrDefault(rva, List.of())) {
			a_out.append("  in vtable: ").append(slot).append('\n');
		}
		Function f = functionAt(rva);
		if (f == null) {
			a_out.append("  (no function could be made)\n");
			return;
		}
		DecompileResults d = dec.decompileFunction(f, 90, monitor);
		if (d != null && d.decompileCompleted()) {
			a_out.append("  params: ").append(d.getHighFunction().getFunctionPrototype().getNumParams()).append('\n');
			Files.writeString(outDir.resolve("decomp").resolve(a_id + ".c"), "// ID " + a_id + " +" + hex(rva) + " " + names + "\n" + d.getDecompiledFunction().getC(),
				StandardCharsets.UTF_8);
		}
		TreeSet<String> calls = new TreeSet<>();
		TreeSet<String> texts = new TreeSet<>();
		InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
		while (it.hasNext()) {
			Instruction ins = it.next();
			if (ins.getFlowType().isCall()) {
				for (Address t : ins.getFlows()) {
					long tr = rva(t);
					Long tid = rvaToId.get(tr);
					calls.add("+" + hex(tr) + (tid != null ? " (ID " + tid + ")" : ""));
				}
			}
			for (Reference ref : ins.getReferencesFrom()) {
				Address to = ref.getToAddress();
				if (to.isMemoryAddress() && !isCode(rva(to))) {
					String s = text(to);
					if (s != null) {
						texts.add('"' + s + '"');
					}
				}
			}
		}
		a_out.append("  size: ").append(f.getBody().getNumAddresses()).append(" bytes, callers: ").append(callers(rva)).append('\n');
		if (!calls.isEmpty()) {
			a_out.append("  calls: ").append(String.join(", ", calls)).append('\n');
		}
		if (!texts.isEmpty()) {
			a_out.append("  text: ").append(String.join(", ", texts)).append('\n');
		}
	}

	// Each offset is paired with the function it is added to: FN.address() + OFF, CallAt(FN, OFF), { FN, OFF }, or a
	// variable whose nearest assignment above is FN.address(), then "+ OFF"; failing that, the function declared nearest above it (12 lines).
	// A pair by use is a hook site: it must land in the function on a call or a jump, or it is flagged. A pair by nearness is
	// reported only when it does (the offset may be a field's, not a site's).

	void describeHooks(Map<String, Long> a_nameToId, StringBuilder a_out) throws Exception {
		for (var e : offsetsByFile.entrySet()) {
			String file = e.getKey();
			List<String> lines = fileLines.get(file);
			Map<String, Long> fnIds = new TreeMap<>();  // this file's function constants
			Map<String, Integer> fnLine = new HashMap<>();
			for (var n : a_nameToId.entrySet()) {
				if (n.getKey().startsWith(file + "#")) {
					Long r = idToRva.get(n.getValue());
					if (r != null && isCode(r)) {
						String name = n.getKey().substring(file.length() + 1);
						fnIds.put(name, n.getValue());
						for (Use u : idUses.get(n.getValue())) {
							if (u.file.equals(file) && u.name.equals(name)) {
								fnLine.put(name, u.line);
							}
						}
					}
				}
			}
			for (Offset o : e.getValue()) {
				Pattern word = Pattern.compile("\\b" + o.name + "\\b");
				TreeSet<String> byUse = new TreeSet<>();
				for (int i = 0; i < lines.size(); ++i) {
					if (i + 1 == o.line) {
						continue;
					}
					String code = codeOf(lines.get(i));
					if (!word.matcher(code).find()) {
						continue;
					}
					for (String fn : fnIds.keySet()) {
						// FN.address() + OFF, CallAt(FN, OFF), { FN, OFF }
						if (Pattern.compile("\\b" + fn + "\\s*\\.address\\(\\)\\s*\\+\\s*" + o.name + "\\b|\\b" + fn + "\\s*,\\s*" + o.name + "\\b").matcher(code).find()) {
							byUse.add(fn);
						}
					}
					// var + OFF, where var's nearest assignment above is FN.address()
					Matcher v = Pattern.compile("\\b([A-Za-z_][A-Za-z_0-9]*)\\s*\\+\\s*" + o.name + "\\b").matcher(code);
					while (v.find()) {
						Pattern set = Pattern.compile("\\b" + v.group(1) + "\\s*=\\s*([A-Za-z_][A-Za-z_0-9]*)\\.address\\(\\)");
						for (int j = i; j >= 0 && j > i - 80; --j) {
							Matcher s = set.matcher(codeOf(lines.get(j)));
							if (s.find()) {
								if (fnIds.containsKey(s.group(1))) {
									byUse.add(s.group(1));
								}
								break;
							}
						}
					}
				}
				if (!byUse.isEmpty()) {
					for (String fn : byUse) {
						checkSite(file, fnIds.get(fn), idToRva.get(fnIds.get(fn)), o.value, o.name, o.line, o.comment, true, a_out);
					}
					continue;
				}
				String near = null;
				int nearLine = -1;
				for (var fl : fnLine.entrySet()) {
					if (fl.getValue() <= o.line && o.line - fl.getValue() <= 12 && fl.getValue() > nearLine) {
						near = fl.getKey();
						nearLine = fl.getValue();
					}
				}
				if (near != null) {
					checkSite(file, fnIds.get(near), idToRva.get(fnIds.get(near)), o.value, o.name, o.line, o.comment, false, a_out);
				}
			}
		}
		for (var e : literalsByFile.entrySet()) {
			String[] key = e.getKey().split("#");
			Long id = a_nameToId.get(e.getKey());
			Long r = id != null ? idToRva.get(id) : null;
			if (r == null || !isCode(r)) {
				continue;
			}
			for (long[] lit : e.getValue()) {
				checkSite(key[0], id, r, lit[0], "0x" + Long.toHexString(lit[0]), (int) lit[1], "", true, a_out);
			}
		}
	}

	// A site: what is there. Used as a hook (a_byUse), it must be a call or a jump inside the function, or it is flagged.
	void checkSite(String a_file, long a_id, long a_fn, long a_off, String a_name, int a_line, String a_comment, boolean a_byUse, StringBuilder a_out) throws Exception {
		if (a_off == 0 || a_off > 0x20000) {
			return;
		}
		Function f = functionAt(a_fn);
		long site = a_fn + a_off;
		String where = String.format("%s:%d %s = ID %d +%s + 0x%X = +%s", a_file, a_line, a_name, a_id, hex(a_fn), a_off, hex(site));
		if (f == null) {
			return;
		}
		// Past the body traced from the start (with no analysis, a jump table isn't followed): decoded at the site itself, and
		// checked as a use only, a nearness pair being likely a field's offset.
		boolean traced = f.getBody().contains(at(site));
		if (!traced) {
			if (!a_byUse) {
				return;
			}
			where += " (past the traced body)";
			disassemble(at(site));
		}
		Instruction ins = currentProgram.getListing().getInstructionAt(at(site));
		if (ins == null) {
			if (a_byUse) {
				a_out.append(where).append(": not an instruction's start\n");
				flags.add(where + ": not an instruction's start (inside one)");
			}
			return;
		}
		FlowType ft = ins.getFlowType();
		if (!(ft.isCall() || ft.isJump())) {
			if (a_byUse) {
				a_out.append(where).append(": ").append(ins.toString()).append('\n');
				if (!traced) {
					flags.add(where + ": " + ins + ", not a call or a jump");
				}
			}
			return;
		}
		StringBuilder target = new StringBuilder();
		Set<Long> targets = new HashSet<>();
		for (Address t : ins.getFlows()) {
			long tr = rva(t);
			targets.add(tr);
			Long tid = rvaToId.get(tr);
			target.append("+").append(hex(tr)).append(tid != null ? " (ID " + tid + ")" : "");
		}
		a_out.append(String.format("%s:%d %s = ID %d +%s + 0x%X = +%s: %s %s%s%n", a_file, a_line, a_name, a_id, hex(a_fn), a_off, hex(site), ins.getMnemonicString(),
			target.length() > 0 ? target : "(through a pointer)", ins.getLength() == 5 ? "" : " (" + ins.getLength() + " bytes)"));
		Matcher m = PLUS_HEX.matcher(a_comment);
		// A comment may give the site, or where its call goes ("E8 to Workshop::IsPowered (+382530)").
		if (m.find() && Long.parseLong(m.group(1), 16) != site && !targets.contains(Long.parseLong(m.group(1), 16))) {
			flags.add(String.format("%s:%d %s: its comment says +%s, the site is +%s", a_file, a_line, a_name, m.group(1), hex(site)));
		}
	}

	// ---- the game's code ----

	// The function at a_rva, its code disassembled and its body made from it (the import has no analysis: a function made before
	// its code was disassembled has a body of one byte).
	Set<Long> bodied = new HashSet<>();

	Function functionAt(long a_rva) throws Exception {
		if (!isCode(a_rva)) {
			return null;
		}
		Address a = at(a_rva);
		disassemble(a);
		Function f = getFunctionAt(a);
		if (f == null) {
			f = createFunction(a, null);
		}
		if (f != null && bodied.add(a_rva)) {
			ghidra.app.cmd.function.CreateFunctionCmd.fixupFunctionBody(currentProgram, f, monitor);
		}
		return f;
	}

	long containing(long a_rva) {
		long best = -1;
		for (long[] e : pdata) {
			if (e[0] <= a_rva && a_rva < e[1]) {
				best = e[0];
			}
			if (e[0] > a_rva) {
				break;
			}
		}
		return best;
	}

	// How many E8 calls in the code reach a_rva: one pass over the code counting those that reach any ID the source names.
	// (A byte E8 inside another instruction can count too; the count is a size, not a list.)
	Map<Long, Integer> callerCounts;

	int callers(long a_rva) throws Exception {
		if (callerCounts == null) {
			callerCounts = new HashMap<>();
			Set<Long> wanted = new HashSet<>();
			for (long id : idUses.keySet()) {
				Long r = idToRva.get(id);
				if (r != null) {
					wanted.add(r);
				}
			}
			for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
				if (!b.isExecute() || !b.isInitialized()) {
					continue;
				}
				byte[] code = codeOf(b);
				long start = rva(b.getStart());
				for (int i = 0; i + 5 <= code.length; ++i) {
					if (code[i] == (byte) 0xE8) {
						int disp = (code[i + 1] & 0xFF) | (code[i + 2] & 0xFF) << 8 | (code[i + 3] & 0xFF) << 16 | (code[i + 4] & 0xFF) << 24;
						long t = start + i + 5 + disp;
						if (wanted.contains(t)) {
							callerCounts.merge(t, 1, Integer::sum);
						}
					}
				}
			}
		}
		return callerCounts.getOrDefault(a_rva, 0);
	}

	Map<MemoryBlock, byte[]> codeCache = new HashMap<>();

	byte[] codeOf(MemoryBlock a_block) throws Exception {
		byte[] c = codeCache.get(a_block);
		if (c == null) {
			c = new byte[(int) a_block.getSize()];
			a_block.getBytes(a_block.getStart(), c);
			codeCache.put(a_block, c);
		}
		return c;
	}

	boolean afterPadding(long a_rva) {
		try {
			byte b = getByte(at(a_rva - 1));
			return b == (byte) 0xCC || b == (byte) 0xC3 || b == (byte) 0x90;
		} catch (Exception e) {
			return false;
		}
	}

	boolean isCode(long a_rva) {
		if (a_rva < 0 || a_rva > 0x10000000L) {
			return false;  // not an address in the image (a stray value read as a pointer)
		}
		MemoryBlock b = currentProgram.getMemory().getBlock(at(a_rva));
		return b != null && b.isExecute();
	}

	String text(Address a_at) {
		try {
			String s = readCString(a_at, 120);
			if (s.length() < 4) {
				return null;
			}
			for (char c : s.toCharArray()) {
				if (c < 0x20 || c > 0x7E) {
					return null;
				}
			}
			return s;
		} catch (Exception e) {
			return null;
		}
	}

	String readCString(Address a_at, int a_max) throws Exception {
		StringBuilder sb = new StringBuilder();
		for (int i = 0; i < a_max; ++i) {
			byte c = getByte(a_at.add(i));
			if (c == 0) {
				return sb.toString();
			}
			sb.append((char) (c & 0xFF));
		}
		return sb.toString();
	}

	void flag(long a_id, String a_what, Use a_use) {
		flags.add(String.format("%s:%d %s (ID %d): %s", a_use.file, a_use.line, a_use.name.isEmpty() ? "(inline)" : a_use.name, a_id, a_what));
	}

	long rva(Address a) {
		return a.subtract(base);
	}

	Address at(long a_rva) {
		return base.add(a_rva);
	}

	static String hex(long a_v) {
		return Long.toHexString(a_v).toUpperCase();
	}
}
