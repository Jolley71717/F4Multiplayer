// NameGame: puts names on a Ghidra project of Fallout4.exe, from what the plugin and CommonLibF4 already know of each
// Address Library ID (tools/engine-audit/README.md). Arguments: the repository (or worktree), the Address Library file,
// and optionally CommonLibF4's include folder (a worktree whose submodule isn't checked out).
//
//   - CommonLibF4's ID tables: RE/IDs.h ("namespace Actor { ID AddPerk{ n } }" -> Actor::AddPerk), RE/IDs_VTABLE.h
//     (vtable_<Class>), and every "decltype(&Class::Func)" followed by a REL::ID(n) in its headers;
//   - the plugin's own named constants in src/ and common/ (F4MP::<NAME>), with the comment beside each as the
//     function's comment, so the game's code shows what the plugin believes it does.
//
// A function gets the name as its own when it has none yet (FUN_...); otherwise the name goes on as a label. Run it on
// the analyzed project, not read-only, so the names are kept.
//@category F4MP

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.IOException;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;
import java.util.regex.*;
import java.util.stream.*;

public class NameGame extends GhidraScript {
	Map<Long, Long> idToRva = new HashMap<>();
	int functionsNamed, labels, comments, missing;

	static final Pattern NAMESPACE = Pattern.compile("^\\s*namespace\\s+([A-Za-z_][A-Za-z_0-9:]*)");
	static final Pattern TABLE_ID = Pattern.compile("REL::ID\\s+([A-Za-z_][A-Za-z_0-9]*)\\s*\\{\\s*(\\d+)\\s*\\}");
	static final Pattern DECLTYPE = Pattern.compile("decltype\\(&([A-Za-z_][A-Za-z_0-9:]*)\\)");
	static final Pattern INLINE_ID = Pattern.compile("REL::ID\\s*[\\(\\{]\\s*(\\d+)\\s*[\\)\\}]");
	static final Pattern OURS = Pattern.compile("REL::ID\\s+([A-Za-z_][A-Za-z_0-9]*)\\s*\\{\\s*(\\d+)\\s*\\}");

	@Override
	public void run() throws Exception {
		String[] args = getScriptArgs();
		Path repo = Paths.get(args[0]);
		readAddressLibrary(Paths.get(args[1]));
		// CommonLibF4's include folder: a third argument, or the repository's own submodule.
		Path include = args.length > 2 ? Paths.get(args[2]) : repo.resolve("lib/commonlibf4/include");
		Path re = include.resolve("RE");

		// CommonLibF4's function table: the namespaces under RE::ID give the class.
		for (var e : table(re.resolve("IDs.h")).entrySet()) {
			name(e.getKey(), e.getValue(), null);
		}
		// Its vtables.
		for (var e : table(re.resolve("IDs_VTABLE.h")).entrySet()) {
			name(e.getKey(), "vtable_" + e.getValue().replace("::", "_"), null);
		}
		// decltype(&Class::Func) and the REL::ID(n) within the next three lines.
		try (Stream<Path> s = Files.walk(include)) {
			for (Path p : s.filter(x -> x.toString().endsWith(".h")).collect(Collectors.toList())) {
				List<String> lines = Files.readAllLines(p, StandardCharsets.UTF_8);
				for (int i = 0; i < lines.size(); ++i) {
					Matcher d = DECLTYPE.matcher(lines.get(i));
					if (!d.find()) {
						continue;
					}
					for (int j = i; j < Math.min(lines.size(), i + 4); ++j) {
						Matcher m = INLINE_ID.matcher(lines.get(j));
						if (m.find()) {
							name(Long.parseLong(m.group(1)), d.group(1), null);
							break;
						}
					}
				}
			}
		}
		// The plugin's own, with what it says of each.
		try (Stream<Path> s = Stream.concat(Files.walk(repo.resolve("src")), Files.walk(repo.resolve("common")))) {
			for (Path p : s.filter(x -> x.toString().endsWith(".cpp") || x.toString().endsWith(".h")).sorted().collect(Collectors.toList())) {
				String rel = repo.relativize(p).toString().replace('\\', '/');
				List<String> lines = Files.readAllLines(p, StandardCharsets.UTF_8);
				for (int i = 0; i < lines.size(); ++i) {
					String line = lines.get(i);
					int c = line.indexOf("//");
					String code = c < 0 ? line : line.substring(0, c);
					Matcher m = OURS.matcher(code);
					while (m.find()) {
						String note = "F4MP " + rel + ":" + (i + 1) + " " + m.group(1) + (c < 0 ? "" : ": " + line.substring(c + 2).trim());
						name(Long.parseLong(m.group(2)), "F4MP::" + m.group(1), note);
					}
				}
			}
		}
		println(String.format("NameGame: %d functions named, %d labels, %d comments, %d IDs not in the library", functionsNamed, labels, comments, missing));
	}

	// RE::ID-style table: "namespace X {" opens a class, "REL::ID Name{ n }" in it is X::Name (namespace RE, ID and VTABLE
	// themselves are not part of the name).
	Map<Long, String> table(Path a_file) throws IOException {
		Map<Long, String> out = new LinkedHashMap<>();
		Deque<String> stack = new ArrayDeque<>();
		Deque<Integer> depthAt = new ArrayDeque<>();
		int depth = 0;
		String pending = null;
		for (String line : Files.readAllLines(a_file, StandardCharsets.UTF_8)) {
			Matcher n = NAMESPACE.matcher(line);
			if (n.find()) {
				pending = n.group(1);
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
			Matcher m = TABLE_ID.matcher(line);
			while (m.find()) {
				List<String> parts = new ArrayList<>(stack);
				Collections.reverse(parts);
				parts.removeIf(x -> x.equals("RE") || x.equals("ID") || x.equals("VTABLE") || x.equals("RE::ID"));
				parts.add(m.group(1));
				out.put(Long.parseLong(m.group(2)), String.join("::", parts));
			}
		}
		return out;
	}

	void name(long a_id, String a_name, String a_note) throws Exception {
		Long rva = idToRva.get(a_id);
		if (rva == null) {
			++missing;
			return;
		}
		Address at = currentProgram.getImageBase().add(rva);
		String clean = a_name.replaceAll("[^A-Za-z0-9_:]", "_");
		Function f = getFunctionAt(at);
		SymbolTable symbols = currentProgram.getSymbolTable();
		boolean has = Arrays.stream(symbols.getSymbols(at)).anyMatch(s -> s.getName(true).equals(clean) || s.getName().equals(clean));
		String flat = clean.replace("::", "_");
		if (!has && Arrays.stream(symbols.getSymbols(at)).noneMatch(s -> s.getName().equals(flat))) {
			if (f != null && f.getName().startsWith("FUN_")) {
				f.setName(flat, SourceType.IMPORTED);
				++functionsNamed;
			} else {
				symbols.createLabel(at, flat, SourceType.IMPORTED);
				++labels;
			}
		}
		if (a_note != null) {
			String had = currentProgram.getListing().getComment(CodeUnit.PLATE_COMMENT, at);
			if (had == null || !had.contains(a_note)) {
				currentProgram.getListing().setComment(at, CodeUnit.PLATE_COMMENT, had == null ? a_note : had + "\n" + a_note);
				++comments;
			}
		}
	}

	void readAddressLibrary(Path a_bin) throws IOException {
		ByteBuffer b = ByteBuffer.wrap(Files.readAllBytes(a_bin)).order(ByteOrder.LITTLE_ENDIAN);
		long count = b.getLong();
		for (long i = 0; i < count && b.remaining() >= 16; ++i) {
			idToRva.put(b.getLong(), b.getLong());
		}
	}
}
