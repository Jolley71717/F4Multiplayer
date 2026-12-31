// ApplyTypes: puts CommonLibF4's class layouts on the analyzed Ghidra project of Fallout4.exe, so the decompiled game
// reads "this->currentProcess" where it read "*(longlong *)(param_1 + 0x300)" (tools/engine-audit/README.md, "Typed").
// Arguments: the types PDB and classes.tsv that types.ps1 builds, the Address Library file, CommonLibF4's include
// folder, and types.ps1's bases.tsv.
//
//   1. The PDB's types (every class CommonLibF4 declares, laid out by the compiler from the headers) go into the
//      program's data types, under /CommonLibF4.pdb. Nothing else of the PDB is applied: it is not the game's.
//      Ghidra lays a class out with its own members only (its bases' bytes are left blank), so each class then gets
//      its bases' members laid in at the offsets the compiler gave them (bases.tsv), and its vtable pointer
//      ("vftable"): this->formID reads on an Actor, (*this->vftable[0x8c])() calls its slot 0x8c.
//   2. A class is trusted only when its header static_asserts its size (classes.tsv's last column) and the PDB's layout
//      has that size.
//   3. Every function in a trusted class's vtable (the game's own RTTI) gets "this" typed as that class: the class whose
//      every vtable holding the function derives from it at offset 0, the most derived such one. A function shared by
//      unrelated classes (the linker folds identical bodies) gets nothing.
//   4. So do the non-virtual members CommonLibF4 calls with "this" (decltype(&Class::Func) and func(this, ...)).
//   5. The globals CommonLibF4 reads through REL::Relocation<T*> (singletons and the like) get their type.
// A function whose parameters the decompiler only guessed gets them committed first (as Ghidra's own Decompiler
// Parameter ID does), so its first one can hold the type. Run it on a copy of the analyzed project, not read-only.
//@category F4MP

import ghidra.app.decompiler.*;
import ghidra.app.decompiler.parallel.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.bin.format.pdb2.pdbreader.*;
import ghidra.app.util.importer.MessageLog;
import ghidra.app.util.pdb.pdbapplicator.*;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.pcode.HighFunction;
import ghidra.program.model.pcode.HighFunctionDBUtil;
import ghidra.program.model.symbol.*;
import ghidra.util.task.TaskMonitor;
import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.regex.*;
import java.util.stream.*;

public class ApplyTypes extends GhidraScript {
	static final String ROOT = "CommonLibF4.pdb";

	Map<Long, Long> idToRva = new HashMap<>();
	Address base;
	DataTypeManager dtm;

	Map<String, Structure> structs = new HashMap<>();   // normalized C++ name -> the PDB's struct (unambiguous ones)
	Map<String, Structure> trusted = new HashMap<>();   // the same, for the classes whose size the headers assert

	// RTTI: a class is its type descriptor's address
	Map<Long, String> tdName = new HashMap<>();          // type descriptor -> class name (Ghidra's namespace)
	Map<Long, Set<Long>> zeroBases = new HashMap<>();    // class -> every class it holds at offset 0, itself included

	int typedVirtual, typedMember, typedGlobals, committed, sharedSkipped, untrustedSkipped;
	int flattened, flattenConflicts;

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		Path pdb = Paths.get(args[0]);
		Path classes = Paths.get(args[1]);
		readAddressLibrary(Paths.get(args[2]));
		Path include = Paths.get(args[3]);
		Path bases = Paths.get(args[4]);
		base = currentProgram.getImageBase();
		dtm = currentProgram.getDataTypeManager();

		boolean fresh = loadPdb(pdb);
		indexStructs();
		if (fresh) {
			flattenAll(bases);
			println(String.format("ApplyTypes: %d classes given their bases' members (%d members that didn't fit left out)", flattened, flattenConflicts));
		}
		readClasses(classes);
		println(String.format("ApplyTypes: %d structs from the PDB, %d trusted classes", structs.size(), trusted.size()));

		Map<Function, Structure> targets = new LinkedHashMap<>();
		rtti();
		vtableTargets(targets);
		typedVirtual = targets.size();
		memberTargets(include, targets);
		typedMember = targets.size() - typedVirtual;
		applyThis(targets);
		globals(include);
		println(String.format("ApplyTypes: this typed on %d virtual and %d other member functions (%d parameter lists committed); "
			+ "%d shared by unrelated classes and %d of untrusted classes left as they were; %d globals typed",
			typedVirtual, typedMember, committed, sharedSkipped, untrustedSkipped, typedGlobals));
	}

	// ---- 1. the PDB's types ------------------------------------------------------------------------------------------

	boolean loadPdb(Path a_pdb) throws Exception {
		if (dtm.getCategory(new CategoryPath(CategoryPath.ROOT, ROOT)) != null) {
			println("ApplyTypes: the PDB's types are already in (" + ROOT + ")");
			return false;
		}
		PdbReaderOptions ro = new PdbReaderOptions();
		PdbApplicatorOptions ao = new PdbApplicatorOptions();
		ao.setProcessingControl(PdbApplicatorControl.DATA_TYPES_ONLY);
		MessageLog log = new MessageLog();
		try (AbstractPdb p = PdbParser.parse(a_pdb.toFile(), ro, monitor)) {
			p.deserialize();
			// DATA_TYPES_ONLY: nothing but the types is applied (the applicator wants the program all the same: it reads
			// its symbols, and marks it "PDB loaded").
			// Its two public ways in don't fit a script: one wants an auto-analysis session, the other also disassembles
			// at the PDB's function addresses (those of the PDB's own DLL, not the game's). So its types step alone, as
			// the first of them runs it.
			DefaultPdbApplicator a = new DefaultPdbApplicator(p, currentProgram, dtm, base, ao, monitor, log);
			java.lang.reflect.Field state = DefaultPdbApplicator.class.getDeclaredField("pdbAnalysisLookupState");
			state.setAccessible(true);
			state.set(a, DefaultPdbApplicator.getPdbAnalysisLookupState(null, false));
			for (String step : new String[] { "doPdbPreWork", "doPdbTypesAndMainSymbolsWork" }) {
				java.lang.reflect.Method m = DefaultPdbApplicator.class.getDeclaredMethod(step);
				m.setAccessible(true);
				m.invoke(a);
			}
		}
		println("ApplyTypes: PDB types loaded");
		return true;
	}

	// Each class with bases or a vtable pointer: its own members (Ghidra's "members only" layout), its vtable pointer, and
	// each direct base's members (that base laid out the same way first), at the compiler's offsets. Built aside, then
	// put in place of the PDB's struct (same type, so every pointer to it in other types sees the members too).
	Map<String, List<String[]>> baseRows = new HashMap<>();
	Set<String> virtualBases = new HashSet<>();
	Map<String, StructureDataType> flat = new HashMap<>();

	void flattenAll(Path a_tsv) throws Exception {
		for (String line : Files.readAllLines(a_tsv, StandardCharsets.UTF_8)) {
			String[] f = line.split("\t", -1);
			if (f.length < 4) {
				continue;
			}
			String n = norm(f[0]);
			if (f[1].equals("vbase")) {
				virtualBases.add(n);  // a virtual base's place isn't fixed: left as Ghidra laid it out
			} else {
				baseRows.computeIfAbsent(n, k -> new ArrayList<>()).add(f);
			}
		}
		for (String n : baseRows.keySet()) {
			flatten(n);
		}
		for (var e : flat.entrySet()) {
			if (e.getValue() == null) {
				continue;
			}
			structs.get(e.getKey()).replaceWith(e.getValue());
			flattened++;
		}
	}

	StructureDataType flatten(String a_n) {
		if (flat.containsKey(a_n)) {
			return flat.get(a_n);
		}
		flat.put(a_n, null);  // (a cycle can't happen, but would end here)
		Structure s = structs.get(a_n);
		List<String[]> rows = baseRows.get(a_n);
		if (s == null || rows == null || virtualBases.contains(a_n)) {
			return null;
		}
		StructureDataType f = new StructureDataType(s.getCategoryPath(), s.getName(), s.getLength(), dtm);
		for (DataTypeComponent c : s.getDefinedComponents()) {
			if (!filler(c)) {
				copy(f, c, c.getOffset(), c.getFieldName());
			}
		}
		DataType vft = dtm.getPointer(dtm.getPointer(VoidDataType.dataType));
		for (String[] r : rows) {
			int off = Integer.parseInt(r[2]);
			if (r[1].equals("vfptr")) {
				put(f, off, vft, "vftable");
				continue;
			}
			String bn = norm(r[3]);
			Structure b = flatten(bn);
			if (b == null) {
				b = structs.get(bn);
			}
			if (b == null || virtualBases.contains(bn)) {
				flattenConflicts++;
				continue;
			}
			for (DataTypeComponent c : b.getDefinedComponents()) {
				if (filler(c)) {
					continue;
				}
				String name = c.getFieldName();
				if ("vftable".equals(name) && off + c.getOffset() != 0) {
					name = "vftable_" + b.getName().replaceAll("[^A-Za-z0-9_]+", "_").replaceAll("_+$", "");  // a secondary base's
				}
				copy(f, c, off + c.getOffset(), name);
			}
		}
		flat.put(a_n, f);
		return f;
	}

	static boolean filler(DataTypeComponent a_c) {
		DataType d = a_c.getDataType();
		if (d instanceof Array a) {
			d = a.getDataType();
		}
		String n = a_c.getFieldName();
		return d instanceof Undefined || d == DataType.DEFAULT || n != null && n.startsWith("_padding");
	}

	void copy(StructureDataType a_f, DataTypeComponent a_c, int a_off, String a_name) {
		try {
			if (a_c.isBitFieldComponent()) {
				BitFieldDataType bf = (BitFieldDataType) a_c.getDataType();
				a_f.insertBitFieldAt(a_off, a_c.getLength(), bf.getBitOffset(), bf.getBaseDataType(), bf.getDeclaredBitSize(), a_name, a_c.getComment());
			} else {
				a_f.replaceAtOffset(a_off, a_c.getDataType(), a_c.getLength(), a_name, a_c.getComment());
			}
		} catch (Exception e) {
			flattenConflicts++;
		}
	}

	void put(StructureDataType a_f, int a_off, DataType a_dt, String a_name) {
		try {
			a_f.replaceAtOffset(a_off, a_dt, a_dt.getLength(), a_name, null);
		} catch (Exception e) {
			flattenConflicts++;
		}
	}

	// ---- 2. which classes, by name ---------------------------------------------------------------------------------

	// One spelling for a class name, from the PDB ("RE::BSTEventSink<RE::TESDeathEvent>"), classes.tsv
	// ("RE::BSTEventSink<class RE::TESDeathEvent>"), the headers ("BSTEventSink<TESDeathEvent>") and Ghidra's RTTI names
	// ("BSTEventSink<class_TESDeathEvent>", "void*___ptr64").
	static String norm(String a) {
		String s = a.replaceAll("_*\\s*__ptr64", "");
		s = s.replace("RE::", "");
		s = s.replaceAll("\\b(class|struct|union|enum)[ _]", "");
		s = s.replaceAll("\\bconst\\b", "").replaceAll("_const\\b", "");
		s = s.replaceAll("[\\s_]", "");
		return s;
	}

	void indexStructs() {
		Set<String> dup = new HashSet<>();
		Iterator<Structure> it = dtm.getAllStructures();
		while (it.hasNext()) {
			Structure s = it.next();
			CategoryPath c = s.getCategoryPath();
			List<String> path = c.asList();
			if (path.isEmpty() || !path.get(0).equals(ROOT) || s.getName().contains(".conflict")) {
				continue;
			}
			String cpp = String.join("::", path.subList(1, path.size()));
			cpp = (cpp.isEmpty() ? "" : cpp + "::") + s.getName();
			String n = norm(cpp);
			if (structs.containsKey(n) && !dup.contains(n)) {
				dup.add(n);
			}
			structs.put(n, s);
		}
		dup.forEach(structs::remove);
	}

	void readClasses(Path a_tsv) throws IOException {
		for (String line : Files.readAllLines(a_tsv, StandardCharsets.UTF_8)) {
			String[] f = line.split("\t");
			if (f.length < 3 || !f[2].equals("1")) {
				continue;
			}
			String n = norm(f[0]);
			Structure s = structs.get(n);
			if (s != null && s.getLength() == Integer.parseInt(f[1])) {
				trusted.put(n, s);
			}
		}
	}

	// A class named in the headers relative to where it is written: the trusted class whose name ends with it.
	Structure resolve(String a_name, Map<String, Structure> a_in) {
		String n = norm(a_name);
		Structure s = a_in.get(n);
		if (s != null) {
			return s;
		}
		Structure found = null;
		for (var e : a_in.entrySet()) {
			if (e.getKey().endsWith("::" + n)) {
				if (found != null) {
					return null;  // ambiguous
				}
				found = e.getValue();
			}
		}
		return found;
	}

	// ---- 3. the vtables ------------------------------------------------------------------------------------------------

	void rtti() throws Exception {
		SymbolIterator it = currentProgram.getSymbolTable().getSymbols("vftable");
		while (it.hasNext()) {
			Symbol v = it.next();
			long[] col = col(v.getAddress());
			if (col == null) {
				continue;
			}
			long td = col[1];
			if (col[0] == 0) {
				tdName.putIfAbsent(td, v.getParentNamespace().getName(true));
			}
			hierarchy(td, col[2]);
		}
	}

	// The vtable's Complete Object Locator: {its this-offset, the type descriptor, the class hierarchy}, or null.
	long[] col(Address a_vtable) {
		try {
			long p = getLong(a_vtable.subtract(8)) - base.getOffset();
			if (p <= 0 || p > 0x10000000L) {
				return null;
			}
			Address c = base.add(p);
			if (getInt(c) != 1 || (getInt(c.add(20)) & 0xFFFFFFFFL) != p) {
				return null;
			}
			return new long[] { getInt(c.add(4)), getInt(c.add(12)) & 0xFFFFFFFFL, getInt(c.add(16)) & 0xFFFFFFFFL };
		} catch (Exception e) {
			return null;
		}
	}

	void hierarchy(long a_td, long a_chd) throws Exception {
		if (zeroBases.containsKey(a_td)) {
			return;
		}
		Set<Long> bases = new HashSet<>();
		bases.add(a_td);
		Address chd = base.add(a_chd);
		int n = getInt(chd.add(8));
		Address arr = base.add(getInt(chd.add(12)) & 0xFFFFFFFFL);
		for (int i = 0; i < n && i < 512; ++i) {
			Address bcd = base.add(getInt(arr.add(4L * i)) & 0xFFFFFFFFL);
			long btd = getInt(bcd) & 0xFFFFFFFFL;
			int mdisp = getInt(bcd.add(8));
			int pdisp = getInt(bcd.add(12));
			if (mdisp == 0 && pdisp == -1) {
				bases.add(btd);
			}
		}
		zeroBases.put(a_td, bases);
	}

	void vtableTargets(Map<Function, Structure> a_out) throws Exception {
		SymbolTable st = currentProgram.getSymbolTable();
		Map<Function, Set<Long>> holders = new HashMap<>();
		SymbolIterator it = st.getSymbols("vftable");
		while (it.hasNext()) {
			Symbol v = it.next();
			long[] col = col(v.getAddress());
			if (col == null || col[0] != 0) {
				continue;  // a secondary vtable's this points into the object
			}
			Address at = v.getAddress();
			for (int slot = 0; slot < 1024; ++slot) {
				long p;
				try {
					p = getLong(at.add(slot * 8L));
				} catch (Exception e) {
					break;
				}
				long r = p - base.getOffset();
				MemoryBlock b = r > 0 && r < 0x10000000L ? currentProgram.getMemory().getBlock(base.add(r)) : null;
				if (b == null || !b.isExecute()) {
					break;
				}
				if (slot > 0 && Arrays.stream(st.getSymbols(at.add(slot * 8L))).anyMatch(s -> s.getName().equals("vftable"))) {
					break;
				}
				Function f = getFunctionAt(base.add(r));
				if (f != null && !f.isThunk()) {
					holders.computeIfAbsent(f, k -> new HashSet<>()).add(col[1]);
				}
			}
		}
		for (var e : holders.entrySet()) {
			// The classes every holder has at offset 0; of them, the one holding all the others.
			Set<Long> common = null;
			for (long h : e.getValue()) {
				Set<Long> z = zeroBases.getOrDefault(h, Set.of(h));
				if (common == null) {
					common = new HashSet<>(z);
				} else {
					common.retainAll(z);
				}
			}
			Long best = null;
			for (long c : common) {
				if (zeroBases.getOrDefault(c, Set.of(c)).containsAll(common)) {
					best = c;
				}
			}
			if (best == null) {
				sharedSkipped++;
				continue;
			}
			String name = tdName.get(best);
			if (name == null) {
				name = demangle(best);
			}
			Structure s = name == null ? null : trusted.get(norm(name));
			if (s == null) {
				untrustedSkipped++;
				continue;
			}
			a_out.put(e.getKey(), s);
		}
	}

	// ".?AVInner@Outer@@" -> Outer::Inner; templates and the rest: null.
	String demangle(long a_td) {
		try {
			Address a = base.add(a_td + 16);
			StringBuilder sb = new StringBuilder();
			for (int i = 0; i < 512; ++i) {
				byte b = getByte(a.add(i));
				if (b == 0) {
					break;
				}
				sb.append((char) b);
			}
			String m = sb.toString();
			if (!m.matches("\\.\\?A[UV][A-Za-z_0-9@]+@@")) {
				return null;
			}
			List<String> parts = new ArrayList<>(Arrays.asList(m.substring(4, m.length() - 2).split("@")));
			Collections.reverse(parts);
			return String.join("::", parts);
		} catch (Exception e) {
			return null;
		}
	}

	// ---- 4. non-virtual members --------------------------------------------------------------------------------------

	static final Pattern DECLTYPE = Pattern.compile("decltype\\(&([A-Za-z_][A-Za-z_0-9:<>, ]*)::([A-Za-z_0-9]+)\\)");
	static final Pattern TABLE_REF = Pattern.compile("\\bID::([A-Za-z_][A-Za-z_0-9:]*)");
	static final Pattern INLINE_ID = Pattern.compile("REL::ID\\s*[\\(\\{]\\s*(\\d+)\\s*[\\)\\}]");
	static final Pattern CALL_THIS = Pattern.compile("\\bfunc\\(\\s*this\\b");

	void memberTargets(Path a_include, Map<Function, Structure> a_out) throws IOException {
		Map<String, Long> table = idTable(a_include.resolve("RE/IDs.h"));
		try (Stream<Path> s = Files.walk(a_include.resolve("RE"))) {
			for (Path p : s.filter(x -> x.toString().endsWith(".h")).sorted().collect(Collectors.toList())) {
				List<String> lines = Files.readAllLines(p, StandardCharsets.UTF_8);
				for (int i = 0; i < lines.size(); ++i) {
					Matcher d = DECLTYPE.matcher(lines.get(i));
					if (!d.find()) {
						continue;
					}
					Long id = null;
					boolean viaThis = false;
					for (int j = i; j < Math.min(lines.size(), i + 6); ++j) {
						String l = lines.get(j);
						if (id == null) {
							Matcher m = INLINE_ID.matcher(l);
							Matcher t = TABLE_REF.matcher(l);
							if (m.find()) {
								id = Long.parseLong(m.group(1));
							} else if (l.contains("Relocation") && t.find()) {
								id = table.get(t.group(1));
							}
						}
						if (CALL_THIS.matcher(l).find()) {
							viaThis = true;
						}
						if (l.contains("}") && j > i && !l.contains("{")) {
							break;  // the end of the function
						}
					}
					Long rva = id == null ? null : idToRva.get(id);
					if (!viaThis || rva == null) {
						continue;
					}
					Structure cls = resolve(d.group(1), trusted);
					Function f = getFunctionAt(base.add(rva));
					if (cls == null || f == null || f.isThunk() || a_out.containsKey(f)) {
						continue;
					}
					a_out.put(f, cls);
				}
			}
		}
	}

	// RE/IDs.h: "namespace Actor { inline constexpr REL::ID AddPerk{ 2230121 }; }" -> "Actor::AddPerk" -> 2230121
	static final Pattern NAMESPACE = Pattern.compile("^\\s*namespace\\s+([A-Za-z_][A-Za-z_0-9:]*)");
	static final Pattern TABLE_ID = Pattern.compile("REL::ID\\s+([A-Za-z_][A-Za-z_0-9]*)\\s*\\{\\s*(\\d+)\\s*\\}");

	Map<String, Long> idTable(Path a_file) throws IOException {
		Map<String, Long> out = new HashMap<>();
		Deque<String> stack = new ArrayDeque<>();
		Deque<Integer> depthAt = new ArrayDeque<>();
		int depth = 0;
		String pending = null;
		for (String line : Files.readAllLines(a_file, StandardCharsets.UTF_8)) {
			Matcher n = NAMESPACE.matcher(line);
			if (n.find()) {
				pending = n.group(1);
			}
			Matcher m = TABLE_ID.matcher(line);
			if (m.find()) {
				List<String> parts = new ArrayList<>();
				Iterator<String> it = stack.descendingIterator();
				while (it.hasNext()) {
					String ns = it.next();
					if (!ns.equals("RE::ID") && !ns.equals("RE") && !ns.equals("ID")) {
						parts.add(ns);
					}
				}
				parts.add(m.group(1));
				out.put(String.join("::", parts), Long.parseLong(m.group(2)));
			}
			for (char ch : line.toCharArray()) {
				if (ch == '{' && pending != null) {
					++depth;
					stack.push(pending);
					depthAt.push(depth);
					pending = null;
				} else if (ch == '{') {
					++depth;
				} else if (ch == '}') {
					if (!depthAt.isEmpty() && depthAt.peek() == depth) {
						depthAt.pop();
						stack.pop();
					}
					--depth;
				}
			}
		}
		return out;
	}

	// ---- typing this ---------------------------------------------------------------------------------------------------

	void applyThis(Map<Function, Structure> a_targets) throws Exception {
		// The decompiler's own parameters first, where only it has them (as its Parameter ID analysis commits them).
		List<Function> guess = new ArrayList<>();
		for (Function f : a_targets.keySet()) {
			if (f.getSignatureSource() == SourceType.DEFAULT || f.getParameterCount() == 0) {
				guess.add(f);
			}
		}
		println("ApplyTypes: committing the parameters of " + guess.size() + " functions");
		AtomicInteger ok = new AtomicInteger();
		DecompilerCallback<Boolean> cb = new DecompilerCallback<>(currentProgram, new DecompileConfigurer() {
			@Override
			public void configure(DecompInterface d) {
				d.toggleCCode(false);
				d.toggleSyntaxTree(true);
				d.setSimplificationStyle("decompile");
			}
		}) {
			@Override
			public Boolean process(DecompileResults r, TaskMonitor m) {
				HighFunction h = r.getHighFunction();
				if (h == null) {
					return false;
				}
				try {
					HighFunctionDBUtil.commitParamsToDatabase(h, true, HighFunctionDBUtil.ReturnCommitOption.COMMIT, SourceType.ANALYSIS);
					ok.incrementAndGet();
					return true;
				} catch (Exception e) {
					return false;
				}
			}
		};
		cb.setTimeout(60);
		try {
			for (int i = 0; i < guess.size(); i += 4000) {
				ParallelDecompiler.decompileFunctions(cb, guess.subList(i, Math.min(guess.size(), i + 4000)), monitor);
				println("ApplyTypes: " + Math.min(guess.size(), i + 4000) + " of " + guess.size());
			}
		} finally {
			cb.dispose();
		}
		committed = ok.get();

		int done = 0;
		for (var e : a_targets.entrySet()) {
			Function f = e.getKey();
			if (f.getParameterCount() == 0) {
				continue;
			}
			Parameter p = f.getParameter(0);
			if (p.getLength() != 8 || p.isAutoParameter()) {
				continue;
			}
			try {
				p.setDataType(dtm.getPointer(e.getValue()), SourceType.USER_DEFINED);
				try {
					p.setName("this", SourceType.USER_DEFINED);
				} catch (Exception x) {
					p.setName("self", SourceType.USER_DEFINED);
				}
				done++;
			} catch (Exception x) {
				printerr("ApplyTypes: " + f.getName() + ": " + x.getMessage());
			}
		}
		println("ApplyTypes: this typed on " + done + " functions");
	}

	// ---- 5. globals ----------------------------------------------------------------------------------------------------

	static final Pattern GLOBAL = Pattern.compile("REL::Relocation<\\s*([^;{}]+?)\\s*>\\s*[A-Za-z_0-9]+\\s*\\{\\s*(?:ID::([A-Za-z_][A-Za-z_0-9:]*)|REL::ID\\s*[\\(\\{]\\s*(\\d+)\\s*[\\)\\}])\\s*\\}");

	static final Map<String, DataType> PRIMITIVES = Map.ofEntries(
		Map.entry("bool", BooleanDataType.dataType), Map.entry("float", FloatDataType.dataType),
		Map.entry("double", DoubleDataType.dataType), Map.entry("std::int8_t", SignedByteDataType.dataType),
		Map.entry("std::uint8_t", ByteDataType.dataType), Map.entry("std::int16_t", ShortDataType.dataType),
		Map.entry("std::uint16_t", UnsignedShortDataType.dataType), Map.entry("std::int32_t", IntegerDataType.dataType),
		Map.entry("std::uint32_t", UnsignedIntegerDataType.dataType), Map.entry("std::int64_t", LongLongDataType.dataType),
		Map.entry("std::uint64_t", UnsignedLongLongDataType.dataType));

	void globals(Path a_include) throws Exception {
		Map<String, Long> table = idTable(a_include.resolve("RE/IDs.h"));
		Set<Long> seen = new HashSet<>();
		try (Stream<Path> s = Files.walk(a_include.resolve("RE"))) {
			for (Path p : s.filter(x -> x.toString().endsWith(".h")).sorted().collect(Collectors.toList())) {
				for (String line : Files.readAllLines(p, StandardCharsets.UTF_8)) {
					Matcher m = GLOBAL.matcher(line);
					if (!m.find()) {
						continue;
					}
					String t = m.group(1).replaceAll("\\bconst\\b", "").trim();
					if (!t.endsWith("*") || t.contains("func_t") || t.contains("(")) {
						continue;
					}
					Long id = m.group(2) != null ? table.get(m.group(2)) : Long.valueOf(m.group(3));
					Long rva = id == null ? null : idToRva.get(id);
					if (rva == null || !seen.add(rva)) {
						continue;
					}
					DataType dt = typeOf(t.substring(0, t.length() - 1).trim());
					if (dt != null && place(base.add(rva), dt)) {
						typedGlobals++;
					}
				}
			}
		}
	}

	// The type a header names: T* of a trusted class, a trusted class, a template the PDB has, or a primitive.
	DataType typeOf(String a_t) {
		String t = a_t.trim();
		if (t.endsWith("*")) {
			DataType inner = typeOf(t.substring(0, t.length() - 1));
			return inner == null ? null : dtm.getPointer(inner);
		}
		DataType prim = PRIMITIVES.get(t);
		if (prim != null) {
			return prim;
		}
		if (t.contains("<")) {
			return structs.get(norm(t));  // a template instantiation the PDB has, as the compiler laid it out
		}
		return resolve(t, trusted);
	}

	boolean place(Address a_at, DataType a_dt) {
		MemoryBlock b = currentProgram.getMemory().getBlock(a_at);
		if (b == null || b.isExecute()) {
			return false;
		}
		Address end = a_at.add(Math.max(1, a_dt.getLength()) - 1);
		if (currentProgram.getListing().getInstructions(new AddressSet(a_at, end), true).hasNext()) {
			return false;
		}
		try {
			clearListing(a_at, end);
			createData(a_at, a_dt);
			return true;
		} catch (Exception e) {
			printerr("ApplyTypes: global at +" + Long.toHexString(a_at.subtract(base)) + ": " + e.getMessage());
			return false;
		}
	}

	void readAddressLibrary(Path a_bin) throws IOException {
		ByteBuffer b = ByteBuffer.wrap(Files.readAllBytes(a_bin)).order(ByteOrder.LITTLE_ENDIAN);
		long count = b.getLong();
		for (long i = 0; i < count && b.remaining() >= 16; ++i) {
			long id = b.getLong();
			idToRva.put(id, b.getLong());
		}
	}
}
