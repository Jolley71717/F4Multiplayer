#include "QuestClassifier.h"

#include "PlayerCalls.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <span>
#include <unordered_map>

// The port follows tools/questscan.cs line for line where it decides anything (MoveScan.Walk, Flow, Sure, Direct;
// SafeScan.HostileCalls, HostileFaction, StageHostileAll; RuleScan.Waits; FactScan.HostileRows): a change there is
// made here too, and the parity test (tests/QuestClassifierTests.cpp) fails until it is.
namespace QuestClassifier
{
	namespace
	{
		using QuestFacts::Instr;
		using QuestFacts::ByName;
		using QuestFacts::Function;
		using QuestFacts::Quest;
		using QuestFacts::Scene;
		using QuestFacts::World;

		bool Is(std::string_view a, std::string_view b) { return QuestFacts::Same(a, b); }

		char Lower(char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c - 'A' + 'a') : a_c; }

		bool StartsWith(std::string_view a, std::string_view a_prefix) { return a.size() >= a_prefix.size() && Is(a.substr(0, a_prefix.size()), a_prefix); }
		bool EndsWith(std::string_view a, std::string_view a_suffix) { return a.size() >= a_suffix.size() && Is(a.substr(a.size() - a_suffix.size()), a_suffix); }

		bool Contains(std::string_view a, std::string_view a_needle)
		{
			if (a_needle.size() > a.size()) {
				return false;
			}
			for (std::size_t at = 0; at + a_needle.size() <= a.size(); ++at) {
				if (Is(a.substr(at, a_needle.size()), a_needle)) {
					return true;
				}
			}
			return false;
		}

		// questscan's Bare: the variable's name without its :: and _var (::MQ203_var is MQ203)
		std::string Bare(std::string_view a_var)
		{
			std::string n;
			n.reserve(a_var.size());
			for (std::size_t at = 0; at < a_var.size(); ++at) {
				if (a_var.substr(at, 2) == "::") {
					++at;
					continue;
				}
				n.push_back(a_var[at]);
			}
			if (EndsWith(n, "_var")) {
				n.resize(n.size() - 4);
			}
			return n;
		}

		bool Own(std::string_view a_var) { return Is(a_var, "self") || Is(a_var, "kmyQuest") || Is(a_var, "__temp"); }

		// questscan's HasWord: a_name has a_word, or its plural, as a whole word, case ignored. Its words are split as an
		// editor ID or a variable is written: at what is not a letter, before a capital after a small letter, and before
		// the last capital of a run of them a small letter follows (BunkerDoor, Door01, Alias_DOORS_Front, MQ101DoorRef,
		// but not Indoor, Outdoor or Doorway).
		bool HasWord(std::string_view a_name, std::string_view a_word)
		{
			const auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
			const auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
			const auto match = [&](std::string_view w) {
				return Is(w, a_word) || (w.size() == a_word.size() + 1 && Lower(w.back()) == 's' && Is(w.substr(0, a_word.size()), a_word));
			};
			std::size_t start = 0;
			for (std::size_t k = 0; k <= a_name.size(); ++k) {
				const bool end = k == a_name.size() || !(upper(a_name[k]) || lower(a_name[k]));
				const bool split = !end && k > start &&
				                   ((lower(a_name[k - 1]) && upper(a_name[k])) ||
									   (upper(a_name[k - 1]) && upper(a_name[k]) && k + 1 < a_name.size() && lower(a_name[k + 1])));
				if (end || split) {
					if (match(a_name.substr(start, k - start))) {
						return true;
					}
					start = end ? k + 1 : k;
				}
			}
			return false;
		}

		// questscan's Written: the variable an instruction writes, or none. In the facts an instruction the walk doesn't
		// read keeps only its first argument, which is where most of them write, and the array searches their second, the
		// index they write. Of the rest, propset's, array_setelement's and the array changes' first is a property's name or
		// the array (clearing a mark on them is harmless).
		const std::string* Written(const Instr& a_instr)
		{
			const auto& a = a_instr.args;
			switch (a_instr.op) {
			case Pex::kJmp:
			case Pex::kJmpT:
			case Pex::kJmpF:
			case Pex::kReturn:
				return nullptr;
			case Pex::kCallMethod:
			case Pex::kCallStatic:
			case Pex::kPropGet:
				return a.size() > 2 ? &a[2] : nullptr;
			case Pex::kCallParent:
				return a.size() > 1 ? &a[1] : nullptr;
			case Pex::kArrayFind:
			case Pex::kArrayRFind:
			case Pex::kArrayFindStruct:
			case Pex::kArrayRFindStruct:
				return a.size() > 1 ? &a[1] : nullptr;
			default:
				return a.empty() ? nullptr : &a[0];
			}
		}

		// .NET's string.Split on one separator, empty parts kept
		std::vector<std::string> Split(std::string_view a_text, std::string_view a_separator)
		{
			std::vector<std::string> parts;
			for (std::size_t at = 0;;) {
				const auto end = a_text.find(a_separator, at);
				if (end == std::string_view::npos) {
					parts.emplace_back(a_text.substr(at));
					return parts;
				}
				parts.emplace_back(a_text.substr(at, end - at));
				at = end + a_separator.size();
			}
		}

		// int.TryParse: an optional sign and digits, in range
		std::optional<int> Int(std::string_view a_text)
		{
			if (!a_text.empty() && a_text.front() == '+') {
				a_text.remove_prefix(1);
				if (!a_text.empty() && a_text.front() == '-') {
					return std::nullopt;
				}
			}
			int value = 0;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
			if (a_text.empty() || error != std::errc{} || end != a_text.data() + a_text.size()) {
				return std::nullopt;
			}
			return value;
		}

		// double.TryParse (the invariant digits, thousands allowed): what a literal argument is
		std::optional<double> Number(std::string_view a_text)
		{
			if (a_text == "NaN") {
				return std::nan("");
			}
			if (a_text == "Infinity" || a_text == "+Infinity") {
				return HUGE_VAL;
			}
			if (a_text == "-Infinity") {
				return -HUGE_VAL;
			}
			std::string clean;
			std::size_t at = 0;
			if (at < a_text.size() && (a_text[at] == '+' || a_text[at] == '-')) {
				if (a_text[at] == '-') {
					clean.push_back('-');
				}
				++at;
			}
			bool digits = false;
			for (; at < a_text.size() && ((a_text[at] >= '0' && a_text[at] <= '9') || (a_text[at] == ',' && digits)); ++at) {
				if (a_text[at] != ',') {
					clean.push_back(a_text[at]);
					digits = true;
				}
			}
			if (at < a_text.size() && a_text[at] == '.') {
				clean.push_back('.');
				for (++at; at < a_text.size() && a_text[at] >= '0' && a_text[at] <= '9'; ++at) {
					clean.push_back(a_text[at]);
					digits = true;
				}
			}
			if (!digits) {
				return std::nullopt;
			}
			if (at < a_text.size() && (a_text[at] == 'e' || a_text[at] == 'E')) {
				clean.push_back('e');
				++at;
				if (at < a_text.size() && (a_text[at] == '+' || a_text[at] == '-')) {
					clean.push_back(a_text[at++]);
				}
				const auto start = at;
				for (; at < a_text.size() && a_text[at] >= '0' && a_text[at] <= '9'; ++at) {
					clean.push_back(a_text[at]);
				}
				if (at == start) {
					return std::nullopt;
				}
			}
			if (at != a_text.size()) {
				return std::nullopt;
			}
			double value = 0;
			std::from_chars(clean.data(), clean.data() + clean.size(), value);
			return value;
		}

		// questscan's Literal: a value written in the code, not a variable
		bool Literal(std::string_view a)
		{
			return a == "True" || a == "False" || a == "None" || a.starts_with('"') || Int(a) || Number(a);
		}

		using Args = std::vector<std::optional<std::string>>;

		std::string ArgsKey(const Args& a_args)
		{
			std::string key;
			for (std::size_t k = 0; k < a_args.size(); ++k) {
				if (k) {
					key += ',';
				}
				key += a_args[k] ? *a_args[k] : std::string{ "?" };
			}
			return key;
		}

		std::string FunctionKey(const Function& f, const Args& a_args) { return f.script + "." + f.state + "." + f.name + "(" + ArgsKey(a_args) + ")"; }

		using Next = std::vector<std::optional<std::vector<int>>>;

		// Where a jump at a_pc by a_off goes: -1 when that is outside the function (an end, as falling off its last instruction
		// is), added in 64 bits so that no offset in a file can overflow it
		int Target(int a_pc, int a_off, int a_count)
		{
			const auto to = static_cast<std::int64_t>(a_pc) + a_off;
			return to < 0 || to >= a_count ? -1 : static_cast<int>(to);
		}

		constexpr std::size_t kKnown = 64;  // values followed at once: past them a variable is as one not known

		// MoveScan.Flow: where each instruction a call can run goes on to (none: a return), by its index; none for one it
		// can't run. A branch goes one way only on a value every run that comes to it has given a parameter or a local: the
		// literal it was called with, or one written on the way. What the script itself holds (its variables and properties)
		// another function, another script or an earlier run may have written, so it is never known.
		Next Flow(const Function& f, const Args& a_args)
		{
			using Known = ByName<std::string>;
			const int                         n = static_cast<int>(f.code.size());
			Next                              next(f.code.size());
			std::vector<std::optional<Known>> at(f.code.size());  // what is known as each instruction begins, however it was reached
			std::vector<int>                  todo;
			const auto enter = [&](int a_pc, const Known& a_known) {
				if (a_pc < 0 || a_pc >= n) {
					return;
				}
				if (!at[a_pc]) {
					at[a_pc] = a_known;
					todo.push_back(a_pc);
				} else if (std::erase_if(*at[a_pc], [&](const auto& k) {
							   const auto it = a_known.find(k.first);
							   return it == a_known.end() || it->second != k.second;
						   })) {
					todo.push_back(a_pc);
				}
			};
			Known first;
			for (std::size_t k = 0; k < a_args.size() && k < f.params.size() && first.size() < kKnown; ++k) {
				if (a_args[k]) {
					first[f.params[k]] = *a_args[k];
				}
			}
			enter(0, first);
			while (!todo.empty()) {
				const int pc = todo.back();
				todo.pop_back();
				auto&       to = next[pc].emplace();
				const auto& i = f.code[pc];
				if (i.op == Pex::kReturn) {
					continue;
				}
				auto       known = *at[pc];
				const auto value = [&](const std::string& v) -> std::optional<std::string> {
					if (Literal(v)) {
						return v;
					}
					const auto it = known.find(v);
					return it == known.end() ? std::nullopt : std::optional<std::string>{ it->second };
				};
				if (i.op == Pex::kJmp && !i.args.empty()) {
					if (const auto off = Int(i.args[0])) {
						to.push_back(Target(pc, *off, n));
						enter(to.back(), known);
						continue;
					}
				}
				if ((i.op == Pex::kJmpT || i.op == Pex::kJmpF) && i.args.size() > 1) {
					if (const auto off = Int(i.args[1])) {
						const auto c = value(i.args[0]);
						bool       jumps = i.op == Pex::kJmpT ? c == "True" : c == "False";
						bool       falls = i.op == Pex::kJmpT ? c == "False" : c == "True";
						if (!c || (*c != "True" && *c != "False")) {
							jumps = true;
							falls = true;
						}
						if (jumps) {
							to.push_back(Target(pc, *off, n));
							enter(to.back(), known);
						}
						if (falls) {
							to.push_back(pc + 1);
							enter(pc + 1, known);
						}
						continue;
					}
				}
				if (const auto* written = Written(i)) {
					std::optional<std::string> gives;
					if (i.op == Pex::kCmpEq && i.args.size() > 2) {
						const auto a = value(i.args[1]);
						const auto b = value(i.args[2]);
						if (a && b) {
							gives = Is(*a, *b) ? "True" : "False";
						}
					} else if (i.op == Pex::kNot && i.args.size() > 1) {
						const auto a = value(i.args[1]);
						if (a == "True" || a == "False") {
							gives = a == "True" ? "False" : "True";
						}
					} else if (i.op == Pex::kAssign && i.args.size() > 1) {
						gives = value(i.args[1]);
					}
					known.erase(*written);
					const bool local = StartsWith(*written, "::temp") || f.types.contains(*written) || std::ranges::any_of(f.params, [&](const std::string& p) { return Is(p, *written); });
					if (gives && local && known.size() < kKnown) {
						known[*written] = *gives;
					}
				}
				to.push_back(pc + 1);
				enter(pc + 1, known);
			}
			return next;
		}

		using Code = std::vector<const Instr*>;
		using Must = std::set<const Instr*>;

		// Quest.SetStage only calls SetCurrentStageID, the native, and a script may call that itself.
		bool SetsStage(std::string_view a_function) { return Is(a_function, "SetStage") || Is(a_function, "SetCurrentStageID"); }

		Code Reachable(const Function& f, const Args& a_args)
		{
			const auto next = Flow(f, a_args);
			Code       code;
			for (std::size_t k = 0; k < f.code.size(); ++k) {
				if (next[k]) {
					code.push_back(&f.code[k]);
				}
			}
			return code;
		}

		// Whether nothing a script on a door does may move the player: every call in its functions and its parents' is to one
		// of these, or to another of those. Anything else it calls, and a script that can't be read, may.
		bool Harmless(const QuestFacts::World& world, const std::string& a_script)
		{
			constexpr std::array<std::string_view, 36> KNOWN{ "Abs", "AddToFaction", "BlockActivation", "CountLinkedRefChain", "Disable", "DisableNoWait", "Enable", "EnableNoWait", "EvaluatePackage",
				"GetHeadingAngle", "GetLinkedRef", "GetNthLinkedRef", "GetOpenState", "GetPlayer", "GoToState", "Is3DLoaded", "IsDisabled", "IsLocked", "Lock", "Play", "PlayAnimation",
				"PlayAnimationAndWait", "PlayGamebryoAnimation", "RegisterForHitEvent", "RegisterForRemoteEvent", "RemoveFromFaction", "SayCustom", "SetInstanceVolume", "SetLockLevel", "SetOpen",
				"Show", "StopCombat", "Unlock", "UnregisterForAllHitEvents", "UnregisterForRemoteEvent", "Wait" };
			std::set<std::string, QuestFacts::CaseLess> own, called;
			std::string                                 name = a_script;
			for (std::size_t up = 0; up < kParents; ++up) {
				if (Is(name, "ObjectReference") || Is(name, "ReferenceAlias")) {  // the game's own
					return std::ranges::all_of(called, [&](const std::string& n) { return own.contains(n) || std::ranges::any_of(KNOWN, [&](std::string_view k) { return Is(n, k); }); });
				}
				const auto* s = world.ScriptOf(name);
				if (!s) {
					return false;
				}
				for (const auto* function : s->functions) {
					own.insert(function->name);
					for (const auto& i : function->code) {
						const std::size_t at = i.op == Pex::kCallStatic ? 1 : 0;
						if ((i.op == Pex::kCallMethod || i.op == Pex::kCallStatic || i.op == Pex::kCallParent) && i.args.size() > at) {
							called.insert(std::string{ i.args[at] });
						}
					}
				}
				name = s->parent;
			}
			return false;
		}

		// Whether a door property of f's script is known to hold only what opens where it stands: no load door, and no script
		// on it that may move the player. A script that has them activate it moves nobody.
		bool OnlyOpens(const QuestFacts::World& world, const Function& f, const std::string& a_property)
		{
			const auto it = world.doors.find(f.script + "." + a_property);
			return it != world.doors.end() && std::ranges::all_of(it->second, [&](const QuestFacts::World::Door& d) {
				return d.told && !d.teleports && std::ranges::all_of(d.scripts, [&](const std::string& s) { return Harmless(world, s); });
			});
		}

		// MoveScan.Direct: what a function's own code does to the player that moves them, or none
		// a_travels: only what takes them somewhere else, and a script's fast travel too (questscan's Direct doesn't know that
		// one, and MovesDirect is held to it)
		std::optional<std::string> PlayerDirect(const QuestFacts::World& a_world, const Function& f, const Code& a_code, bool a_travels)
		{
			std::set<std::string, QuestFacts::CaseLess> players;
			// a variable holding a door read out of a door's alias or property: that name, or none for one known only to open
			ByName<std::optional<std::string>> doors;
			const auto player = [&](const std::string& v) { return players.contains(v) || Contains(Bare(v), "PlayerRef"); };
			const auto door = [&](const std::string& v) -> std::optional<std::string> {
				if (const auto it = doors.find(v); it != doors.end()) {
					return it->second;
				}
				return HasWord(Bare(v), "Door") && !OnlyOpens(a_world, f, std::string{ Bare(v) }) ? std::optional<std::string>{ Bare(v) } : std::nullopt;
			};
			const auto isDoor = [&](const std::string& v) { return doors.contains(v) || HasWord(Bare(v), "Door"); };
			for (const auto* p : a_code) {
				const auto& i = *p;
				const auto& a = i.args;
				if (i.op == Pex::kCallStatic && a.size() > 2 && Is(a[0], "game") && Is(a[1], "GetPlayer")) {
					players.insert(a[2]);
					doors.erase(a[2]);
					continue;
				}
				if (a_travels && i.op == Pex::kCallStatic && a.size() > 1 && Is(a[0], "game") && (Is(a[1], "FastTravel") || Is(a[1], "FastTravelToLocation"))) {
					return "FastTravel " + Bare(a.size() > 3 ? a[3] : std::string{});
				}
				if (!a_travels && i.op == Pex::kCallStatic && a.size() > 1 && Is(a[0], "game") && Is(a[1], "FadeOutGame") && a.size() > 3 && Is(a[3], "True")) {
					return "FadeOutGame";
				}
				if (!a_travels && i.op == Pex::kCallStatic && a.size() > 1 && Is(a[0], "game") && Is(a[1], "DisablePlayerControls") && (a.size() <= 3 || Is(a[3], "True"))) {
					return "DisablePlayerControls";
				}
				if ((i.op == Pex::kAssign || i.op == Pex::kCast) && a.size() > 1) {
					if (player(a[1])) {
						players.insert(a[0]);
					} else {
						players.erase(a[0]);
					}
					if (isDoor(a[1])) {
						const auto d = door(a[1]);
						doors[a[0]] = d;
					} else {
						doors.erase(a[0]);
					}
					continue;
				}
				if (i.op != Pex::kCallMethod || a.size() < 3) {
					// anything else that writes a variable (a static call's result, a property read, an array's element)
					// leaves it holding neither the player nor a door
					if (const auto* written = Written(i)) {
						players.erase(*written);
						doors.erase(*written);
					}
					continue;
				}
				const auto& m = a[0];
				const auto& self = a[1];
				const bool  getter = Is(m, "GetReference") || Is(m, "GetRef") || Is(m, "GetActorRef") || Is(m, "GetActorReference");
				if (getter && Contains(Bare(self), "Player")) {
					players.insert(a[2]);
					doors.erase(a[2]);
					continue;
				}
				if ((Is(m, "MoveTo") || Is(m, "MoveToNode") || Is(m, "MoveToMyEditorLocation")) && player(self)) {
					return "MoveTo " + Bare(a.size() > 3 ? a[3] : std::string{});
				}
				if (!a_travels && Is(m, "DisablePlayerControls") && (a.size() <= 3 || Is(a[3], "True"))) {
					return "DisablePlayerControls";
				}
				if (!a_travels && Is(m, "EnableMovement") && a.size() > 3 && Is(a[3], "False")) {
					return "EnableMovement(false)";
				}
				if (Is(m, "Activate") && a.size() > 3 && player(a[3])) {
					if (const auto d = door(self)) {
						return "the player through " + *d;
					}
				}
				players.erase(a[2]);
				doors.erase(a[2]);
				// a door's alias or property read into a variable (Alias_BunkerDoor.GetRef()): the player's Activate of it
				// goes through that door
				if (getter && HasWord(Bare(self), "Door")) {
					doors[a[2]] = OnlyOpens(a_world, f, std::string{ Bare(self) }) ? std::nullopt : std::optional<std::string>{ Bare(self) };
				}
			}
			return std::nullopt;
		}

		std::optional<std::string> MovesDirect(const QuestFacts::World& a_world, const Function& f, const Code& a_code) { return PlayerDirect(a_world, f, a_code, false); }
		std::optional<std::string> TravelsDirect(const QuestFacts::World& a_world, const Function& f, const Code& a_code) { return PlayerDirect(a_world, f, a_code, true); }

		// A call that damages or destroys something read out of a workbench's own list of what was built there.
		std::optional<std::string> BreaksDirect(const Code& a_code)
		{
			std::set<std::string, QuestFacts::CaseLess> lists, pieces;  // the variables that hold such a list, and a piece of one
			for (const auto* p : a_code) {
				const auto& i = *p;
				const auto& a = i.args;
				if (i.op == Pex::kCallMethod && a.size() > 1 && pieces.contains(a[1]) &&
					(Is(a[0], "DamageObject") || (Is(a[0], "SetDestroyed") && !(a.size() > 3 && Is(a[3], "False"))))) {
					return a[0] + " on a workbench's own piece";
				}
				const auto* written = Written(i);
				if (!written) {
					continue;
				}
				const bool copies = (i.op == Pex::kAssign || i.op == Pex::kCast) && a.size() > 1;
				const bool list = copies ? lists.contains(a[1]) : i.op == Pex::kCallMethod && (Is(a[0], "GetWorkshopResourceObjects") || Is(a[0], "GetWorkshopOwnedObjects"));
				const bool piece = copies ? pieces.contains(a[1]) : i.op == Pex::kArrayGet && a.size() > 1 && lists.contains(a[1]);
				const auto name = *written;
				lists.erase(name);
				pieces.erase(name);
				if (list) {
					lists.insert(name);
				}
				if (piece) {
					pieces.insert(name);
				}
			}
			return std::nullopt;
		}

		// SafeScan.HostileCalls: each call that makes the player a faction's enemy, in order, with its instruction
		std::vector<std::pair<std::string, const Instr*>> HostileCalls(const Code& a_code)
		{
			std::vector<std::pair<std::string, const Instr*>> calls;
			ByName<std::string>                               sources;
			const auto named = [&](const std::string& v) {
				const auto it = sources.find(v);
				return it == sources.end() ? Bare(v) : Bare(it->second);
			};
			for (const auto* p : a_code) {
				const auto& i = *p;
				const auto& a = i.args;
				if ((i.op == Pex::kAssign || i.op == Pex::kCast) && a.size() > 1) {
					if (!StartsWith(a[1], "::temp")) {
						sources[a[0]] = a[1];
					} else {
						sources.erase(a[0]);
					}
					continue;
				}
				if (i.op != Pex::kCallMethod || a.size() < 2) {
					continue;
				}
				const auto& m = a[0];
				if (Is(m, "SetPlayerEnemy") && !(a.size() > 3 && Is(a[3], "False"))) {
					calls.emplace_back("SetPlayerEnemy " + named(a[1]), p);
				} else if (Is(m, "SetEnemy") && std::none_of(a.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(4, a.size())), a.end(), [](const std::string& x) { return Is(x, "True"); }) &&
						   (Contains(Bare(a[1]), "PlayerFaction") || (a.size() > 3 && Contains(Bare(a[3]), "PlayerFaction")))) {
					calls.emplace_back("SetEnemy " + named(a[1]) + " " + (a.size() > 3 ? named(a[3]) : std::string{}), p);
				} else if (Is(m, "AddToFaction") && std::any_of(a.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(3, a.size())), a.end(), [](const std::string& x) { return Contains(Bare(x), "PlayerEnemy"); })) {
					calls.emplace_back("AddToFaction " + named(a[3]), p);
				}
				if (a.size() > 2) {
					sources.erase(a[2]);
				}
			}
			return calls;
		}

		std::optional<std::string> HostileDirect(const Code& a_code)
		{
			auto calls = HostileCalls(a_code);
			return calls.empty() ? std::nullopt : std::optional<std::string>{ std::move(calls.front().first) };
		}

		// the text after a chain's last ": " (as .NET's Substring(LastIndexOf(": ") + 2), which starts at 1 when there is none)
		std::string Effect(std::string_view a_chain)
		{
			const auto at = a_chain.rfind(": ");
			return std::string{ a_chain.substr(at == std::string_view::npos ? std::min<std::size_t>(1, a_chain.size()) : at + 2) };
		}

		// SafeScan.HostileFaction: the faction a chain's call turns, as its script names it
		std::optional<std::string> HostileFaction(std::string_view a_chain)
		{
			const auto effect = Split(Effect(a_chain), " ");
			if (effect.size() < 2) {
				return std::nullopt;
			}
			if (!Is(effect[0], "SetEnemy")) {
				return effect[1];
			}
			for (std::size_t k = 1; k < effect.size(); ++k) {
				if (!effect[k].empty() && !Contains(effect[k], "PlayerFaction")) {
					return effect[k];
				}
			}
			return std::nullopt;
		}

		// A stage's wait in tenths of a second, as the tables keep it (questscan's RuleScan.Tenths): rounded up to the tenth
		// that covers it (a Utility.Wait(0.25) is 3, never 2: a wait cut short is the unsafe way; less than a millionth of a
		// tenth over is float noise, not rounded up), 0 to 255, NaN 0 (a script may wait a negative time, or -Infinity)
		std::uint8_t Tenths(double a_seconds)
		{
			const auto t = std::ceil(10 * a_seconds - 1e-6);
			return std::isnan(t) || t < 0 ? 0 : static_cast<std::uint8_t>(std::min(255.0, t));
		}

		// A quest by its editor ID, or its form ID when it has none
		std::string Named(const Quest& a_quest)
		{
			return a_quest.editorId.empty() ? std::format("{:08X}", a_quest.form) : a_quest.editorId;
		}

		std::string Named(const Scene& a_scene)
		{
			return a_scene.editorId.empty() ? std::format("{:08X}", a_scene.form) : a_scene.editorId;
		}

		// Whether a_var at a_code[a_at] holds what GetOwningQuest() gave: the last instruction before it that writes the
		// variable is that call (a scene's, a topic info's or an alias's fragment: GetOwningQuest().SetStage(10) compiles
		// to a call of GetOwningQuest into a temp, then SetStage on the temp).
		bool Owning(const Code& a_code, std::size_t a_at, std::string_view a_var)
		{
			for (std::size_t k = std::min(a_at, a_code.size()); k-- > 0;) {
				const auto& i = *a_code[k];
				if (const auto* written = Written(i); written && Is(*written, a_var)) {
					return i.op == Pex::kCallMethod && !i.args.empty() && Is(i.args[0], "GetOwningQuest");
				}
			}
			return false;
		}

		// RuleScan.Waits: seconds a function's code waits (Utility.Wait with a literal, 2 for each MoveTo of the player)
		double Waits(const Function& f)
		{
			double                                       seconds = 0;
			std::set<std::string, QuestFacts::CaseLess> players;
			for (const auto& i : f.code) {
				const auto& a = i.args;
				if (i.op == Pex::kCallStatic && a.size() > 2 && Is(a[0], "game") && Is(a[1], "GetPlayer")) {
					players.insert(a[2]);
					continue;
				}
				if (i.op == Pex::kCallStatic && a.size() > 3 && Is(a[0], "utility") && Is(a[1], "Wait")) {
					if (const auto x = Number(a[3])) {
						seconds += *x;
					}
				}
				if ((i.op == Pex::kAssign || i.op == Pex::kCast) && a.size() > 1) {
					if (players.contains(a[1])) {
						players.insert(a[0]);
					} else {
						players.erase(a[0]);
					}
				}
				if (i.op == Pex::kCallMethod && a.size() > 1 && (Is(a[0], "MoveTo") || Is(a[0], "MoveToNode")) && (players.contains(a[1]) || Contains(a[1], "PlayerRef"))) {
					seconds += 2;
				}
				if ((i.op == Pex::kCallMethod || i.op == Pex::kCallStatic) && a.size() > 2) {
					players.erase(a[2]);
				}
				if (i.op == Pex::kCallParent && a.size() > 1) {
					players.erase(a[1]);
				}
			}
			return seconds;
		}

		// MoveScan.Sure: the instructions every run of a function passes before it returns, of those it can run (next, its
		// Flow). questscan searches again for each instruction (does a run end without passing it?); here in one pass, linear
		// in the code: the instructions every path from the first to an end passes are those on one such path that no detour
		// skips.
		Must SureOf(const Function& f, const Next& next)
		{
			Must       sure;
			const int  n = static_cast<int>(f.code.size());
			const int  end = n;  // every end: a return, a jump out, falling off the last instruction
			// what each instruction it can run goes on to, an end as end
			const auto targets = [&](int a_pc, auto&& a_each) {
				if (next[a_pc]->empty()) {
					a_each(end);
				}
				for (const int t : *next[a_pc]) {
					a_each(t < 0 || t >= n ? end : t);
				}
			};
			// one path from the first instruction to an end
			std::vector<int> from(static_cast<std::size_t>(n) + 1, -2);  // -2 not reached, -1 the first's
			std::vector<int> todo;
			if (n > 0 && next[0]) {
				from[0] = -1;
				todo.push_back(0);
			}
			while (!todo.empty() && from[end] == -2) {
				const int pc = todo.back();
				todo.pop_back();
				targets(pc, [&](int t) {
					if (from[t] == -2) {
						from[t] = pc;
						if (t != end) {
							todo.push_back(t);
						}
					}
				});
			}
			if (from[end] == -2) {  // no run ends: every instruction it can run is passed by all of them (none)
				for (int k = 0; k < n; ++k) {
					if (next[k]) {
						sure.insert(&f.code[k]);
					}
				}
				return sure;
			}
			std::vector<int> path;
			for (int v = end; v != -1; v = from[v]) {
				path.push_back(v);
			}
			std::ranges::reverse(path);
			std::vector<int> at(static_cast<std::size_t>(n) + 1, -1);  // each instruction's place on the path
			for (std::size_t k = 0; k < path.size(); ++k) {
				at[path[k]] = static_cast<int>(k);
			}
			// along the path, how far on it what came before reaches, through instructions off it (each searched once)
			std::vector<bool> searched(static_cast<std::size_t>(n) + 1);
			int               reach = 0;
			const auto        go = [&](int a_from) {
				std::vector<int> stack{ a_from };
				while (!stack.empty()) {
					const int pc = stack.back();
					stack.pop_back();
					targets(pc, [&](int t) {
						if (at[t] >= 0) {
							reach = std::max(reach, at[t]);
						} else if (!searched[t]) {
							searched[t] = true;
							stack.push_back(t);
						}
					});
				}
			};
			for (std::size_t k = 0; k + 1 < path.size(); ++k) {
				if (reach <= static_cast<int>(k)) {
					sure.insert(&f.code[path[k]]);  // nothing before it reaches past it
				}
				go(path[k]);
			}
			return sure;
		}

		// An argument that is the player, in Args: no literal looks like it, and it is no None.
		constexpr std::string_view PLAYER_ARG = "@player";

		// Whom a function's variables hold, followed through its code in order (the game's facts only: questscan's walk tells
		// the player by GetPlayer and by a name, PlayerDirect).
		class Holders
		{
		public:
			enum class Who : std::uint8_t
			{
				kOther,
				kPlayer,
				kUntold,  // someone a caller passed, or a script's own function gave
			};

			Holders(const Function& f, const Args& a_args)
			{
				for (std::size_t k = 0; k < f.params.size(); ++k) {
					const auto type = f.types.find(f.params[k]);
					if (k < a_args.size() && a_args[k] == PLAYER_ARG) {
						who[f.params[k]] = Who::kPlayer;
					} else if (type != f.types.end() && Someone(type->second) && !(k < a_args.size() && a_args[k])) {
						who[f.params[k]] = Who::kUntold;
					}
				}
			}

			static bool Someone(std::string_view a_type) { return Is(a_type, "Actor") || Is(a_type, "ObjectReference"); }

			Who Of(const std::string& a_var) const
			{
				if (const auto it = who.find(a_var); it != who.end()) {
					return it->second;
				}
				return Contains(Bare(a_var), "PlayerRef") ? Who::kPlayer : Who::kOther;
			}

			// a_ours: the call is to a script's function the walk can read, not one of the game's
			void Step(const Function& f, const Instr& a_instr, const std::function<bool(const Instr&)>& a_ours)
			{
				const auto& a = a_instr.args;
				if ((a_instr.op == Pex::kAssign || a_instr.op == Pex::kCast) && a.size() > 1) {
					who[a[0]] = Of(a[1]);
					return;
				}
				const auto* written = Written(a_instr);
				if (!written) {
					return;
				}
				auto now = Who::kOther;
				if (a_instr.op == Pex::kCallStatic && a.size() > 2 && Is(a[0], "game") && Is(a[1], "GetPlayer")) {
					now = Who::kPlayer;
				} else if (a_instr.op == Pex::kCallMethod && a.size() > 2 && (Is(a[0], "GetReference") || Is(a[0], "GetRef") || Is(a[0], "GetActorRef") || Is(a[0], "GetActorReference"))) {
					now = Contains(Bare(a[1]), "Player") ? Who::kPlayer : Who::kOther;
				} else if (a_instr.op == Pex::kCallMethod || a_instr.op == Pex::kCallStatic || a_instr.op == Pex::kCallParent) {
					const auto type = f.types.find(*written);
					now = type != f.types.end() && Someone(type->second) && a_ours(a_instr) ? Who::kUntold : Who::kOther;
				}
				who[*written] = now;
			}

		private:
			ByName<Who> who;
		};

		// StageHostileAll's call: the call as HostileCalls names it, the function that makes it, the quest whose fragment
		// or script that is; sure: every run of the stage makes it; sureIn: the functions every run of which makes it
		struct Call
		{
			std::string                                  effect;
			std::string                                  where;
			const Quest*                                 quest = nullptr;
			bool                                         sure = false;
			std::set<std::string, QuestFacts::CaseLess> sureIn;
		};
	}

	struct Classifier::Impl
	{
		const World& world;
		Log          log;
		ByName<Must> sures;  // MoveScan.Sure's, by function and arguments

		// this Judge's walk so far: what it entered and read, how deep it is and went, why it stopped short (none: it didn't),
		// and why what it found may not be all (a cut that is no cycle: none, it is)
		std::string                subject;  // what is judged, as the log names it: "<quest> stage <n>", "the scene <name>", "the line <form>"
		std::size_t                steps = 0;
		std::size_t                work = 0;
		int                        depth = 0;
		int                        deepest = 0;
		std::optional<std::string> stopped;
		std::optional<std::string> unsure;
		std::optional<std::string> unread;   // why a script wasn't read to its end, stopped or not there: unsure alone was read, but a value in it can't be told
		// every cut so far, of any walk: a cycle cut, a step refused, an unsure one. A none found with none below it is
		// the same on any path, so it is kept (Walk::Final)
		int                        cuts = 0;

		Impl(const World& a_world, Log a_log) :
			world(a_world),
			log(std::move(a_log))
		{}

		void Say(std::string_view a_why) const
		{
			if (log) {
				log(std::format("quest classifier: {}: {}; the verdict is unknown", subject, a_why));
			}
		}

		// a_cost more instructions read (a function's code, a scene's search), if the budget allows (Limits)
		bool Charge(std::size_t a_cost)
		{
			if (stopped) {
				return false;
			}
			work += a_cost;
			if (work > kWork) {
				stopped = std::format("more than {} instructions read", kWork);
				Say("the walk stopped at " + *stopped);
				return false;
			}
			return true;
		}

		// one more function, stage or scene entered, its code a_cost instructions, if the budget allows (Limits); then Leave
		bool Allow(std::size_t a_cost)
		{
			if (stopped) {
				return false;
			}
			if (++steps > kSteps || depth >= kDepth) {
				stopped = steps > kSteps ? std::format("more than {} functions, stages and scenes", kSteps) : std::format("calls more than {} deep", kDepth);
				Say("the walk stopped at " + *stopped);
				return false;
			}
			if (!Charge(a_cost + 1)) {
				return false;
			}
			deepest = std::max(deepest, ++depth);
			return true;
		}
		void Leave() { --depth; }

		// a call the walk can't follow, or a name it can't resolve, other than by a cycle: what it finds may not be all, so
		// the verdict is unknown (the walk goes on, for the chain it finds)
		void Unsure(std::string_view a_why)
		{
			++cuts;
			if (!unsure && !stopped) {
				unsure = std::string{ a_why };
				Say(a_why);
			}
		}

		// unsure because a script, or what says which there are, could not be read at all
		void Unread(std::string_view a_why)
		{
			if (!unread) {
				unread = std::string{ a_why };
			}
			Unsure(a_why);
		}

		// SureOf a call, kept by its function and arguments
		const Must& Sure(const Function& f, const Args& a_args)
		{
			const auto key = FunctionKey(f, a_args);
			if (const auto it = sures.find(key); it != sures.end()) {
				return it->second;
			}
			return sures.emplace(key, SureOf(f, Flow(f, a_args))).first->second;
		}

		const Quest* QuestOf(std::string_view a_var) const
		{
			const auto n = Bare(a_var);
			if (const auto* q = world.QuestByEditorId(n)) {
				return q;
			}
			if (n.size() > 1 && (n[0] == 'p' || n[0] == 'P')) {
				return world.QuestByEditorId(std::string_view{ n }.substr(1));
			}
			return nullptr;
		}

		// The quest a SetStage or Start at a_code[a_at] is made on, by its variable's name; with every property's value here
		// (World::valuesRead), also through the copies, casts and property reads that gave the variable its value.
		const Quest* TargetOf(const Function& f, const Code& a_code, std::size_t a_at, std::string a_var, const Quest* a_quest)
		{
			if (HeldApart(f, a_quest, a_var)) {
				return nullptr;
			}
			if (const auto* named = QuestOf(a_var); named || !world.valuesRead) {
				return named;
			}
			std::size_t at = a_at;
			for (int hop = 0; hop < 4; ++hop) {
				if (!Charge(at)) {
					return nullptr;
				}
				const Instr* from = nullptr;
				while (at-- > 0) {
					if (const auto* written = Written(*a_code[at]); written && Is(*written, a_var)) {
						from = a_code[at];
						break;
					}
				}
				if (!from) {
					return nullptr;
				}
				const auto& a = from->args;
				if ((from->op == Pex::kAssign || from->op == Pex::kCast) && a.size() > 1) {
					a_var = a[1];
					if (Own(a_var)) {
						return a_quest;
					}
					if (HeldApart(f, a_quest, a_var)) {
						return nullptr;
					}
					if (const auto* named = QuestOf(a_var)) {
						return named;
					}
					continue;
				}
				if (from->op == Pex::kPropGet && a.size() > 1) {
					const auto* holder = Own(a[1]) ? a_quest : QuestOfScript(TypeOf(f, a[1]));
					if (holder && !HeldApart(f, holder, a[0])) {
						if (const auto it = holder->properties.find(a[0]); it != holder->properties.end() && it->second.size() == 1) {
							return world.QuestOf(it->second.front());
						}
					}
				}
				return from->op == Pex::kCallMethod && !a.empty() && Is(a[0], "GetOwningQuest") ? a_quest : nullptr;
			}
			return nullptr;
		}

		// The script variable or property a call at a_code[a_at] on a_var is made on, through the copies, casts and the reads of an
		// alias that gave it (Alias_Exit.GetReference().Activate(...)), or none: another call's result, a parameter.
		std::optional<std::string> HeldBy(const Function& f, const Code& a_code, std::size_t a_at, std::string a_var)
		{
			for (int hop = 0; hop < 6; ++hop) {
				if (!Charge(a_at)) {
					return std::nullopt;
				}
				const Instr* from = nullptr;
				while (!from && a_at-- > 0) {
					if (const auto* written = Written(*a_code[a_at]); written && Is(*written, a_var)) {
						from = a_code[a_at];
					}
				}
				if (!from) {
					const bool local = StartsWith(a_var, "::temp") || f.types.contains(a_var) || std::ranges::any_of(f.params, [&](const std::string& p) { return Is(p, a_var); });
					return local ? std::nullopt : std::optional{ Bare(a_var) };
				}
				const auto& a = from->args;
				if ((from->op == Pex::kAssign || from->op == Pex::kCast) && a.size() > 1) {
					a_var = a[1];
				} else if (from->op == Pex::kCallMethod && a.size() > 1 && (Is(a[0], "GetReference") || Is(a[0], "GetRef") || Is(a[0], "GetActorReference") || Is(a[0], "GetActorRef"))) {
					a_var = a[1];
				} else if (from->op == Pex::kPropGet && a.size() > 1 && Own(a[1])) {
					return Bare(a[0]);
				} else {
					return std::nullopt;
				}
			}
			return std::nullopt;
		}

		// Whether two scripts of the quest hold different forms under this name (QuestReading::Hold): what it holds here is then
		// unsure, and its name tells nothing either.
		bool HeldApart(const Function& f, const Quest* a_quest, std::string_view a_var)
		{
			if (!a_quest || a_quest->split.empty() || !a_quest->split.contains(Bare(a_var))) {
				return false;
			}
			Unsure(std::format("{}.{} uses {}, which two scripts of its quest hold with different forms", f.script, f.name, Bare(a_var)));
			return true;
		}

		const Quest* QuestOfScript(const std::optional<std::string>& a_type) const
		{
			if (!a_type) {
				return nullptr;
			}
			const auto it = world.scriptQuests.find(*a_type);
			return it == world.scriptQuests.end() ? nullptr : world.QuestOf(it->second);
		}

		// MoveScan.TypeOf: a function's parameter's, local's, or its script's variable's or property's type. Its scripts'
		// parents going round (a script that extends itself, or A and B each other) or more than kParents deep, or one that
		// could not be read, leave it unsure.
		std::optional<std::string> TypeOf(const Function& f, std::string_view a_var)
		{
			if (Is(a_var, "self")) {
				return f.script;
			}
			if (const auto it = f.types.find(a_var); it != f.types.end()) {
				return it->second;
			}
			std::set<std::string_view, QuestFacts::CaseLess> walked;
			for (const auto* s = world.ScriptOf(f.script); s; s = s->parent.empty() ? nullptr : world.ScriptOf(s->parent)) {
				if (walked.size() >= kParents || !walked.insert(s->name).second) {
					Unread(std::format("{}'s parents go round or more than {} deep", f.script, kParents));
					return std::nullopt;
				}
				if (const auto it = s->types.find(a_var); it != s->types.end()) {
					return it->second;
				}
				if (const auto it = s->types.find(Bare(a_var)); it != s->types.end()) {
					return it->second;
				}
				if (!s->parent.empty() && !world.ScriptOf(s->parent) && world.unread.contains(s->parent)) {
					Unread(std::format("{}, which {} extends, could not be read", s->parent, s->name));
					return std::nullopt;
				}
			}
			return std::nullopt;
		}

		// MoveScan.Find: the function a call of a_name on a script of a_type runs, and the type that has it. A script that
		// could not be read on the way, or parents going round or more than kParents deep, leave it unsure.
		const Function* Find(std::string a_type, std::string_view a_name, std::string& a_owner)
		{
			for (std::size_t up = 0; !a_type.empty(); ++up) {
				const auto* s = world.ScriptOf(a_type);
				if (!s) {
					if (world.unread.contains(a_type)) {
						Unread(std::format("a call into {}, which could not be read", a_type));
					}
					return nullptr;
				}
				if (up >= kParents) {
					Unread(std::format("{}'s parents go round or more than {} deep", a_type, kParents));
					return nullptr;
				}
				if (const auto it = s->first.find(a_name); it != s->first.end()) {
					a_owner = a_type;
					return it->second;
				}
				a_type = s->parent;
			}
			return nullptr;
		}

		// The type a call is made on, or none: a static call's script, the parent's, or the variable's.
		std::optional<std::string> CalledOn(const Function& f, const Instr& i)
		{
			const auto& a = i.args;
			if (i.op == Pex::kCallStatic && a.size() > 1) {
				return a[0];
			}
			if (i.op == Pex::kCallParent && !a.empty()) {
				const auto* s = world.ScriptOf(f.script);
				return s ? std::optional{ s->parent } : std::nullopt;
			}
			return i.op == Pex::kCallMethod && a.size() > 1 ? TypeOf(f, a[1]) : std::nullopt;
		}

		// Whether a call goes into a script the walk can read
		bool Ours(const Function& f, const Instr& i)
		{
			const auto type = CalledOn(f, i);
			const auto name = i.args.size() > 1 && i.op == Pex::kCallStatic ? i.args[1] : i.args.empty() ? std::string{} : i.args[0];
			std::string owner;
			const auto* g = type && world.ScriptOf(*type) ? Find(*type, name, owner) : nullptr;
			return g && !g->code.empty();  // a native has none
		}

		// What a function's own code does to the player, by the list the hooks leave out calls by (PlayerCalls.h): what
		// PlayerDirect, held to questscan's, doesn't know. The game's facts only.
		std::optional<std::string> PlayerCalled(const Function& f, const Code& a_code, const Args& a_args, bool a_travels)
		{
			using namespace PlayerCalls;
			using Who = Holders::Who;
			Holders    holders{ f, a_args };
			const auto given = [&](const std::string& v) -> std::string {  // a parameter's literal, or the word itself
				for (std::size_t k = 0; k < f.params.size() && k < a_args.size(); ++k) {
					if (a_args[k] && Is(f.params[k], v)) {
						return *a_args[k];
					}
				}
				return v;
			};
			for (std::size_t at = 0; at < a_code.size(); ++at) {
				const auto& i = *a_code[at];
				const auto& a = i.args;
				const bool  global = i.op == Pex::kCallStatic;
				if ((global && a.size() > 1) || (i.op == Pex::kCallMethod && a.size() > 1)) {
					const auto& name = global ? a[1] : a[0];
					const auto  first = a.size() > 3 ? given(a[3]) : std::string{};
					if (!global && Is(name, "TryToMoveTo") && Contains(Bare(a[1]), "Player")) {
						return "TryToMoveTo " + Bare(first);
					}
					const auto* call = PlayerCalls::Find(name, global);
					if (call && call->back != GivesBack::kItself && (call->kind == Kind::kMoves || call->kind == Kind::kTakes) && (!a_travels || call->travels) && call->on != On::kFirst) {
						const bool typed = global ? Is(a[0], call->type) : call->on == On::kSelf || Is(TypeOf(f, a[1]).value_or(""), call->type);
						std::vector<std::optional<bool>> args;
						for (std::size_t k = 3; k < a.size(); ++k) {
							const auto v = given(a[k]);
							args.push_back(Is(v, "True") ? std::optional{ true } : Is(v, "False") ? std::optional{ false } : std::nullopt);
						}
						const bool counts = PlayerCalls::Counts(*call, args);
						const auto who = call->on == On::kSelf ? holders.Of(a[1]) : Who::kPlayer;
						if (typed && counts && who == Who::kPlayer) {
							return std::string{ call->name } + (first.empty() ? "" : " " + Bare(first));
						}
						if (typed && counts && who == Who::kUntold && call->travels) {
							Unsure(std::format("{}.{} moves someone it can't tell ({})", f.script, f.name, Bare(a[1])));
						}
					}
					if (call && call->on == On::kFirst && a.size() > 3 && holders.Of(a[3]) == Who::kPlayer) {
						// a load door by its record, whatever the property is called; one known to open where it stands does nothing to
						// them; anything else may take them anywhere, or do nothing
						const auto held = HeldBy(f, a_code, at, a[1]);
						const auto it = held ? world.doors.find(f.script + "." + *held) : world.doors.end();
						if (it != world.doors.end() && std::ranges::any_of(it->second, [](const World::Door& d) { return d.teleports; })) {
							return "the player through " + *held;
						}
						if (!held || !OnlyOpens(world, f, *held)) {
							Unsure(std::format("{}.{} has the player activate {}, and what that does can't be told", f.script, f.name, held ? *held : "something"));
						}
					}
				}
				holders.Step(f, i, [&](const Instr& a_call) { return Ours(f, a_call); });
			}
			return std::nullopt;
		}

		// The function a call by name runs (CallFunction("Name", ...)), looked for among the functions of the type and its
		// parents: a script read from the game holds the string whole, the facts file as its hash.
		const Function* ByHash(std::string a_type, const std::string& a_quoted, std::string& a_name)
		{
			for (std::size_t up = 0; !a_type.empty() && up < kParents; ++up) {
				const auto* s = world.ScriptOf(a_type);
				if (!s) {
					return nullptr;
				}
				for (const auto& [name, function] : s->first) {
					const auto quoted = "\"" + name + "\"";
					if (Is(quoted, a_quoted) || QuestFacts::HashString(quoted) == a_quoted) {
						a_name = name;
						return function;
					}
				}
				a_type = s->parent;
			}
			return nullptr;
		}

		// MoveScan.SceneOf: the scene a Start() or ForceStart() at a_code[a_at] starts, or none. A scene variable copied more
		// than 4 times leaves it unsure; its search back through the code is charged to the budget.
		const Scene* SceneOf(const Function& f, const Code& a_code, std::size_t a_at, const Quest* a_quest)
		{
			auto        v = a_code[a_at]->args[1];
			const auto* quest = a_quest;
			for (int hop = 0; StartsWith(v, "::temp"); ++hop) {
				if (hop == 4) {
					Unsure(std::format("{}.{}: a scene it starts is copied more than 4 times", f.script, f.name));
					return nullptr;
				}
				if (!Charge(a_at)) {
					return nullptr;
				}
				std::optional<std::string> from;
				for (std::size_t k = a_at; k-- > 0 && !from;) {
					const auto& i = *a_code[k];
					const auto& a = i.args;
					if ((i.op == Pex::kAssign || i.op == Pex::kCast) && a.size() > 1 && Is(a[0], v)) {
						from = a[1];
					} else if (i.op == Pex::kPropGet && a.size() > 2 && Is(a[2], v)) {
						if (!Own(a[1]) && !Is(a[1], "self")) {
							quest = QuestOfScript(TypeOf(f, a[1]));
						}
						from = a[0];
					} else if ((i.op == Pex::kCallMethod && a.size() > 2 && Is(a[2], v)) || (i.op == Pex::kCallParent && a.size() > 1 && Is(a[1], v)) ||
							   (i.op == Pex::kCallStatic && a.size() > 2 && Is(a[2], v))) {
						return nullptr;  // a call's result
					}
				}
				if (!from) {
					return nullptr;
				}
				v = *from;
			}
			const auto n = Bare(v);
			if (HeldApart(f, quest, n)) {
				return nullptr;
			}
			if (quest) {
				if (const auto it = quest->properties.find(n); it != quest->properties.end() && it->second.size() == 1) {
					if (const auto* held = world.SceneOf(it->second[0])) {
						return held;
					}
				}
			}
			const auto* named = world.SceneByEditorId(n);
			if (!named && n.size() > 1 && (n[0] == 'p' || n[0] == 'P')) {
				named = world.SceneByEditorId(std::string_view{ n }.substr(1));
			}
			return named;
		}

		using Visit = std::function<void(const Function&, const Code&, const Quest*, const std::function<bool(const Instr*)>&, const std::function<bool(const Instr*)>&)>;

		// MoveScan.Walk, with the defaults the walks here use (no Target, Follow, Reaches, Skip, Enter, Allows or Unwalked)
		struct Walk
		{
			Impl&                                                      c;
			std::function<std::optional<std::string>(const Function&, const Code&, const Args&)> direct;
			bool                                                       scenes = false;
			bool                                                       once = false;
			Visit                                                      visitIn;
			bool                                                       follow = true;  // into the stages a SetStage sets (off: the walk that lists them)
			const Quest*                                               passOf = nullptr;  // ... but for these of this quest
			std::set<int>                                              pass;
			std::set<std::string, QuestFacts::CaseLess>               walked;
			bool                                                       sure = true;
			ByName<std::optional<std::string>>                         funcs;   // what each call found, and found nothing (with no cycle cut)
			std::map<std::string, std::optional<std::string>>          stages;

			// A function, stage or scene entered, if the Judge's budget allows (Limits)
			bool Enter(std::size_t a_cost = 0)
			{
				if (!c.Allow(a_cost)) {
					++c.cuts;
					return false;
				}
				return true;
			}

			// a none to remember: one walk with no cycle cut and no step refused finds nothing on any path. The walk that
			// watches what it visits (visitIn) remembers none, as questscan: it must visit a call again where it is surer.
			bool Final(int a_cutsBefore) const { return !visitIn && c.cuts == a_cutsBefore; }

			bool Fresh(const std::string& a_key)
			{
				if (sure) {
					return walked.insert("sure " + a_key).second;
				}
				return !walked.contains("sure " + a_key) && walked.insert("maybe " + a_key).second;
			}

			// The stage a SetStage names: a literal, or (with every value read) a parameter this call gives a literal
			std::optional<int> StageOf(const QuestFacts::Function& f, const Args& a_args, const std::string& a_stage) const
			{
				if (const auto literal = Int(a_stage); literal || !c.world.valuesRead) {
					return literal;
				}
				for (std::size_t k = 0; k < f.params.size() && k < a_args.size(); ++k) {
					if (Is(f.params[k], a_stage) && a_args[k]) {
						return Int(*a_args[k]);
					}
				}
				return std::nullopt;
			}

			std::optional<std::string> Function(const QuestFacts::Function& f, const Args& a_args, const Quest* a_quest, std::set<std::string>& a_seen)
			{
				const auto key = FunctionKey(f, a_args) + "@" + (a_quest ? std::format("{:08X}", a_quest->form) : std::string{});
				if (const auto it = funcs.find(key); it != funcs.end()) {
					return it->second;
				}
				if (once && !Fresh("f " + key)) {
					return std::nullopt;
				}
				if (!a_seen.insert(key).second) {
					++c.cuts;
					return std::nullopt;
				}
				if (!Enter(f.code.size())) {
					a_seen.erase(key);
					return std::nullopt;
				}
				const int   cutsBefore = c.cuts;
				const auto  code = Reachable(f, a_args);
				const bool  was = sure;
				const Must* must = visitIn ? &c.Sure(f, a_args) : nullptr;
				if (visitIn) {
					visitIn(f, code, a_quest, [&](const Instr* at) { return was && must->contains(at); }, [&](const Instr* at) { return must->contains(at); });
				}
				auto why = direct ? direct(f, code, a_args) : std::nullopt;
				if (why) {
					why = f.script + "." + f.name + ": " + *why;
				}
				std::optional<Holders> holders;
				if (c.world.valuesRead) {
					holders.emplace(f, a_args);
				}
				for (std::size_t n = 0; !why && n < code.size(); ++n) {
					const auto& i = *code[n];
					const auto& a = i.args;
					if (holders && n > 0) {
						holders->Step(f, *code[n - 1], [&](const Instr& at) { return c.Ours(f, at); });
					}
					if (i.op != Pex::kCallMethod && i.op != Pex::kCallParent && i.op != Pex::kCallStatic) {
						continue;
					}
					if (scenes && i.op == Pex::kCallMethod && a.size() > 1 && (Is(a[0], "Start") || Is(a[0], "ForceStart")) && Is(c.TypeOf(f, a[1]).value_or(""), "Scene")) {
						if (!c.world.scenesRead) {
							c.Unsure(std::format("{}.{} starts a scene, and the facts hold no scenes", f.script, f.name));
							continue;
						}
						const auto* scene = c.SceneOf(f, code, n, a_quest);
						if (!scene) {
							if (c.world.scenesComeLate) {
								c.Unsure(std::format("{}.{} starts a scene the game hasn't loaded yet", f.script, f.name));
							}
							continue;
						}
						sure = false;  // what a scene runs, it runs later, and only as far as the scene gets
						const auto ws = Scene(*scene, a_quest, a_seen);
						sure = was;
						if (ws) {
							why = "the scene " + scene->editorId + " -> " + *ws;
						}
						continue;
					}
					if (c.world.valuesRead && i.op == Pex::kCallStatic && a.size() > 1 && Is(a[0], "Utility") && (Is(a[1], "CallGlobalFunction") || Is(a[1], "CallGlobalFunctionNoWait"))) {
						c.Unsure(std::format("{}.{} calls a global function by its name, which the walk doesn't follow", f.script, f.name));
						continue;
					}
					if (i.op == Pex::kCallMethod && a.size() > 1 && (SetsStage(a[0]) || Is(a[0], "Start"))) {
						if (!follow) {
							continue;
						}
						// a scene's or a line's fragment names its quest by GetOwningQuest(); questscan's walk doesn't
						// follow that, so only with the game's dialogue read
						const bool  own = Own(a[1]) || (c.world.dialogueRead && Owning(code, n, a[1]));
						const auto* target = own ? a_quest : c.TargetOf(f, code, n, a[1], a_quest);
						const auto stage = SetsStage(a[0]) && a.size() > 3 ? StageOf(f, a_args, a[3]) : std::nullopt;
						if (c.world.valuesRead && SetsStage(a[0]) && (!target || a.size() < 4 || !stage)) {
							c.Unsure(std::format("{}.{} sets a stage of a quest it can't tell, or a stage no literal names", f.script, f.name));
						}
						if (!target) {
							continue;
						}
						std::vector<int> list;
						if (stage) {
							list.push_back(*stage);
						}
						if (!own) {
							list.insert(list.end(), target->startup.begin(), target->startup.end());  // starts it, if it isn't running
						}
						for (const int st : list) {
							sure = was && (!must || must->contains(&i));
							const auto w = Stage(*target, st, a_seen);
							sure = was;
							if (w) {
								why = (own ? std::string{} : target->editorId + " ") + std::to_string(st) + " -> " + *w;
								break;
							}
						}
						// the scenes that begin as the quest starts, if this starts it
						if (const auto it = c.world.startScenes.find(target->form); !why && !own && scenes && c.world.valuesRead && it != c.world.startScenes.end()) {
							sure = false;
							for (std::size_t k = 0; !why && k < it->second.size(); ++k) {
								if (const auto* scene = c.world.SceneOf(it->second[k])) {
									if (const auto ws = Scene(*scene, target, a_seen)) {
										why = "the scene " + Named(*scene) + " -> " + *ws;
									}
								}
							}
							sure = was;
						}
						if (!why && !own && scenes && c.world.valuesRead && c.world.scenesAway.contains(target->form)) {
							c.Unsure(std::format("{}.{} may start the quest {}, and scenes that begin with it aren't loaded", f.script, f.name, target->editorId));
						}
						continue;
					}
					const auto  type = c.CalledOn(f, i);
					std::string name = i.op == Pex::kCallStatic && a.size() > 1 ? a[1] : a.empty() ? std::string{} : a[0];
					std::string owner;
					const auto* g = type ? c.Find(*type, name, owner) : nullptr;
					if ((!g || g->code.empty()) && c.world.valuesRead && i.op == Pex::kCallMethod && a.size() > 1) {
						if (const auto w = Later(f, i, type, a_quest, a_seen)) {
							why = w;
							continue;
						}
					}
					if (!g) {
						continue;
					}
					// a call on the quest's own script keeps the quest; one through a variable typed with the script of exactly
					// one quest is that quest's; any other script's is no quest's
					const bool   owned = i.op == Pex::kCallMethod && (Own(a[1]) || (c.world.dialogueRead && Owning(code, n, a[1])));
					const Quest* q = owned || i.op == Pex::kCallParent ? a_quest : i.op == Pex::kCallMethod ? c.QuestOfScript(type) : nullptr;
					const std::size_t first = i.op == Pex::kCallParent ? 2 : 3;
					Args              args;
					for (std::size_t k = first; k < a.size(); ++k) {
						args.push_back(Literal(a[k])                                                 ? std::optional<std::string>{ a[k] } :
									   holders && holders->Of(a[k]) == Holders::Who::kPlayer ? std::optional<std::string>{ PLAYER_ARG } :
																							   std::nullopt);
					}
					sure = was && (!must || must->contains(&i));
					const auto w2 = Function(*g, args, q, a_seen);
					sure = was;
					if (w2) {
						why = owner + "." + name + " -> " + *w2;
					}
				}
				a_seen.erase(key);
				c.Leave();
				// finds are kept, as questscan keeps them; and a none no cycle or limit cut short (questscan walks it again)
				if (why || Final(cutsBefore)) {
					funcs[key] = why;
				}
				return why;
			}

			// What a call the walk finds no function for runs all the same: a function by its name, or a timer's event later on.
			// One it can't follow leaves the verdict unsure.
			std::optional<std::string> Later(const QuestFacts::Function& f, const Instr& i, const std::optional<std::string>& a_type, const Quest* a_quest, std::set<std::string>& a_seen)
			{
				const auto&                a = i.args;
				const QuestFacts::Function* g = nullptr;
				Args                       args;
				std::string                name;
				if (Is(a[0], "CallFunction") || Is(a[0], "CallFunctionNoWait")) {
					g = a_type && a.size() > 3 && a[3].starts_with('"') ? c.ByHash(*a_type, a[3], name) : nullptr;
					if (!g) {
						c.Unsure(std::format("{}.{} calls a function by a name it can't tell", f.script, f.name));
						return std::nullopt;
					}
				} else if (Is(a[0], "StartTimer") || Is(a[0], "StartTimerGameTime")) {
					std::string owner;
					name = Is(a[0], "StartTimer") ? "OnTimer" : "OnTimerGameTime";
					g = a_type ? c.Find(*a_type, name, owner) : nullptr;
					if (!g) {
						return std::nullopt;
					}
					const auto id = a.size() > 4 ? a[4] : std::string{ "0" };
					args.push_back(Literal(id) ? std::optional<std::string>{ id } : std::nullopt);
				} else if (Is(a[0], "SendCustomEvent")) {
					c.Unsure(std::format("{}.{} sends an event the walk doesn't follow", f.script, f.name));
					return std::nullopt;
				} else {
					return std::nullopt;
				}
				const bool was = sure;
				sure = false;
				const auto w = Function(*g, args, Own(a[1]) ? a_quest : c.QuestOfScript(a_type), a_seen);
				sure = was;
				return w ? std::optional<std::string>{ g->script + "." + name + " -> " + *w } : std::nullopt;
			}

			std::optional<std::string> Scene(const QuestFacts::Scene& a_scene, const Quest* a_from, std::set<std::string>& a_seen)
			{
				const auto key = std::format("scene {:08X}", a_scene.form);
				if (!a_seen.insert(key).second) {
					++c.cuts;
					return std::nullopt;
				}
				if (!Enter()) {
					a_seen.erase(key);
					return std::nullopt;
				}
				(void)a_from;  // questscan walks the stages of the caller's own quest or of any it follows: every quest here
				const Quest*               quest = a_scene.quest ? c.world.QuestOf(a_scene.quest) : nullptr;
				std::optional<std::string> why = Fragments(a_scene.script, a_scene.functions, quest, "the scene " + Named(a_scene), a_seen);
				if (!why && quest && follow) {
					for (const int st : a_scene.stages) {
						if (const auto w = Stage(*quest, st, a_seen)) {
							why = quest->editorId + " " + std::to_string(st) + " -> " + *w;
							break;
						}
					}
				}
				// the game's facts: what its actions say (each line's fragments and the stages it sets, the player's picks and
				// the NPCs' lines alike: any may be said) and the scenes they start
				if (!why && c.world.dialogueRead && a_scene.detailed) {
					const bool was = sure;
					sure = false;  // a line is said only if its conditions pick it, a scene started only if the action is reached
					for (const auto& action : a_scene.actions) {
						for (const auto* list : { &action.lines, &action.choices }) {
							for (std::size_t k = 0; !why && k < list->size(); ++k) {
								why = Topic((*list)[k], Named(a_scene), a_seen);
							}
						}
						for (std::size_t k = 0; !why && k < action.scenes.size(); ++k) {
							const auto* other = c.world.SceneOf(action.scenes[k]);
							if (!other) {
								c.Unsure(std::format("the scene {} starts a scene {:08X} the facts lack", Named(a_scene), action.scenes[k]));
								continue;
							}
							if (const auto w = Scene(*other, quest, a_seen)) {
								why = "the scene " + Named(*other) + " -> " + *w;
							}
						}
						if (why) {
							break;
						}
					}
					sure = was;
				}
				a_seen.erase(key);
				c.Leave();
				return why;
			}

			// A scene's or a line's fragments: the functions of a_script the game runs (a_functions; none named, all of it,
			// as questscan walks a scene's), each as a function of a_quest. A script the game named that could not be read
			// leaves the verdict unsure.
			std::optional<std::string> Fragments(const std::string& a_script, const std::vector<std::string>& a_functions, const Quest* a_quest, const std::string& a_whose,
				std::set<std::string>& a_seen)
			{
				if (a_script.empty()) {
					return std::nullopt;
				}
				const auto* script = c.world.ScriptOf(a_script);
				if (!script) {
					if (c.world.unread.contains(a_script)) {
						c.Unread(std::format("{}'s script {} could not be read", a_whose, a_script));
					}
					return std::nullopt;
				}
				for (const auto* g : script->functions) {
					if (!a_functions.empty() && (!g->state.empty() || std::ranges::none_of(a_functions, [&](const std::string& n) { return Is(n, g->name); }))) {
						continue;
					}
					if (const auto why = Function(*g, {}, a_quest, a_seen)) {
						return why;
					}
				}
				return std::nullopt;
			}

			// The lines of a topic a scene says: each line's fragments and the stages it sets
			std::optional<std::string> Topic(Form a_topic, const std::string& a_whose, std::set<std::string>& a_seen)
			{
				const auto* topic = c.world.TopicOf(a_topic);
				if (!topic) {
					c.Unsure(std::format("the scene {} says a topic {:08X} the facts lack", a_whose, a_topic));
					return std::nullopt;
				}
				for (const Form i : topic->infos) {
					const auto* info = c.world.InfoOf(i);
					if (!info) {
						c.Unsure(std::format("the topic {:08X} has a line {:08X} the facts lack", a_topic, i));
						continue;
					}
					if (const auto w = Info(*info, a_seen)) {
						return std::format("the line {:08X} -> {}", i, *w);
					}
				}
				return std::nullopt;
			}

			// What a line (a topic info) runs as it is said: its fragments, as functions of its topic's quest, and the
			// stages of that quest it sets as it begins or ends
			std::optional<std::string> Info(const QuestFacts::Info& a_info, std::set<std::string>& a_seen)
			{
				const auto key = std::format("info {:08X}", a_info.form);
				if (!a_seen.insert(key).second) {
					++c.cuts;
					return std::nullopt;
				}
				if (!Enter()) {
					a_seen.erase(key);
					return std::nullopt;
				}
				const Quest*               quest = a_info.quest ? c.world.QuestOf(a_info.quest) : nullptr;
				std::optional<std::string> why = Fragments(a_info.script, a_info.functions, quest, std::format("the line {:08X}", a_info.form), a_seen);
				if (!why && quest && follow) {
					for (const int st : a_info.stages) {
						if (const auto w = Stage(*quest, st, a_seen)) {
							why = quest->editorId + " " + std::to_string(st) + " -> " + *w;
							break;
						}
					}
				}
				if (!why && a_info.shared) {
					// a shared info's begin and end run as this line's do (+69F5A0, ID 2208465)
					if (const auto* shared = c.world.InfoOf(a_info.shared)) {
						if (const auto w = Info(*shared, a_seen)) {
							why = std::format("the line {:08X} -> {}", shared->form, *w);
						}
					} else {
						c.Unsure(std::format("the line {:08X} says a line {:08X} the facts lack", a_info.form, a_info.shared));
					}
				}
				if (!why && a_info.scene) {
					if (const auto* scene = c.world.SceneOf(a_info.scene)) {
						const bool was = sure;
						sure = false;  // what a scene runs, it runs later, and only as far as the scene gets
						if (const auto w = Scene(*scene, quest, a_seen)) {
							why = "the scene " + Named(*scene) + " -> " + *w;
						}
						sure = was;
					} else {
						c.Unsure(std::format("the line {:08X} starts a scene {:08X} the facts lack", a_info.form, a_info.scene));
					}
				}
				a_seen.erase(key);
				c.Leave();
				return why;
			}

			std::optional<std::string> Stage(const Quest& a_quest, int a_stage, std::set<std::string>& a_seen)
			{
				if (passOf == &a_quest && pass.contains(a_stage)) {
					return std::nullopt;
				}
				const auto key = std::format("{:08X}:{}", a_quest.form, a_stage);
				if (const auto it = stages.find(key); it != stages.end()) {
					return it->second;
				}
				if (once && !Fresh("s " + key)) {
					return std::nullopt;
				}
				if (!a_seen.insert(key).second) {
					++c.cuts;
					return std::nullopt;
				}
				if (!Enter()) {
					a_seen.erase(key);
					return std::nullopt;
				}
				const int cutsBefore = c.cuts;
				// fragments the facts lack: none found here is then no proof of none
				if (!c.world.scriptsBound) {
					c.Unread(std::format("{}'s scripts were not bound yet when the facts were read", Named(a_quest)));
				} else {
					for (const auto& s : a_quest.scripts) {
						if (c.world.unread.contains(s)) {
							c.Unread(std::format("{}'s script {} could not be read", Named(a_quest), s));
							break;
						}
					}
				}
				std::optional<std::string> why;
				if (const auto it = a_quest.fragments.find(a_stage); it != a_quest.fragments.end()) {
					const bool was = sure;
					sure = was && it->second.size() == 1;
					for (const auto* f : it->second) {
						why = Function(*f, {}, &a_quest, a_seen);
						if (why) {
							break;
						}
					}
					sure = was;
				}
				a_seen.erase(key);
				c.Leave();
				if (why || Final(cutsBefore)) {
					stages[key] = why;
				}
				return why;
			}

			std::optional<std::string> Stage(const Quest& a_quest, int a_stage)
			{
				std::set<std::string> seen;
				return Stage(a_quest, a_stage, seen);
			}
		};

		std::optional<std::string> Moves(const Function& f, const Code& a_code, const Args& a_args)
		{
			auto why = MovesDirect(world, f, a_code);
			return why || !world.valuesRead ? why : PlayerCalled(f, a_code, a_args, false);
		}
		std::optional<std::string> Travels(const Function& f, const Code& a_code, const Args& a_args)
		{
			auto why = TravelsDirect(world, f, a_code);
			return why || !world.valuesRead ? why : PlayerCalled(f, a_code, a_args, true);
		}

		// A call known to do no harm however late it is made: it asks, waits, says or plays something, gives the player
		// something, or closes an objective of the stage's own quest. a_mine(variable): that quest. Anything else may.
		bool Harmless(const Function& f, const Instr& i, const Holders& a_holders, const std::function<bool(const std::string&)>& a_mine)
		{
			const auto& a = i.args;
			const auto  any = [](std::string_view a_name, std::initializer_list<std::string_view> a_list) { return std::ranges::any_of(a_list, [&](std::string_view n) { return Is(a_name, n); }); };
			const auto  asks = [](std::string_view a_name) { return StartsWith(a_name, "Get") || StartsWith(a_name, "Is") || StartsWith(a_name, "Has"); };
			if (i.op == Pex::kCallStatic && a.size() > 1) {
				return asks(a[1]) || Is(a[0], "Math") || (Is(a[0], "Utility") && any(a[1], { "Wait", "WaitMenuMode", "WaitGameTime", "RandomInt", "RandomFloat" })) ||
				       (Is(a[0], "Debug") && any(a[1], { "Trace", "TraceSelf", "TraceUser", "TraceConditional", "TraceFunction", "TraceStack", "OpenUserLog", "CloseUserLog", "Notification" })) ||
				       (Is(a[0], "Game") && any(a[1], { "RewardPlayerXP", "GivePlayerCaps" }));
			}
			if (i.op != Pex::kCallMethod || a.size() < 2) {
				return false;
			}
			const auto on = [&](std::string_view a_type) { return Is(TypeOf(f, a[1]).value_or(""), a_type); };
			const auto literal = [&](std::size_t a_at, std::string_view a_value) { return a.size() > a_at && Is(a[a_at], a_value); };
			if (any(a[0], { "SetObjectiveCompleted", "SetObjectiveFailed" })) {
				return a_mine(a[1]) && literal(4, "True");
			}
			if (Is(a[0], "SetObjectiveDisplayed")) {
				return a_mine(a[1]) && literal(4, "False");  // one shown is open again for whoever is past it
			}
			if (any(a[0], { "AddItem", "AddPerk" })) {
				return a_holders.Of(a[1]) == Holders::Who::kPlayer;
			}
			return asks(a[0]) || Is(a[0], "WaitFor3DLoad") || (any(a[0], { "Show", "ShowAsHelpMessage", "UnshowAsHelpMessage" }) && on("Message")) || (any(a[0], { "Play", "PlayAndWait" }) && on("Sound")) ||
			       (any(a[0], { "Add", "Remove" }) && on("MusicType"));
		}

		// What a function's own code does that isn't known to be harmless late (Harmless). The functions it calls and the stages
		// of the same quest it sets are the walk's to read (Goals sets costsOf).
		const Quest* costsOf = nullptr;
		std::optional<std::string> CostsDirect(const Function& f, const Code& a_code, const Args& a_args)
		{
			Holders holders{ f, a_args };
			for (std::size_t n = 0; n < a_code.size(); ++n) {
				const auto& i = *a_code[n];
				const auto& a = i.args;
				const auto  mine = [&](const std::string& a_var) { return Own(a_var) || Owning(a_code, n, a_var) || TargetOf(f, a_code, n, a_var, costsOf) == costsOf; };
				if (i.op == Pex::kPropSet && a.size() > 1 && !Own(a[1])) {
					return "sets " + a[0] + " of " + Bare(a[1]);
				}
				if ((i.op == Pex::kCallMethod || i.op == Pex::kCallStatic || i.op == Pex::kCallParent) && !a.empty()) {
					const bool method = i.op == Pex::kCallMethod && a.size() > 1;
					const auto name = i.op == Pex::kCallStatic && a.size() > 1 ? a[1] : a[0];
					const bool stage = method && Is(name, "SetStage") && mine(a[1]);
					// another quest's script: what it sets of its own quest may start that one
					const auto* whose = method && !Own(a[1]) ? QuestOfScript(CalledOn(f, i)) : nullptr;
					const bool  walked = Ours(f, i) && !(method && (Is(name, "SetStage") || Is(name, "Start"))) && (!whose || whose == costsOf);
					if (!stage && !walked && !Harmless(f, i, holders, mine)) {
						return method ? name + " " + Bare(a[1]) : name;
					}
				}
				holders.Step(f, i, [&](const Instr& at) { return Ours(f, at); });
			}
			return std::nullopt;
		}

		// The calls of a stage's scripts that take something of the player's, move, make or kill somebody, start a scene or a
		// quest, or end one, each once: for a goal of a count, which is set all the same (Goals).
		std::vector<std::string> Harms(const Quest& a_quest, int a_stage)
		{
			std::vector<std::string> harms;
			Walk                     walk{ *this, [&](const Function& f, const Code& a_code, const Args& a_args) -> std::optional<std::string> {
                                          static constexpr std::string_view takes[] = { "RemoveItem", "RemoveAllItems", "RemoveItemByComponent", "RemoveComponents", "UnequipItem", "UnequipItemSlot", "UnequipAll",
                                              "RemovePerk", "RemoveSpell", "RemoveFromFaction" };
                                          static constexpr std::string_view acts[] = { "MoveTo", "TryToMoveTo", "MoveToNode", "MoveToMyEditorLocation", "SnapIntoInteraction", "Kill", "KillSilent", "KillEssential",
                                              "TryToKill", "KillActors", "Start", "ForceStart", "PlaceAtMe", "PlaceActorAtMe", "Stop", "CompleteQuest", "FailAllObjectives", "CompleteAllObjectives" };
                                          const auto named = [](std::string_view a_name, std::span<const std::string_view> a_list) { return std::ranges::any_of(a_list, [&](std::string_view n) { return Is(a_name, n); }); };
                                          Holders    holders{ f, a_args };
                                          for (const auto* i : a_code) {
                                              const auto& a = i->args;
                                              if (i->op == Pex::kCallMethod && a.size() > 1 &&
                                                  ((named(a[0], takes) && holders.Of(a[1]) != Holders::Who::kOther) || (named(a[0], acts) && !(Is(a[0], "Stop") && Is(TypeOf(f, a[1]).value_or(""), "Scene"))))) {
                                                  if (const auto harm = a[0] + " " + Bare(a[1]); std::ranges::find(harms, harm) == harms.end()) {
                                                      harms.push_back(harm);
                                                  }
                                              }
                                              holders.Step(f, *i, [&](const Instr& at) { return Ours(f, at); });
                                          }
                                          return std::nullopt;
                                      } };
			Begin(std::format("{:08X} stage {}, as a goal", a_quest.form, a_stage));
			static_cast<void>(walk.Stage(a_quest, a_stage));
			return harms;
		}

		// What a stage's fragments do to its quest's objectives, and what they lead to.
		struct GoalStage
		{
			int                                stage = 0;
			std::set<int>                      closes, shows;
			std::set<std::string, QuestFacts::CaseLess> asks;      // its quest's own functions it calls, and "stage N" it sets
			std::map<std::string, int, QuestFacts::CaseLess> checks;  // of those functions, the ones that count or ask after several: the stage each sets, or -1
			std::set<int>                      asksAfter;           // stages it asks after itself
			std::set<int>                      leads;               // stages it sets, itself or through a function of its quest's, on whatever condition
			std::map<int, std::vector<std::set<int>>> shownWith;    // by objective, each entry that shows it: the stages that entry sets in every run of it
			bool                               counts = false;      // it adds to something kept
			bool                               all = false;         // it ends every objective, or the quest
		};

		// Whether a function adds to something its script keeps, and the stages and objectives it asks after.
		struct Asked
		{
			bool          counts = false;
			bool          leads = false;  // it sets a stage of its quest
			std::set<int> stages, objectives, sets;
		};
		static Asked AskedBy(const Function& f)
		{
			Asked       out;
			const auto  kept = [&](const std::string& v) { return !f.types.contains(v) && !StartsWith(v, "::temp") && !Is(v, "::nonevar"); };
			std::string sum;  // the last sum, not yet kept
			for (const auto* p : Reachable(f, {})) {
				const auto& i = *p;
				const auto& a = i.args;
				if (a.empty()) {
					continue;
				}
				if (i.op == Pex::kIAdd || i.op == Pex::kFAdd) {
					sum = a[0];
					out.counts = out.counts || kept(a[0]);
				} else if (i.op == Pex::kAssign && a.size() > 1 && !sum.empty() && Is(a[1], sum) && kept(a[0])) {
					out.counts = true;
				} else if (i.op == Pex::kPropSet && !sum.empty()) {
					out.counts = true;
				} else if (i.op == Pex::kCallMethod && a.size() > 3 && Own(a[1])) {
					out.leads = out.leads || Is(a[0], "SetStage") || Is(a[0], "SetCurrentStageID");
					if (const auto n = Int(a[3])) {
						if (Is(a[0], "GetStageDone") || Is(a[0], "IsStageDone")) {
							out.stages.insert(*n);
						} else if (Is(a[0], "IsObjectiveCompleted")) {
							out.objectives.insert(*n);
						} else if (Is(a[0], "SetStage") || Is(a[0], "SetCurrentStageID")) {
							out.sets.insert(*n);
						}
					}
				}
			}
			return out;
		}

		GoalStage ReadGoal(const Quest& a_quest, int a_stage)
		{
			GoalStage  goal{ .stage = a_stage };
			const auto it = a_quest.fragments.find(a_stage);
			if (it == a_quest.fragments.end()) {
				return goal;
			}
			for (const auto* f : it->second) {
				const auto self = AskedBy(*f);
				const auto& every = Sure(*f, {});
				std::set<int> shown, sets;
				goal.counts = goal.counts || self.counts;
				goal.asksAfter.insert(self.stages.begin(), self.stages.end());
				std::set<std::string, QuestFacts::CaseLess> self_as;  // the variables that hold the quest itself, as another of its scripts
				for (const auto* p : Reachable(*f, {})) {
					const auto& a = p->args;
					if ((p->op == Pex::kCast || p->op == Pex::kAssign) && a.size() > 1) {
						if (Own(a[1]) || self_as.contains(a[1])) {
							self_as.insert(a[0]);
						} else {
							self_as.erase(a[0]);
						}
						continue;
					}
					if (a.size() > 2 && (p->op == Pex::kPropGet || p->op == Pex::kCallMethod || p->op == Pex::kCallStatic)) {
						if (p->op != Pex::kCallMethod || !Is(a[1], a[2])) {
							self_as.erase(a[2]);
						}
					}
					if (p->op != Pex::kCallMethod || a.size() < 2 || !(Own(a[1]) || self_as.contains(a[1]))) {
						continue;
					}
					const auto number = a.size() > 3 ? Int(a[3]) : std::nullopt;
					const bool off = a.size() > 4 && Is(a[4], "False");
					if (Is(a[0], "SetObjectiveCompleted") || Is(a[0], "SetObjectiveFailed")) {
						if (number && !off) {
							goal.closes.insert(*number);
						}
					} else if (Is(a[0], "SetObjectiveDisplayed")) {
						if (number) {
							(off ? goal.closes : goal.shows).insert(*number);
							if (!off) {
								shown.insert(*number);
							}
						}
					} else if (Is(a[0], "CompleteAllObjectives") || Is(a[0], "FailAllObjectives") || Is(a[0], "Stop") || Is(a[0], "CompleteQuest")) {
						goal.all = true;
					} else if (Is(a[0], "SetStage") || Is(a[0], "SetCurrentStageID")) {
						if (number) {
							goal.asks.insert(std::format("stage {}", *number));
							goal.leads.insert(*number);
							if (every.contains(p)) {
								sets.insert(*number);
							}
						}
					} else {
						const auto  type = TypeOf(*f, a[1]);
						std::string owner;
						if (const auto* g = type ? Find(*type, a[0], owner) : nullptr; g && !g->code.empty() && !Is(owner, "Quest") && !Is(owner, "Form") && !Is(owner, "ScriptObject")) {
							goal.asks.insert(a[0]);
							const auto asked = AskedBy(*g);
							goal.leads.insert(asked.sets.begin(), asked.sets.end());
							if (asked.leads && (asked.counts || asked.stages.size() > 1 || asked.objectives.size() > 1)) {
								goal.checks[a[0]] = asked.sets.empty() ? -1 : *asked.sets.rbegin();
							}
						}
					}
				}
				for (const int objective : shown) {
					goal.shownWith[objective].push_back(sets);
				}
			}
			return goal;
		}

		// What a stage's scripts do that a goal done late must not: they kill somebody or end the quest, and with a_late also take
		// an item of the player's, or start or end another quest. A scene may start. a_count: the stages a whole count leads to,
		// whose own doings are the count's and not this goal's. everyRun: it is done each time the goal is, so it isn't what a
		// full count does alone. A stage of several entries may run any of them, so nothing of it is told for sure (Walk::Stage).
		struct Does
		{
			std::string what;
			bool        everyRun = false;
		};
		std::vector<Does> HarmsLate(const Quest& a_quest, int a_stage, const std::set<int>& a_count, bool a_late)
		{
			std::vector<Does> does;
			Walk              walk{ *this, nullptr, false, true };
			walk.passOf = &a_quest;
			walk.pass = a_count;
			walk.visitIn = [&](const Function& f, const Code& a_code, const Quest* a_of, const std::function<bool(const Instr*)>& a_sure, const std::function<bool(const Instr*)>&) {
				const auto named = [](std::string_view a_name, std::initializer_list<std::string_view> a_list) { return std::ranges::any_of(a_list, [&](std::string_view n) { return Is(a_name, n); }); };
				Holders    holders{ f, {} };
				for (std::size_t n = 0; n < a_code.size(); ++n) {
					const auto& i = *a_code[n];
					const auto& a = i.args;
					if (i.op == Pex::kCallMethod && a.size() > 1) {
						const bool ends = named(a[0], { "Stop", "CompleteQuest" });
						const bool starts = named(a[0], { "Start", "SendStoryEvent", "SendStoryEventAndWait" });
						const bool scene = (ends || starts) && Is(TypeOf(f, a[1]).value_or(""), "Scene");
						const bool mine = ends && (((Own(a[1]) || Owning(a_code, n, a[1])) && a_of == &a_quest) || TargetOf(f, a_code, n, a[1], a_of) == &a_quest);
						const bool kills = named(a[0], { "Kill", "KillSilent", "KillEssential", "KillAll", "KillActors", "TryToKill" });
						const bool takes = named(a[0], { "RemoveItem", "RemoveAllItems", "RemoveItemByComponent", "RemoveComponents" }) && holders.Of(a[1]) != Holders::Who::kOther;
						if (kills || mine || (a_late && (takes || ((ends || starts) && !scene)))) {
							const auto what = a[0] + " " + Bare(a[1]);
							const auto it = std::ranges::find(does, what, &Does::what);
							const bool every = a_sure(&i);
							if (it == does.end()) {
								does.push_back({ what, every });
							} else {
								it->everyRun = it->everyRun || every;
							}
						}
					}
					holders.Step(f, i, [&](const Instr& at) { return Ours(f, at); });
				}
			};
			Begin(std::format("{:08X} stage {}, done late", a_quest.form, a_stage));
			static_cast<void>(walk.Stage(a_quest, a_stage));
			return does;
		}

		Walk costs{ *this, [this](const Function& f, const Code& c, const Args& a) { return CostsDirect(f, c, a); }, true };
		Walk moves{ *this, [this](const Function& f, const Code& c, const Args& a) { return Moves(f, c, a); }, true };
		Walk travels{ *this, [this](const Function& f, const Code& c, const Args& a) { return Travels(f, c, a); }, true };
		Walk ownTravels{ .c = *this, .direct = [this](const Function& f, const Code& c, const Args& a) { return Travels(f, c, a); }, .follow = false };  // a scene's or a line's own: through no stage and no other scene
		Walk breaks{ .c = *this, .direct = [](const Function&, const Code& c, const Args&) { return BreaksDirect(c); }, .follow = false };
		Walk hostile{ *this, [](const Function&, const Code& c, const Args&) { return HostileDirect(c); } };
		Walk hostileInScenes{ *this, [](const Function&, const Code& c, const Args&) { return HostileDirect(c); }, true };  // asked when the first finds none: questscan's follows no scene

		// Verdict::breaks and what goes with it. A walk of its own, after the verdict: what it can't follow says nothing of the
		// rest, and leaves the stage as one that breaks nothing, as before.
		void Breaks(const Quest& a_quest, int a_stage, Verdict& a_verdict)
		{
			const auto kept = std::exchange(log, {});
			Begin({});
			a_verdict.breaks = breaks.Stage(a_quest, a_stage);
			log = kept;
			const auto it = a_quest.fragments.find(a_stage);
			if (!a_verdict.breaks || it == a_quest.fragments.end()) {
				return;
			}
			for (const auto* f : it->second) {
				const auto& every = Sure(*f, {});
				for (const auto* i : Reachable(*f, {})) {
					const auto& a = i->args;
					if (i->op != Pex::kCallMethod || a.size() < 4 || !Own(a[1])) {
						continue;
					}
					const bool done = Is(a[0], "SetObjectiveCompleted"), shown = Is(a[0], "SetObjectiveDisplayed");
					if (!done && !shown && !Is(a[0], "SetObjectiveFailed")) {
						continue;
					}
					// an entry of several has conditions of its own, which the facts don't hold
					const auto objective = Int(a[3]);
					if ((done || shown) && objective && *objective >= 0 && (a.size() < 5 || Is(a[4], "True")) && every.contains(i) && it->second.size() == 1) {
						a_verdict.objectives.push_back({ *objective, done });
					} else {
						a_verdict.untold.push_back(objective.value_or(-1));
					}
				}
			}
		}

		// SafeScan.StageHostileAll: every way a stage makes the player a faction's enemy, as deep as the walk goes
		std::vector<Call> HostileAll(const Quest& a_quest, int a_stage)
		{
			std::vector<Call>                                  calls;
			std::map<std::string, std::size_t, QuestFacts::CaseLess> seen;
			Walk                                               walk{ *this, nullptr, false, true };
			walk.visitIn = [&](const QuestFacts::Function& f, const Code& code, const Quest* q, const std::function<bool(const Instr*)>& sure, const std::function<bool(const Instr*)>& sureHere) {
				for (const auto& [effect, at] : HostileCalls(code)) {
					const auto key = effect + "@" + (q ? std::format("{:08X}", q->form) : std::string{});
					auto       it = seen.find(key);
					if (it == seen.end()) {
						it = seen.emplace(key, calls.size()).first;
						calls.push_back(Call{ effect, f.script + "." + f.name, q });
					}
					auto& call = calls[it->second];
					if (sure(at) && !call.sure) {
						call.sure = true;
						call.where = f.script + "." + f.name;
					}
					if (sureHere(at)) {
						call.sureIn.insert(f.script + "." + f.name);
					}
				}
			};
			walk.Stage(a_quest, a_stage);
			return calls;
		}

		// HostileScan.Prop: a property's forms by its name, its name without a leading p, or with one. None, and the verdict
		// unsure, where two of the quest's scripts hold different forms under it (QuestReading::Hold).
		const std::vector<Form>* PropOf(const Quest& q, const std::string& a_name)
		{
			std::vector<std::string> names{ a_name };
			if (a_name.size() > 1 && (a_name[0] == 'p' || a_name[0] == 'P')) {
				names.push_back(a_name.substr(1));
			}
			names.push_back("p" + a_name);
			for (const auto& name : names) {
				if (const auto it = q.properties.find(name); it != q.properties.end()) {
					return &it->second;
				}
				if (q.split.contains(name)) {
					Unsure(std::format("{} is held by two scripts of {} with different forms", name, q.editorId));
					return nullptr;
				}
			}
			return nullptr;
		}

		std::optional<Form> Faction(const std::string& a_name) const
		{
			if (const auto it = world.factions.find(a_name); it != world.factions.end()) {
				return it->second;
			}
			if (a_name.size() > 1 && (a_name[0] == 'p' || a_name[0] == 'P')) {
				if (const auto it = world.factions.find(std::string_view{ a_name }.substr(1)); it != world.factions.end()) {
					return it->second;
				}
			}
			return std::nullopt;
		}

		// HostileScan.CallArguments: the factions the fragment that calls the chain's first script function passes it
		std::vector<Form> CallArguments(const std::vector<std::string>& a_hops, const Quest& a_quest, int a_stage)
		{
			std::vector<Form>          result;
			const Quest*               caller = &a_quest;
			int                        callerStage = a_stage;
			std::optional<std::string> fn;
			for (std::size_t k = 0; k + 1 < a_hops.size(); ++k) {
				const auto parts = Split(a_hops[k], " ");
				if (parts.size() == 1) {
					if (const auto s = Int(parts[0])) {
						callerStage = *s;
						continue;
					}
				}
				const auto* q = parts.size() == 2 ? world.QuestByEditorId(parts[0]) : nullptr;
				if (q) {
					if (const auto s = Int(parts[1])) {
						caller = q;
						callerStage = *s;
						continue;
					}
				}
				if (const auto dot = a_hops[k].rfind('.'); dot != std::string::npos) {
					fn = a_hops[k].substr(dot + 1);
					break;
				}
			}
			if (!fn) {
				return result;
			}
			const auto list = caller->fragments.find(callerStage);
			if (list == caller->fragments.end()) {
				return result;
			}
			for (const auto* f : list->second) {
				for (const auto& i : f->code) {
					const auto&  a = i.args;
					std::size_t first;
					if (i.op == Pex::kCallMethod && !a.empty() && Is(a[0], *fn)) {
						first = 3;
					} else if (i.op == Pex::kCallParent && !a.empty() && Is(a[0], *fn)) {
						first = 2;
					} else if (i.op == Pex::kCallStatic && a.size() > 1 && Is(a[1], *fn)) {
						first = 3;
					} else {
						continue;
					}
					for (std::size_t k = first; k < a.size(); ++k) {
						const auto  n = Bare(a[k]);
						const auto* ids = PropOf(*caller, n);
						Form        id;
						if (ids && !ids->empty()) {
							id = ids->front();
						} else if (const auto named = Faction(n)) {
							id = *named;
						} else {
							continue;
						}
						if (!world.factionForms.contains(id)) {
							continue;  // a property that is no faction (the quest, a message)
						}
						if (std::ranges::find(result, id) == result.end()) {
							result.push_back(id);
						}
					}
				}
			}
			return result;
		}

		static HostileCall CallOf(std::string_view a_effect)
		{
			return StartsWith(a_effect, "SetPlayerEnemy") ? HostileCall::kSetPlayerEnemy : StartsWith(a_effect, "AddToFaction") ? HostileCall::kAddToFaction : HostileCall::kSetEnemy;
		}

		// FactScan.HostileRows: HostileScan's rows for a stage with no hand input
		std::vector<HostileRow> Hostile(const Quest& a_quest, int a_stage, std::optional<std::string>& a_chain)
		{
			std::vector<HostileRow> rows;
			a_chain = hostile.Stage(a_quest, a_stage);
			if (!a_chain && world.valuesRead) {
				a_chain = hostileInScenes.Stage(a_quest, a_stage);
			}
			if (!a_chain) {
				return rows;
			}
			const auto  hops = Split(*a_chain, " -> ");
			const auto  effect = Effect(hops.back());
			const auto  name = HostileFaction(*a_chain);
			const auto* owner = &a_quest;
			for (std::size_t k = hops.size() - 1; k-- > 0;) {
				const auto parts = Split(hops[k], " ");
				if (const auto* q = parts.size() == 2 ? world.QuestByEditorId(parts[0]) : nullptr) {
					owner = q;
					break;
				}
			}
			const std::vector<Form>* ids = nullptr;
			if (name) {
				ids = PropOf(*owner, *name);
				if (!ids) {
					ids = PropOf(a_quest, *name);
				}
			}
			auto all = HostileAll(a_quest, a_stage);
			// the faction is a property of the quest whose script makes the call, which may be another quest than the ones whose
			// stages the chain names (a stage that calls into another quest's script). questscan doesn't look there, so with the
			// game's facts only
			if (name && world.valuesRead) {
				const auto at = std::ranges::find_if(all, [&](const Call& c) { return c.quest && Is(c.effect, effect) && PropOf(*c.quest, *name); });
				if (at != all.end() && !PropOf(*at->quest, *name)->empty()) {
					ids = PropOf(*at->quest, *name);
				}
			}
			std::vector<Form> found;
			auto              how = HostileHow::kProperty;
			if (ids && !ids->empty()) {
				found.push_back(ids->front());
			} else if (const auto named = name ? Faction(*name) : std::nullopt) {
				found.push_back(*named);
				how = HostileHow::kEditorId;
			} else if (const auto passed = CallArguments(hops, a_quest, a_stage); passed.size() == 1) {
				found.push_back(passed.front());
				how = HostileHow::kArgument;
			}
			for (const auto id : found) {
				rows.push_back({ id, CallOf(effect), how });
			}
			std::set<Form> emitted(found.begin(), found.end());
			const Call* firstCall = nullptr;
			if (!found.empty()) {
				const auto it = std::ranges::find_if(all, [&](const Call& c) { return Is(c.effect, effect); });
				firstCall = it == all.end() ? nullptr : &*it;
				rows.front().sure = firstCall && firstCall->sure;
			}
			std::vector<const Call*> ordered;
			for (const auto& c : all) {
				ordered.push_back(&c);
			}
			std::ranges::stable_sort(ordered, {}, [](const Call* c) { return c->sure ? 0 : 1; });
			for (const auto* c : ordered) {
				if (Is(c->effect, effect) || StartsWith(c->effect, "AddToFaction")) {
					continue;
				}
				const auto other = HostileFaction("x: " + c->effect);
				if (other && StartsWith(*other, "temp") && std::all_of(other->begin() + 4, other->end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
					continue;  // a faction a function takes out of an array by a number: the kicking faction again
				}
				if (!other) {
					continue;
				}
				const std::vector<Form>* oids = c->quest ? PropOf(*c->quest, *other) : nullptr;
				if (!oids) {
					oids = PropOf(*owner, *other);
				}
				if (!oids) {
					oids = PropOf(a_quest, *other);
				}
				Form oid;
				if (oids && !oids->empty()) {
					oid = oids->front();
				} else if (const auto named = Faction(*other)) {
					oid = *named;
				} else {
					continue;
				}
				if (!world.factionForms.contains(oid) || emitted.contains(oid)) {
					continue;
				}
				const bool withFirst = !c->sure && firstCall &&
				                       std::ranges::any_of(firstCall->sureIn, [&](const std::string& s) { return c->sureIn.contains(s); });
				if (!c->sure && !withFirst) {
					continue;
				}
				emitted.insert(oid);
				rows.push_back({ oid, CallOf(c->effect), withFirst ? HostileHow::kWithFirst : HostileHow::kAsWell, c->sure });
			}
			return rows;
		}

		// A new verdict's walk: nothing entered or read yet
		void Begin(std::string a_subject)
		{
			subject = std::move(a_subject);
			steps = 0;
			work = 0;
			depth = 0;
			deepest = 0;
			stopped.reset();
			unsure.reset();
			unread.reset();
		}

		void Finish(Verdict& a_verdict) const
		{
			a_verdict.unknown = stopped || unsure;
			a_verdict.why = stopped ? "the walk stopped at " + *stopped : unsure.value_or("");
			a_verdict.steps = steps;
			a_verdict.work = work;
			a_verdict.depth = deepest;
		}

		static void AddSet(Talk& a_talk, Form a_quest, int a_stage)
		{
			if (a_stage >= 0 && std::ranges::find(a_talk.sets, std::pair{ a_quest, a_stage }) == a_talk.sets.end()) {
				a_talk.sets.emplace_back(a_quest, a_stage);
			}
		}

		// The stages a scene's or a line's fragments set themselves: each SetStage they make, and the functions they call
		// make, on their quest (GetOwningQuest(), kmyQuest, self) or a quest named by a variable, with the stage it names.
		// Not the stages those set in turn: a stage's own verdict says what it does. One whose quest or stage is no literal
		// it can name makes a_talk unnamed.
		void SetsOf(const std::string& a_script, const std::vector<std::string>& a_functions, const Quest* a_quest, const std::string& a_whose, Talk& a_talk)
		{
			Walk walk{ *this, nullptr, false, true };
			walk.follow = false;
			walk.visitIn = [&](const Function& f, const Code& code, const Quest* q, const std::function<bool(const Instr*)>&, const std::function<bool(const Instr*)>&) {
				for (std::size_t k = 0; k < code.size(); ++k) {
					const auto& i = *code[k];
					const auto& a = i.args;
					if (i.op != Pex::kCallMethod || a.size() < 2 || !SetsStage(a[0])) {
						continue;
					}
					const Quest* target = Own(a[1]) || Owning(code, k, a[1]) ? q : TargetOf(f, code, k, a[1], q);
					std::optional<int> stage;
					if (a.size() > 3) {
						stage = Int(a[3]);
					}
					if (!target || !stage) {
						a_talk.unnamed = true;
						continue;
					}
					AddSet(a_talk, target->form, *stage);
				}
			};
			std::set<std::string> seen;
			walk.Fragments(a_script, a_functions, a_quest, a_whose, seen);
		}
	};

	Classifier::Classifier(const QuestFacts::World& a_world, Log a_log) :
		_impl(std::make_unique<Impl>(a_world, std::move(a_log)))
	{}

	Classifier::~Classifier() = default;

	Verdict Classifier::Judge(Form a_quest, int a_stage)
	{
		Verdict     verdict;
		const auto* quest = _impl->world.QuestOf(a_quest);
		if (!quest) {
			return verdict;
		}
		auto& c = *_impl;
		c.Begin(std::format("{:08X} stage {}", a_quest, a_stage));
		verdict.leftOut = a_stage == 0 && std::ranges::find(quest->startup, 0) == quest->startup.end();
		verdict.moves = _impl->moves.Stage(*quest, a_stage);
		verdict.travels = c.travels.Stage(*quest, a_stage);
		if (!verdict.moves && c.world.valuesRead) {
			verdict.moves = verdict.travels;  // a script's fast travel, which questscan's walk doesn't know
		}
		double seconds = 0;
		if (const auto it = quest->fragments.find(a_stage); it != quest->fragments.end()) {
			for (const auto* f : it->second) {
				seconds += Waits(*f);
			}
		}
		verdict.wait = Tenths(seconds);
		verdict.hostile = _impl->Hostile(*quest, a_stage, verdict.hostileChain);
		c.Finish(verdict);
		c.Breaks(*quest, a_stage, verdict);
		return verdict;
	}

	std::set<Form> Classifier::Starts(Form a_quest, int a_stage)
	{
		std::set<Form> starts;
		auto&          c = *_impl;
		const auto*    quest = c.world.QuestOf(a_quest);
		if (!quest || !quest->fragments.contains(a_stage)) {
			return starts;
		}
		std::vector<const Function*> todo = quest->fragments.at(a_stage);
		std::set<const Function*>    seen{ todo.begin(), todo.end() };
		while (!todo.empty() && seen.size() < 256) {
			const auto& f = *todo.back();
			todo.pop_back();
			const auto code = Reachable(f, {});
			for (std::size_t n = 0; n < code.size(); ++n) {
				const auto& i = *code[n];
				const auto& a = i.args;
				if ((i.op != Pex::kCallMethod && i.op != Pex::kCallParent) || a.empty() || (i.op == Pex::kCallMethod && a.size() < 2)) {
					continue;
				}
				const bool own = i.op == Pex::kCallParent || Own(a[1]) || Owning(code, n, a[1]);
				if (!own) {
					if (Is(a[0], "SetStage") || Is(a[0], "SetCurrentStageID") || Is(a[0], "Start")) {
						if (const auto* target = c.TargetOf(f, code, n, a[1], quest); target && target->form != a_quest) {
							starts.insert(target->form);
						}
					}
					continue;
				}
				const auto* script = i.op == Pex::kCallParent ? c.world.ScriptOf(f.script) : nullptr;
				const auto  type = i.op == Pex::kCallParent ? (script ? std::optional<std::string>{ script->parent } : std::nullopt) : c.TypeOf(f, a[1]);
				std::string owner;
				if (const auto* g = type ? c.Find(*type, a[0], owner) : nullptr; g && seen.insert(g).second) {
					todo.push_back(g);
				}
			}
		}
		return starts;
	}

	std::vector<Goal> Classifier::Goals(Form a_quest, std::vector<int> a_stages, std::vector<NoGoal>* a_dropped, std::vector<NoGoal>* a_harms)
	{
		std::vector<Goal> goals;
		const auto        drop = [&](int a_stage, std::string a_why) {
            if (a_dropped) {
                a_dropped->push_back({ a_stage, std::move(a_why) });
            }
		};
		auto&             c = *_impl;
		const auto*       quest = c.world.QuestOf(a_quest);
		if (!quest) {
			return goals;
		}
		std::ranges::sort(a_stages);
		a_stages.erase(std::ranges::unique(a_stages).begin(), a_stages.end());
		c.costsOf = quest;  // what is remembered of a function goes by whose stage calls it
		c.costs.funcs.clear();
		c.costs.stages.clear();
		std::vector<Impl::GoalStage> all;
		for (const int stage : a_stages) {
			all.push_back(c.ReadGoal(*quest, stage));
		}
		const auto within = [](const std::set<int>& a_inner, const std::set<int>& a_outer) { return std::ranges::includes(a_outer, a_inner); };
		const auto apart = [](const auto& a, const auto& b) { return std::ranges::none_of(a, [&](const auto& x) { return b.contains(x); }); };
		const auto stays = [&](const Impl::GoalStage& g) { return !g.all && std::ranges::find(quest->startup, g.stage) == quest->startup.end(); };
		const auto goes = [&](const Impl::GoalStage& g) { return stays(g) && g.shows.empty(); };
		// The stages a quest is past by its own order when a_objective is shown, if that is only ever after a_closes: each stage
		// that shows it is a higher one, or the same entry of that stage sets a higher one in every run. AR_RQ02 shows its 10 at
		// 100 and closes it at 40. A stage's entries have conditions of their own, so what another entry sets says nothing:
		// AR_SQ02 420 shows an objective by one entry and sets 440 by another, and never both. Empty if any entry shows it with
		// no higher stage: a_closes then has a usual place, and late it would open again what the player is past (AR_MQ203 70,
		// its objective shown by 60 and once more by 75).
		// Those that set the one that shows it come before a_closes too, on whatever condition: DLC06MQ03's 150 sets 145,
		// which shows 60, and 110 closes it.
		const auto shownAfter = [&](int a_objective, int a_closes) {
			std::set<int>    after;
			std::vector<int> todo;
			for (const auto& shower : all) {
				const auto entries = shower.shownWith.find(a_objective);
				if (entries == shower.shownWith.end()) {
					continue;
				}
				for (const auto& sets : entries->second) {
					std::set<int> with{ shower.stage };
					with.insert(sets.begin(), sets.end());
					with.erase(a_closes);
					if (with.empty() || *with.rbegin() < a_closes) {
						return std::set<int>{};
					}
					after.insert(with.begin(), with.end());
				}
				todo.push_back(shower.stage);
			}
			std::set<int> seen(todo.begin(), todo.end());
			while (!todo.empty()) {
				const int set = todo.back();
				todo.pop_back();
				for (const auto& setter : all) {
					if (setter.stage != a_closes && setter.leads.contains(set) && seen.insert(setter.stage).second) {
						after.insert(setter.stage);
						todo.push_back(setter.stage);
					}
				}
			}
			std::erase_if(after, [&](int s) { return s <= a_closes; });
			return after;
		};
		// The highest stage the quest can be at then: what those set in turn, but through a_closes, counts too.
		const auto reaches = [&](const std::set<int>& a_after, int a_closes) {
			std::set<int>    seen = a_after;
			std::vector<int> todo(a_after.begin(), a_after.end());
			while (!todo.empty()) {
				const auto it = std::ranges::find(all, todo.back(), &Impl::GoalStage::stage);
				todo.pop_back();
				for (const int next : it == all.end() ? std::set<int>{} : it->leads) {
					if (next != a_closes && seen.insert(next).second) {
						todo.push_back(next);
					}
				}
			}
			return *seen.rbegin();
		};
		const auto told = [](const std::vector<Impl::Does>& a_does) {
			std::string text;
			for (const auto& d : a_does) {
				text += std::format("{}{}", text.empty() ? "" : ", ", d.what);
			}
			return text;
		};
		// a_goal by its quest's own order: true if it is dealt with, as a goal or as one refused for what it does.
		const auto ownOrder = [&](const Impl::GoalStage& a_goal) {
			bool found = false;
			if (!stays(a_goal)) {
				return found;
			}
			for (const int objective : a_goal.closes) {
				const auto after = shownAfter(objective, a_goal.stage);
				if (after.empty()) {
					continue;
				}
				if (!found) {
					found = true;
					const auto harms = c.HarmsLate(*quest, a_goal.stage, {}, true);
					if (!harms.empty()) {
						drop(a_goal.stage, "late by its quest's own order, but it does " + told(harms));
						break;
					}
					// What wasn't read may do any of it. A script that was read, but for a value it can't tell, stays: the walk has logged it.
					if (c.stopped || c.unread) {
						drop(a_goal.stage, "late by its quest's own order, but it can't be read in full: " + (c.stopped ? *c.stopped : *c.unread));
						break;
					}
				}
				goals.push_back({ a_goal.stage, objective, reaches(after, a_goal.stage), GoalRule::kOwnOrder, { after.begin(), after.end() } });
			}
			return found;
		};
		for (const auto& goal : all) {
			if (!goes(goal)) {
				ownOrder(goal);
				continue;
			}
			bool          counted = false;
			int           next = -1;
			std::set<int> count;  // the stages the whole count leads to
			for (const auto& other : all) {
				bool with = false;
				// two stages that close one objective are two ways it can end, not two goals
				if (other.stage <= goal.stage || !stays(other) || !apart(goal.closes, other.closes)) {
					continue;
				}
				const bool mutual = goal.asksAfter.contains(other.stage) && other.asksAfter.contains(goal.stage);
				if (!other.shows.empty() && !mutual) {
					continue;  // the higher one is a step on, unless it asks after this one (DLC06E01's 500 after its 400)
				}
				// shown together, closed apart, and asking the same thing next (GoalScan)
				if (!goal.closes.empty() && !other.closes.empty() && !apart(goal.asks, other.asks) &&
					std::ranges::any_of(all, [&](const Impl::GoalStage& s) { return s.shows.size() > 1 && within(goal.closes, s.shows) && within(other.closes, s.shows); })) {
					counted = with = true;
				}
				// one count, or one check of several
				for (const auto& [check, sets] : goal.checks) {
					if (other.checks.contains(check)) {
						counted = with = true;
						next = (std::max)(next, sets);
					}
				}
				// each asks after the other, or both count, and both set the same stage
				if ((goal.counts && other.counts) || mutual) {
					for (const int stage : a_stages) {
						const auto ask = std::format("stage {}", stage);
						if (stage != goal.stage && stage != other.stage && goal.asks.contains(ask) && other.asks.contains(ask)) {
							counted = with = true;
							next = (std::max)(next, stage);
						}
					}
				}
				if (with) {
					std::ranges::set_intersection(goal.leads, other.leads, std::inserter(count, count.end()));
				}
			}
			if (counted) {
				// One that kills somebody or ends the quest by itself is refused. What only a full count does belongs to the
				// count, and what can't be told apart stays: a goal left out blocks the quest for certain.
				auto harms = c.HarmsLate(*quest, goal.stage, count, false);
				std::vector<Impl::Does> by;
				std::ranges::copy_if(harms, std::back_inserter(by), &Impl::Does::everyRun);
				if (!by.empty()) {
					drop(goal.stage, "one of a count, but by itself it does " + told(by));
					continue;
				}
			}
			if (counted && a_harms) {
				for (auto& harm : c.Harms(*quest, goal.stage)) {
					a_harms->push_back({ goal.stage, std::move(harm) });
				}
			}
			if (counted && goal.closes.empty() && next > goal.stage) {
				goals.push_back({ goal.stage, -1, next, GoalRule::kCounted });
			}
			if (goal.closes.empty()) {
				continue;
			}
			if (!counted) {
				const auto verdict = Judge(a_quest, goal.stage);
				if (verdict.unknown || verdict.moves || verdict.travels || verdict.hostileChain || !verdict.hostile.empty()) {
					if (ownOrder(goal)) {
						continue;
					}
					drop(goal.stage, verdict.unknown ? "it can't be read in full" : "it moves the player or turns somebody on them");
					continue;
				}
				c.Begin(std::format("{:08X} stage {}, done late", a_quest, goal.stage));
				if (const auto why = c.costs.Stage(*quest, goal.stage); why || c.stopped || c.unsure) {
					if (ownOrder(goal)) {
						continue;
					}
					drop(goal.stage, why ? *why : "it can't be read in full");
					continue;
				}
			}
			for (const int objective : goal.closes) {
				goals.push_back({ goal.stage, objective, -1, counted ? GoalRule::kCounted : GoalRule::kHarmless });
			}
		}
		return goals;
	}

	Talk Classifier::JudgeScene(Form a_scene)
	{
		Talk        talk;
		auto&       c = *_impl;
		const auto* scene = c.world.SceneOf(a_scene);
		if (!scene) {
			return talk;
		}
		c.Begin("the scene " + Named(*scene));
		std::set<std::string> seen;
		talk.effects.moves = c.moves.Scene(*scene, nullptr, seen);
		seen.clear();
		talk.effects.hostileChain = c.hostile.Scene(*scene, nullptr, seen);
		const Quest* quest = scene->quest ? c.world.QuestOf(scene->quest) : nullptr;
		if (quest) {
			for (const int st : scene->stages) {
				c.AddSet(talk, quest->form, st);
			}
		} else if (!scene->stages.empty()) {
			talk.unnamed = true;  // stages of no quest
		}
		c.SetsOf(scene->script, scene->functions, quest, "the scene " + Named(*scene), talk);
		seen.clear();
		talk.travels = c.ownTravels.Fragments(scene->script, scene->functions, quest, "the scene " + Named(*scene), seen);
		c.Finish(talk.effects);
		return talk;
	}

	Talk Classifier::JudgeLine(Form a_info)
	{
		Talk        talk;
		auto&       c = *_impl;
		const auto* info = c.world.InfoOf(a_info);
		if (!info) {
			return talk;
		}
		const auto whose = std::format("the line {:08X}", a_info);
		c.Begin(whose);
		std::set<std::string> seen;
		talk.effects.moves = c.moves.Info(*info, seen);
		seen.clear();
		talk.effects.hostileChain = c.hostile.Info(*info, seen);
		// the line, and the shared line whose responses it says: that one's begin and end run too (+69F5A0, ID 2208465)
		for (const auto* line = info; line; line = line != info || !info->shared ? nullptr : c.world.InfoOf(info->shared)) {
			const Quest* quest = line->quest ? c.world.QuestOf(line->quest) : nullptr;
			if (quest) {
				for (const int st : line->stages) {
					c.AddSet(talk, quest->form, st);
				}
			} else if (!line->stages.empty()) {
				talk.unnamed = true;  // stages of no quest
			}
			c.SetsOf(line->script, line->functions, quest, std::format("the line {:08X}", line->form), talk);
			if (!talk.travels) {
				seen.clear();
				talk.travels = c.ownTravels.Fragments(line->script, line->functions, quest, std::format("the line {:08X}", line->form), seen);
			}
		}
		c.Finish(talk.effects);
		return talk;
	}

	std::string_view CallName(HostileCall a_call)
	{
		switch (a_call) {
		case HostileCall::kSetPlayerEnemy:
			return "kSetPlayerEnemy";
		case HostileCall::kAddToFaction:
			return "kAddToFaction";
		default:
			return "kSetEnemy";
		}
	}

	std::string_view HowName(HostileHow a_how)
	{
		switch (a_how) {
		case HostileHow::kEditorId:
			return "edid";
		case HostileHow::kArgument:
			return "argument";
		case HostileHow::kWithFirst:
			return "with-first";
		case HostileHow::kAsWell:
			return "as-well";
		default:
			return "property";
		}
	}

	std::string RowText(const HostileRow& a_row) { return std::format("{:08X} {} {}", a_row.faction, CallName(a_row.call), HowName(a_row.how)); }

	namespace Inspect
	{
		std::vector<std::optional<std::vector<int>>> Flow(const QuestFacts::Function& a_function) { return QuestClassifier::Flow(a_function, {}); }

		std::vector<int> Sure(const QuestFacts::Function& a_function)
		{
			std::vector<int> list;
			for (const auto* at : SureOf(a_function, QuestClassifier::Flow(a_function, {}))) {
				list.push_back(static_cast<int>(at - a_function.code.data()));
			}
			std::ranges::sort(list);
			return list;
		}
	}
}
