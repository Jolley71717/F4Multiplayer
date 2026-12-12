// Ask: answers one question about the game's code from the analyzed Ghidra project (tools/engine-audit/README.md).
// Arguments: the Address Library file, the output file, then the question:
//   who <target>        every reference to it (calls, jumps, data), with the function each is in
//   calls <target>      what the function at or around it calls, in order
//   text <words>        every string holding the words, and the functions that use each
//   dec <target>        the function at or around it, decompiled
//   fn <target>         the function at or around it: name, start, size, unwind entry, callers
// A target is +RVA (hex), ID:<Address Library ID>, 0x<absolute address>, or a symbol's name (exact, or one ending so).
// What it writes is the game's code, for reading: never copy it into the repository.
//@category F4MP

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.IOException;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

public class Ask extends GhidraScript {
	Map<Long, Long> idToRva = new HashMap<>();
	Map<Long, Long> rvaToId = new HashMap<>();
	StringBuilder out = new StringBuilder();

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		readAddressLibrary(Paths.get(args[0]));
		Path file = Paths.get(args[1]);
		String verb = args[2];
		String rest = String.join(" ", Arrays.copyOfRange(args, 3, args.length));
		switch (verb) {
			case "who" -> who(target(rest));
			case "calls" -> calls(target(rest));
			case "text" -> text(rest);
			case "dec" -> dec(target(rest));
			case "fn" -> fn(target(rest));
			default -> out.append("Ask: who, calls, text, dec or fn, not '").append(verb).append("'\n");
		}
		Files.writeString(file, out.toString(), StandardCharsets.UTF_8);
	}

	Address target(String a_what) {
		String w = a_what.trim();
		Address base = currentProgram.getImageBase();
		if (w.startsWith("+")) {
			return base.add(Long.parseLong(w.substring(1), 16));
		}
		if (w.startsWith("ID:")) {
			Long r = idToRva.get(Long.parseLong(w.substring(3)));
			if (r == null) {
				throw new IllegalArgumentException("ID " + w.substring(3) + " is not in the Address Library");
			}
			return base.add(r);
		}
		if (w.startsWith("0x")) {
			return toAddr(Long.parseUnsignedLong(w.substring(2), 16));
		}
		SymbolIterator it = currentProgram.getSymbolTable().getAllSymbols(true);
		Address found = null;
		int endings = 0;
		while (it.hasNext()) {
			Symbol s = it.next();
			if (s.getName().equals(w)) {
				return s.getAddress();
			}
			if (s.getName().endsWith(w)) {
				if (found == null) {
					found = s.getAddress();
				}
				++endings;
			}
		}
		if (found == null) {
			throw new IllegalArgumentException("no symbol named " + w);
		}
		if (endings > 1) {
			out.append("(no symbol named ").append(w).append(" exactly: the first of ").append(endings).append(" ending so)\n");
		}
		return found;
	}

	void who(Address a_at) {
		out.append("References to ").append(describe(a_at)).append(":\n");
		int n = 0;
		for (Reference r : currentProgram.getReferenceManager().getReferencesTo(a_at)) {
			Function f = getFunctionContaining(r.getFromAddress());
			out.append("  ").append(describe(r.getFromAddress())).append("  ").append(r.getReferenceType()).append("  in ")
				.append(f == null ? "(no function)" : describe(f.getEntryPoint())).append('\n');
			++n;
		}
		out.append(n).append(" reference(s)\n");
	}

	void calls(Address a_at) {
		Function f = function(a_at);
		out.append("Calls made by ").append(describe(f.getEntryPoint())).append(":\n");
		InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
		while (it.hasNext()) {
			Instruction ins = it.next();
			if (ins.getFlowType().isCall()) {
				Address[] flows = ins.getFlows();
				out.append("  +").append(rva(ins.getAddress())).append("  ")
					.append(flows.length == 0 ? "(through a pointer: " + ins + ")" : describe(flows[0])).append('\n');
			}
		}
	}

	void text(String a_words) {
		String want = a_words.toLowerCase();
		DataIterator it = currentProgram.getListing().getDefinedData(true);
		int n = 0;
		while (it.hasNext() && n < 200) {
			Data d = it.next();
			StringDataInstance s = StringDataInstance.getStringDataInstance(d);
			if (s == StringDataInstance.NULL_INSTANCE) {
				continue;
			}
			String v = s.getStringValue();
			if (v == null || !v.toLowerCase().contains(want)) {
				continue;
			}
			++n;
			out.append('"').append(v).append("\" at ").append(describe(d.getAddress())).append('\n');
			for (Reference r : currentProgram.getReferenceManager().getReferencesTo(d.getAddress())) {
				Function f = getFunctionContaining(r.getFromAddress());
				out.append("    used at ").append(describe(r.getFromAddress())).append(" in ")
					.append(f == null ? "(no function)" : describe(f.getEntryPoint())).append('\n');
			}
		}
		out.append(n).append(" string(s)").append(n == 200 ? " (the first 200)" : "").append('\n');
	}

	void dec(Address a_at) {
		Function f = function(a_at);
		DecompInterface dec = new DecompInterface();
		dec.openProgram(currentProgram);
		DecompileResults d = dec.decompileFunction(f, 120, monitor);
		out.append("// ").append(describe(f.getEntryPoint())).append('\n');
		String plate = currentProgram.getListing().getComment(CodeUnit.PLATE_COMMENT, f.getEntryPoint());
		if (plate != null) {
			out.append("// ").append(plate.replace("\n", "\n// ")).append('\n');
		}
		out.append(d != null && d.decompileCompleted() ? d.getDecompiledFunction().getC() : "(the decompiler failed: " + (d == null ? "" : d.getErrorMessage()) + ")\n");
	}

	void fn(Address a_at) {
		Function f = function(a_at);
		out.append(describe(f.getEntryPoint())).append('\n');
		// Parameters as the decompiler reads them (the default analysis leaves most signatures empty).
		DecompInterface dec = new DecompInterface();
		dec.openProgram(currentProgram);
		DecompileResults d = dec.decompileFunction(f, 120, monitor);
		String params = d != null && d.decompileCompleted() ? String.valueOf(d.getHighFunction().getFunctionPrototype().getNumParams()) : "?";
		out.append("  size ").append(f.getBody().getNumAddresses()).append(" bytes, params ").append(params).append(" (the decompiler's)\n");
		int n = 0;
		for (Reference r : currentProgram.getReferenceManager().getReferencesTo(f.getEntryPoint())) {
			if (r.getReferenceType().isCall()) {
				++n;
			}
		}
		out.append("  called from ").append(n).append(" place(s)\n");
		String plate = currentProgram.getListing().getComment(CodeUnit.PLATE_COMMENT, f.getEntryPoint());
		if (plate != null) {
			out.append("  ").append(plate.replace("\n", "\n  ")).append('\n');
		}
	}

	Function function(Address a_at) {
		Function f = getFunctionContaining(a_at);
		if (f == null) {
			throw new IllegalArgumentException("no function at or around " + describe(a_at));
		}
		return f;
	}

	String describe(Address a_at) {
		if (!a_at.isMemoryAddress()) {  // a call into a DLL's import
			Symbol ext = currentProgram.getSymbolTable().getPrimarySymbol(a_at);
			return "(import) " + (ext == null ? a_at.toString() : ext.getName(true));
		}
		long r = a_at.subtract(currentProgram.getImageBase());
		StringBuilder b = new StringBuilder("+").append(Long.toHexString(r).toUpperCase());
		Long id = rvaToId.get(r);
		if (id != null) {
			b.append(" (ID ").append(id).append(')');
		}
		Symbol s = currentProgram.getSymbolTable().getPrimarySymbol(a_at);
		if (s != null) {
			b.append(' ').append(s.getName(true));
		} else {
			Function f = getFunctionContaining(a_at);
			if (f != null) {
				b.append(' ').append(f.getName(true)).append("+0x").append(Long.toHexString(a_at.subtract(f.getEntryPoint())));
			}
		}
		return b.toString();
	}

	String rva(Address a_at) {
		return Long.toHexString(a_at.subtract(currentProgram.getImageBase())).toUpperCase();
	}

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
}
