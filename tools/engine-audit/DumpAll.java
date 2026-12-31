// DumpAll: the whole analyzed game as text on disk, for searching in seconds instead of asking Ghidra each time
// (tools/engine-audit/README.md). Arguments: the Address Library file, the output folder. Writes:
//   decomp/<RVA>>16>.c    every function decompiled, every thread at once, by 64 KB of address ("// +RVA (ID n) name")
//   functions.tsv         RVA, Address Library ID, name, size in bytes, the plugin's comment if any
//   refs.tsv              every reference: from RVA, its function, to RVA, its name, the kind (call, jump, read, write, data)
//   strings.tsv           every string: RVA, text, and each function that uses it
//   vtables.tsv           every vtable the RTTI names: class, slot, function RVA, its name
// All of it is the game's code: kept on this PC, never in the repository.
//@category F4MP

import ghidra.app.decompiler.*;
import ghidra.app.decompiler.parallel.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.*;
import ghidra.util.task.TaskMonitor;
import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class DumpAll extends GhidraScript {
	Map<Long, Long> rvaToId = new HashMap<>();
	Address base;
	Path out;

	static final int BATCH = 4000;

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		readAddressLibrary(Paths.get(args[0]));
		out = Paths.get(args[1]);
		Files.createDirectories(out.resolve("decomp"));
		base = currentProgram.getImageBase();
		long t0 = System.currentTimeMillis();

		functions();
		println("DumpAll: functions.tsv done");
		refs();
		println("DumpAll: refs.tsv done");
		strings();
		println("DumpAll: strings.tsv done");
		vtables();
		println("DumpAll: vtables.tsv done");
		decompileAll();
		println("DumpAll: done in " + (System.currentTimeMillis() - t0) / 1000 + " s");
	}

	void functions() throws IOException {
		try (BufferedWriter w = writer("functions.tsv")) {
			w.write("rva\tid\tname\tsize\tplugin\n");
			for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
				if (!f.getEntryPoint().isMemoryAddress() || f.isThunk() && f.getBody().getNumAddresses() == 0) {
					continue;
				}
				long r = rva(f.getEntryPoint());
				String plate = currentProgram.getListing().getComment(CodeUnit.PLATE_COMMENT, f.getEntryPoint());
				w.write(hex(r) + "\t" + id(r) + "\t" + f.getName(true) + "\t" + f.getBody().getNumAddresses() + "\t"
					+ (plate == null ? "" : plate.replace('\n', ' ').replace('\t', ' ')) + "\n");
			}
		}
	}

	void refs() throws IOException {
		FunctionManager fm = currentProgram.getFunctionManager();
		try (BufferedWriter w = writer("refs.tsv")) {
			w.write("from\tin\tto\tname\tkind\n");
			ReferenceIterator it = currentProgram.getReferenceManager().getReferenceIterator(currentProgram.getMinAddress());
			while (it.hasNext()) {
				Reference r = it.next();
				Address from = r.getFromAddress();
				Address to = r.getToAddress();
				if (!from.isMemoryAddress() || !to.isMemoryAddress() || r.getReferenceType().isFlow() && !r.getReferenceType().isCall() && !r.getReferenceType().isJump()) {
					continue;
				}
				RefType t = r.getReferenceType();
				if (t.isFallthrough()) {
					continue;
				}
				Function in = fm.getFunctionContaining(from);
				Symbol s = currentProgram.getSymbolTable().getPrimarySymbol(to);
				String kind = t.isCall() ? "call" : t.isJump() ? "jump" : t.isWrite() ? "write" : t.isRead() ? "read" : "data";
				w.write(hex(rva(from)) + "\t" + (in == null ? "" : in.getName(true)) + "\t" + hex(rva(to)) + "\t" + (s == null ? "" : s.getName(true)) + "\t" + kind + "\n");
			}
		}
	}

	void strings() throws IOException {
		FunctionManager fm = currentProgram.getFunctionManager();
		ReferenceManager rm = currentProgram.getReferenceManager();
		try (BufferedWriter w = writer("strings.tsv")) {
			w.write("rva\ttext\tused in\n");
			DataIterator it = currentProgram.getListing().getDefinedData(true);
			while (it.hasNext()) {
				Data d = it.next();
				StringDataInstance s = StringDataInstance.getStringDataInstance(d);
				if (s == StringDataInstance.NULL_INSTANCE) {
					continue;
				}
				String v = s.getStringValue();
				if (v == null || v.isEmpty()) {
					continue;
				}
				TreeSet<String> users = new TreeSet<>();
				for (Reference r : rm.getReferencesTo(d.getAddress())) {
					Function f = fm.getFunctionContaining(r.getFromAddress());
					users.add(f == null ? "+" + hex(rva(r.getFromAddress())) : f.getName(true) + "@+" + hex(rva(f.getEntryPoint())));
				}
				w.write(hex(rva(d.getAddress())) + "\t" + v.replace('\n', ' ').replace('\t', ' ').replace('\r', ' ') + "\t" + String.join(" ", users) + "\n");
			}
		}
	}

	// Ghidra's RTTI analysis names each vtable "vftable" in its class's namespace; its slots run until one isn't code.
	void vtables() throws Exception {
		SymbolTable st = currentProgram.getSymbolTable();
		try (BufferedWriter w = writer("vtables.tsv")) {
			w.write("class\tvtable\tslot\tfunction\tname\n");
			SymbolIterator it = st.getSymbols("vftable");
			while (it.hasNext()) {
				Symbol v = it.next();
				String cls = v.getParentNamespace().getName(true);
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
						break;  // the next class's vtable starts here
					}
					Function f = getFunctionAt(base.add(r));
					w.write(cls + "\t" + hex(rva(at)) + "\t" + slot + "\t" + hex(r) + "\t" + (f == null ? "" : f.getName(true)) + "\n");
				}
			}
		}
	}

	void decompileAll() throws Exception {
		List<Function> all = new ArrayList<>();
		for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
			if (f.getEntryPoint().isMemoryAddress() && !f.isThunk()) {
				all.add(f);
			}
		}
		println("DumpAll: decompiling " + all.size() + " functions");
		Map<Long, StringBuilder> chunks = new TreeMap<>();
		DecompilerCallback<String[]> cb = new DecompilerCallback<>(currentProgram, new DecompileConfigurer() {
			@Override
			public void configure(DecompInterface d) {
				d.toggleCCode(true);
				d.toggleSyntaxTree(false);
				d.setSimplificationStyle("decompile");
			}
		}) {
			@Override
			public String[] process(DecompileResults r, TaskMonitor m) {
				Function f = r.getFunction();
				long at = rva(f.getEntryPoint());
				String head = "// +" + hex(at) + (id(at).isEmpty() ? "" : " (ID " + id(at) + ")") + " " + f.getName(true) + "\n";
				String body = r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// (the decompiler failed: " + r.getErrorMessage() + ")\n";
				return new String[] { Long.toString(at), head + body + "\n" };
			}
		};
		cb.setTimeout(60);
		int done = 0;
		try {
			for (int i = 0; i < all.size(); i += BATCH) {
				List<Function> batch = all.subList(i, Math.min(all.size(), i + BATCH));
				List<String[]> results = ParallelDecompiler.decompileFunctions(cb, batch, monitor);
				results.sort(Comparator.comparingLong(x -> Long.parseLong(x[0])));
				Set<Long> touched = new TreeSet<>();
				for (String[] res : results) {
					long at = Long.parseLong(res[0]);
					chunks.computeIfAbsent(at >> 16, k -> new StringBuilder()).append(res[1]);
					touched.add(at >> 16);
				}
				// A chunk is written once no later function can fall in it (functions come in address order).
				long next = i + BATCH < all.size() ? rva(all.get(i + BATCH).getEntryPoint()) >> 16 : Long.MAX_VALUE;
				for (Iterator<Map.Entry<Long, StringBuilder>> it = chunks.entrySet().iterator(); it.hasNext();) {
					Map.Entry<Long, StringBuilder> e = it.next();
					if (e.getKey() < next) {
						Files.writeString(out.resolve("decomp").resolve(String.format("%04X.c", e.getKey())), e.getValue().toString(), StandardCharsets.UTF_8);
						it.remove();
					}
				}
				done += batch.size();
				println("DumpAll: " + done + " of " + all.size());
			}
		} finally {
			cb.dispose();
		}
	}

	BufferedWriter writer(String a_name) throws IOException {
		return Files.newBufferedWriter(out.resolve(a_name), StandardCharsets.UTF_8);
	}

	long rva(Address a) {
		return a.subtract(base);
	}

	String id(long a_rva) {
		Long i = rvaToId.get(a_rva);
		return i == null ? "" : i.toString();
	}

	static String hex(long v) {
		return Long.toHexString(v).toUpperCase();
	}

	void readAddressLibrary(Path a_bin) throws IOException {
		ByteBuffer b = ByteBuffer.wrap(Files.readAllBytes(a_bin)).order(ByteOrder.LITTLE_ENDIAN);
		long count = b.getLong();
		for (long i = 0; i < count && b.remaining() >= 16; ++i) {
			long id = b.getLong();
			rvaToId.putIfAbsent(b.getLong(), id);
		}
	}
}
