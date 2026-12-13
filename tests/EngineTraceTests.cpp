// The engine trace (src/trace, docs/ENGINE-TRACE.md): its probe table, the stubs' machine code (built, then run on this
// machine against functions written here as bytes), the counters, the ring, the filter, the dump's lines and the order
// checks a rig plan asks for.

#include "Test.h"
#include "SourceTree.h"

#include "trace/Mark.h"
#include "trace/Probes.h"
#include "trace/Record.h"
#include "trace/Stub.h"

#include <cctype>
#include <tuple>

#if defined(_WIN32) && defined(_M_X64)
#	include <Windows.h>
#	undef ERROR
#endif

namespace
{
	using Trace::Probes::COUNT;
	using Trace::Probes::Kind;
	using Trace::Probes::PROBES;

	std::uint16_t Index(std::string_view a_name)
	{
		const auto i = Trace::Probes::Find(a_name);
		REQUIRE(i < COUNT);
		return static_cast<std::uint16_t>(i);
	}
}

TEST("EngineTrace: every probe has a name of its own, and what it patches is described whole")
{
	std::set<std::string_view>                          names;
	std::set<std::tuple<Kind, std::uint32_t, std::uint32_t>> places;
	std::set<std::uint32_t>                             marks;
	for (const auto& p : PROBES) {
		CHECK(!p.name.empty());
		CHECK(std::ranges::all_of(p.name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }));
		CHECK(names.insert(p.name).second);
		CHECK(!p.what.empty());
		switch (p.kind) {
		case Kind::kEntry:
			// A rel32 jump's five bytes at least, and whole instructions only: the table names each one in its comment.
			CHECK(p.movedSize >= Trace::Stub::JUMP_SIZE);
			CHECK(p.movedSize <= Trace::Probes::MAX_MOVED);
			CHECK(p.ripDisp == 0 || p.ripDisp + 4 <= p.movedSize);
			CHECK(p.id != 0 && p.rva != 0 && p.at == 0 && p.target == 0);
			break;
		case Kind::kCall:
			CHECK(p.id != 0 && p.at != 0 && p.target != 0 && p.movedSize == 0);
			break;
		case Kind::kSlot:
			CHECK(p.id != 0 && p.target != 0 && p.movedSize == 0);
			break;
		case Kind::kMark:
			CHECK(p.id == 0 && p.movedSize == 0);
			CHECK(marks.insert(static_cast<std::uint32_t>(p.mark)).second);
			CHECK(Trace::Probes::FindMark(static_cast<std::uint32_t>(p.mark)) < COUNT);
			break;
		}
		if (p.kind != Kind::kMark) {
			CHECK(places.insert({ p.kind, p.id, p.at }).second);
		}
		// Only an actor's tag can be filtered by actor.
		if (p.actor && p.kind != Kind::kMark) {
			CHECK(p.tag.as == Trace::Probes::As::kForm);
		}
	}
	CHECK(Trace::Probes::FindMark(0) == COUNT);
	CHECK(Trace::Probes::Find("no such probe") == COUNT);
}

TEST("EngineTrace: every probe's ID is spelled out in Trace.cpp as a REL::ID with its +RVA, for the address checks")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto source = SourceTree::Read(*root / "src" / "trace" / "Trace.cpp");
	REQUIRE(!source.empty());
	for (const auto& p : PROBES) {
		if (p.kind == Kind::kMark) {
			continue;
		}
		const auto id = std::format("REL::ID{{ {} }},", p.id);
		const auto at = source.find(id);
		if (at == std::string::npos) {
			Test::Fail(__FILE__, __LINE__, std::string{ p.name } + ": " + id + " is not in Trace.cpp");
			continue;
		}
		const auto line = source.substr(at, source.find('\n', at) - at);
		const auto rva = std::format("+{:X}", p.kind == Kind::kCall ? p.rva - p.at : p.rva);
		if (line.find(rva) == std::string::npos) {
			Test::Fail(__FILE__, __LINE__, std::string{ p.name } + ": its REL::ID line does not name " + rva);
		}
	}
}

TEST("EngineTrace: a stub records, then goes on to where it was built to, with the moved instructions between")
{
	constexpr std::array<std::uint8_t, 5> moved{ 0x48, 0x89, 0x5C, 0x24, 0x08 };
	constexpr std::uintptr_t              on = 0x1122334455667788, record = 0x0102030405060708, next = 0x7FF612345678;
	const auto                            code = Trace::Stub::Build(7, on, record, moved, next);
	REQUIRE(code);
	REQUIRE(code->size <= Trace::Stub::SIZE);
	const auto bytes = code->View();
	// The flag's address and the recorder's are in it as immediates; the probe's number is the ecx it passes.
	std::uint64_t imm = 0;
	std::memcpy(&imm, bytes.data() + 3, 8);
	CHECK(imm == on);
	CHECK(std::ranges::search(bytes, std::array<std::uint8_t, 5>{ 0xB9, 7, 0, 0, 0 }).size() == 5);
	// The je skips to the moved bytes, which come right before the 14-byte jump on.
	std::int32_t skip = 0;
	std::memcpy(&skip, bytes.data() + 17, 4);
	const auto movedAt = bytes.size() - 14 - moved.size();
	CHECK(21 + static_cast<std::size_t>(skip) == movedAt);
	CHECK(std::ranges::equal(bytes.subspan(movedAt, moved.size()), moved));
	CHECK(std::ranges::equal(bytes.subspan(bytes.size() - 14, 6), std::array<std::uint8_t, 6>{ 0xFF, 0x25, 0, 0, 0, 0 }));
	std::memcpy(&imm, bytes.data() + bytes.size() - 8, 8);
	CHECK(imm == next);

	// Too many moved bytes, or a rip-relative read whose disp32 is past them: no stub.
	std::array<std::uint8_t, 17> tooMany{};
	CHECK(!Trace::Stub::Build(0, on, record, tooMany, next));
	CHECK(!Trace::Stub::Build(0, on, record, moved, next, { .stub = 0x1000, .movedFrom = 0x2000, .ripDisp = 3 }));
}

TEST("EngineTrace: a rip-relative read moved to a stub still reads the same place, or the stub is refused out of its reach")
{
	// mov rax, [rip+0x100] at 0x140001000: reads 0x140001107.
	constexpr std::array<std::uint8_t, 7> moved{ 0x48, 0x8B, 0x05, 0x00, 0x01, 0x00, 0x00 };
	constexpr std::uintptr_t              from = 0x140001000;
	constexpr std::uintptr_t              stub = 0x150000000;
	const auto                            code = Trace::Stub::Build(1, 0, 0, moved, from + 7, { .stub = stub, .movedFrom = from, .ripDisp = 3 });
	REQUIRE(code);
	const auto   movedAt = code->size - 14 - moved.size();
	std::int32_t disp = 0;
	std::memcpy(&disp, code->bytes.data() + movedAt + 3, 4);
	CHECK(stub + movedAt + 7 + static_cast<std::int64_t>(disp) == from + 7 + 0x100);
	// 3 GB away the disp32 can't reach.
	CHECK(!Trace::Stub::Build(1, 0, 0, moved, from + 7, { .stub = from + 0xC0000000ull, .movedFrom = from, .ripDisp = 3 }));
}

TEST("EngineTrace: the 5-byte jump and call reach 2 GB either way, and a call's target is read back")
{
	const auto jump = Trace::Stub::Jump(0x140001000, 0x140002000);
	REQUIRE(jump);
	CHECK((*jump)[0] == 0xE9);
	const auto call = Trace::Stub::CallTo(0x140001000, 0x13F000000);
	REQUIRE(call);
	CHECK((*call)[0] == 0xE8);
	CHECK(Trace::Stub::CallTarget(*call, 0x140001000) == std::optional<std::uintptr_t>{ 0x13F000000 });
	CHECK(!Trace::Stub::CallTarget(*jump, 0x140001000));
	CHECK(!Trace::Stub::Jump(0x140001000, 0x140001000 + 0x80000000ull + 5));
	CHECK(Trace::Stub::Jump(0x140001000, 0x140001000 + 0x7FFFFFFFull + 5));
}

#if defined(_WIN32) && defined(_M_X64)
namespace
{
	struct Seen
	{
		std::uint32_t probe = 0xFFFFFFFF;
		std::uint64_t rcx = 0, rdx = 0, r8 = 0;
		int           calls = 0;
	};
	Seen seen;

	// What a stub calls. It uses floats and the volatile registers on purpose: the stub must put back what it touches.
	void TestRecord(std::uint32_t a_probe, std::uint64_t a_rcx, std::uint64_t a_rdx, std::uint64_t a_r8)
	{
		volatile double clobber = std::sqrt(static_cast<double>(a_rcx % 1000) + 2.5) * 3.25;
		volatile float  more = static_cast<float>(clobber) / 7.0f;
		(void)more;
		seen.probe = a_probe;
		seen.rcx = a_rcx;
		seen.rdx = a_rdx;
		seen.r8 = a_r8;
		++seen.calls;
	}

	struct Executable
	{
		std::uint8_t* at = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
		~Executable() { VirtualFree(at, 0, MEM_RELEASE); }

		void Put(std::size_t a_offset, std::span<const std::uint8_t> a_bytes) { std::memcpy(at + a_offset, a_bytes.data(), a_bytes.size()); }
		std::uintptr_t Address(std::size_t a_offset) const { return reinterpret_cast<std::uintptr_t>(at + a_offset); }
	};
}

TEST("EngineTrace: an entry probe's stub, run: the function gets its five arguments and returns its own value, and the recorder its registers")
{
	Executable mem;
	REQUIRE(mem.at);
	// sum5(a, b, c, d, e) = a + b + c + d + e, beginning mov [rsp+8],rbx (the prologue moved) and keeping rbx.
	constexpr std::array<std::uint8_t, 26> sum5{ 0x48, 0x89, 0x5C, 0x24, 0x08,  // mov [rsp+8], rbx
		0x48, 0x8D, 0x04, 0x11,                                                    // lea rax, [rcx+rdx]
		0x4C, 0x01, 0xC0,                                                          // add rax, r8
		0x4C, 0x01, 0xC8,                                                          // add rax, r9
		0x48, 0x03, 0x44, 0x24, 0x28,                                              // add rax, [rsp+0x28]
		0x48, 0x8B, 0x5C, 0x24, 0x08,                                              // mov rbx, [rsp+8]
		0xC3 };
	mem.Put(0, sum5);
	std::atomic<std::uint8_t> on{ 1 };
	const auto                stubAt = mem.Address(0x1000);
	const auto code = Trace::Stub::Build(42, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ sum5 }.first(5), mem.Address(5),
		{ .stub = stubAt, .movedFrom = mem.Address(0) });
	REQUIRE(code);
	mem.Put(0x1000, code->View());
	const auto jump = Trace::Stub::Jump(mem.Address(0), stubAt);
	REQUIRE(jump);
	mem.Put(0, *jump);
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x2000);

	using Sum5 = std::int64_t (*)(std::int64_t, std::int64_t, std::int64_t, std::int64_t, std::int64_t);
	const auto fn = reinterpret_cast<Sum5>(mem.at);
	seen = {};
	CHECK(fn(1, 20, 300, 4000, 50000) == 54321);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 42);
	CHECK(seen.rcx == 1);
	CHECK(seen.rdx == 20);
	CHECK(seen.r8 == 300);

	// Off: the same answer, and nothing recorded.
	on = 0;
	CHECK(fn(-5, 5, 7, 8, 9) == 24);
	CHECK(seen.calls == 1);
}

TEST("EngineTrace: a call or slot probe's stub, run: float arguments and a float result come through")
{
	Executable mem;
	REQUIRE(mem.at);
	// madd(a, b, c) = (a + b) * c, in xmm0..xmm2.
	constexpr std::array<std::uint8_t, 9> madd{ 0xF3, 0x0F, 0x58, 0xC1, 0xF3, 0x0F, 0x59, 0xC2, 0xC3 };
	mem.Put(0, madd);
	std::atomic<std::uint8_t> on{ 1 };
	const auto code = Trace::Stub::Build(3, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), {}, mem.Address(0));
	REQUIRE(code);
	mem.Put(0x1000, code->View());
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x2000);
	using Madd = float (*)(float, float, float);
	seen = {};
	CHECK(reinterpret_cast<Madd>(mem.at + 0x1000)(1.5f, 2.5f, 3.0f) == 12.0f);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 3);
}

TEST("EngineTrace: a moved rip-relative read, run from the stub, reads what the function would have")
{
	Executable mem;
	REQUIRE(mem.at);
	// get() = *(uint64*)(its own address + 0x800), by mov rax, [rip+disp32]; ret.
	constexpr std::uint64_t value = 0x0BADC0DE12345678;
	mem.Put(0x807, std::span{ reinterpret_cast<const std::uint8_t*>(&value), sizeof(value) });
	constexpr std::array<std::uint8_t, 8> get{ 0x48, 0x8B, 0x05, 0x00, 0x08, 0x00, 0x00, 0xC3 };  // disp 0x800 from its end (7)
	mem.Put(0, get);
	std::atomic<std::uint8_t> on{ 1 };
	const auto                stubAt = mem.Address(0x2000);
	const auto code = Trace::Stub::Build(9, reinterpret_cast<std::uintptr_t>(&on), reinterpret_cast<std::uintptr_t>(&TestRecord), std::span{ get }.first(7), mem.Address(7),
		{ .stub = stubAt, .movedFrom = mem.Address(0), .ripDisp = 3 });
	REQUIRE(code);
	mem.Put(0x2000, code->View());
	mem.Put(0, *Trace::Stub::Jump(mem.Address(0), stubAt));
	FlushInstructionCache(GetCurrentProcess(), mem.at, 0x3000);
	seen = {};
	CHECK(reinterpret_cast<std::uint64_t (*)()>(mem.at)() == value);
	CHECK(seen.calls == 1);
	CHECK(seen.probe == 9);
}
#endif

TEST("EngineTrace: the recorder counts a selected probe's calls by thread kind, frames and threads, and nothing while off")
{
	Trace::Recorder r;
	r.MakeRing(256);
	const auto reset = Index("Actor_Reset3D");
	r.Record(reset, 10, 100, true, 0x14, 0);
	CHECK(r.Read(reset).calls == 0);  // off
	r.on = 1;
	r.Record(reset, 10, 100, true, 0x14, 0);
	CHECK(r.Read(reset).calls == 0);  // not selected
	r.Select(reset, true);
	r.Record(reset, 10, 100, true, 0x14, 0);
	r.Record(reset, 11, 200, false, 0xFF000801, 1);
	r.Record(reset, 12, 200, false, 0x14, 0);
	const auto s = r.Read(reset);
	CHECK(s.calls == 3);
	CHECK(s.main == 1);
	CHECK(s.other == 2);
	CHECK(s.first == 10);
	CHECK(s.last == 12);
	CHECK(s.threads == 2);
	CHECK(!s.moreThreads);
	for (std::uint32_t t = 1; t <= 10; ++t) {
		r.Record(reset, 13, 1000 + t, false, 0x14, 0);
	}
	CHECK(r.Read(reset).threads == Trace::THREAD_SLOTS);
	CHECK(r.Read(reset).moreThreads);
	// An ordered probe's calls are rows; Clear empties both.
	CHECK(r.Rows().size() == 13);
	r.Clear();
	CHECK(r.Read(reset).calls == 0);
	CHECK(r.Read(reset).first == Trace::NO_FRAME);
	CHECK(r.Rows().empty());
	// A probe not ordered is counted, not a row, until `ring` names it.
	const auto wait = Index("JobList_Wait");
	r.Select(wait, true);
	r.Record(wait, 1, 1, true, 0, 0);
	CHECK(r.Read(wait).calls == 1);
	CHECK(r.Rows().empty());
	r.Order(wait, true);
	r.Record(wait, 1, 1, true, 0, 0);
	CHECK(r.Rows().size() == 1);
}

TEST("EngineTrace: the filter keeps one actor's calls, or the players', and leaves probes that name no actor alone")
{
	Trace::Recorder r;
	r.on = 1;
	const auto reset = Index("Actor_Reset3D");
	const auto stage = Index("TESQuest_SetStage");
	r.Select(reset, true);
	r.Select(stage, true);
	r.filter.Only(0xFF000801);
	r.Record(reset, 1, 1, true, 0xFF000801, 0);
	r.Record(reset, 1, 1, true, 0x00012345, 0);
	r.Record(stage, 1, 1, true, 0x0001BBBB, 10);  // a quest: never filtered
	CHECK(r.Read(reset).calls == 1);
	CHECK(r.Read(reset).filtered == 1);
	CHECK(r.Read(stage).calls == 1);
	CHECK(r.filter.Describe() == "FF000801");

	r.filter.Players();
	const std::array<std::uint32_t, 2> players{ 0x14, 0xFF000900 };
	r.filter.SetPlayers(players);
	CHECK(r.filter.Passes(0x14));
	CHECK(r.filter.Passes(0xFF000900));
	CHECK(!r.filter.Passes(0xFF000801));
	CHECK(!r.filter.Passes(0));
	CHECK(r.filter.Describe() == "players");
	r.filter.All();
	CHECK(r.filter.Passes(0xFF000801));
	CHECK(r.filter.Describe() == "all");
}

TEST("EngineTrace: the ring keeps the newest rows in order and says how many it wrote over")
{
	Trace::Ring ring(8);
	for (std::uint32_t i = 0; i < 20; ++i) {
		ring.Push(static_cast<std::uint16_t>(i % 3), i, 7, i % 2 == 0, i * 10, i);
	}
	const auto rows = ring.Read();
	REQUIRE(rows.size() == 8);
	CHECK(ring.Dropped() == 12);
	for (std::size_t k = 0; k < rows.size(); ++k) {
		CHECK(rows[k].seq == 12 + k);
		CHECK(rows[k].frame == 12 + k);
		CHECK(rows[k].tag == (12 + k) * 10);
		CHECK(rows[k].main == ((12 + k) % 2 == 0));
		CHECK(rows[k].probe == (12 + k) % 3);
	}
}

TEST("EngineTrace: threads recording at once lose no count and leave only whole rows")
{
	Trace::Recorder r;
	r.MakeRing(1 << 12);
	r.on = 1;
	const auto reset = Index("Actor_Reset3D");
	r.Select(reset, true);
	constexpr int THREADS = 4, CALLS = 20000;
	std::vector<std::thread> threads;
	for (int t = 0; t < THREADS; ++t) {
		threads.emplace_back([&r, reset, t] {
			for (int i = 0; i < CALLS; ++i) {
				r.Record(reset, static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(t + 1), t == 0, static_cast<std::uint32_t>(t + 1), static_cast<std::uint32_t>(i));
			}
		});
	}
	for (auto& t : threads) {
		t.join();
	}
	const auto s = r.Read(reset);
	CHECK(s.calls == THREADS * CALLS);
	CHECK(s.main == CALLS);
	CHECK(s.threads == THREADS);
	const auto rows = r.Rows();
	CHECK(rows.size() == 1 << 12);
	for (const auto& row : rows) {
		CHECK(row.thread == row.tag);  // a row's fields are one call's
		CHECK(row.frame == row.extra);
	}
}

TEST("EngineTrace: order says in how many frames a's first call came before b's, by frame or by frame and actor")
{
	const auto a = Index("Actor_Reset3D");
	const auto b = Index("AIProcess_Update3dModel");
	const auto other = Index("TESQuest_SetStage");
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame, std::uint32_t a_tag) { rows.push_back({ .seq = seq++, .frame = a_frame, .tag = a_tag, .probe = a_probe }); };
	add(a, 1, 0x10);
	add(other, 1, 0);
	add(b, 1, 0x10);  // frame 1: a, b
	add(b, 2, 0x20);
	add(a, 2, 0x10);  // frame 2: b first
	add(a, 3, 0x10);  // frame 3: a only
	add(b, 4, 0x10);  // frame 4: b only
	add(a, 5, 0x10);
	add(b, 5, 0x20);  // frame 5: a then b, other actors
	const auto byFrame = Trace::Order(rows, a, b, false);
	CHECK(byFrame.groups == 3);
	CHECK(byFrame.held == 2);
	CHECK(byFrame.broke == 1);
	CHECK(byFrame.firstBroke == std::optional<std::uint32_t>{ 2 });
	CHECK(byFrame.onlyA == 1);
	CHECK(byFrame.onlyB == 1);
	const auto byActor = Trace::Order(rows, a, b, true);
	CHECK(byActor.groups == 1);  // only frame 1 has both for one actor
	CHECK(byActor.held == 1);
	CHECK(byActor.broke == 0);
	CHECK(Trace::Describe(byFrame, "A", "B", false) == "order A<B groups=3 held=2 broke=1 onlyA=1 onlyB=1 firstBroke=2");
	CHECK(Trace::Describe(byActor, "A", "B", true) == "order A<B same groups=1 held=1 broke=0 onlyA=3 onlyB=3 firstBroke=none");
}

TEST("EngineTrace: between counts our marks inside the engine's step (+4C18D0 to its last job list wait) of the same frame")
{
	const auto release = Index("ReleaseList_4C18D0");
	const auto wait = Index("JobList_Wait");
	const auto disable = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kDisable)));
	const auto frame = static_cast<std::uint16_t>(Trace::Probes::FindMark(static_cast<std::uint32_t>(Trace::MarkId::kFrame)));
	std::vector<Trace::Row> rows;
	std::uint64_t           seq = 0;
	const auto              add = [&](std::uint16_t a_probe, std::uint32_t a_frame) { rows.push_back({ .seq = seq++, .frame = a_frame, .probe = a_probe }); };
	add(frame, 1);
	add(disable, 1);  // before the step: fine
	add(release, 1);
	add(wait, 1);
	add(wait, 1);
	add(frame, 2);
	add(release, 2);
	add(wait, 2);
	add(disable, 2);  // inside frame 2's step
	add(wait, 2);
	add(disable, 3);  // a frame with no step
	const std::array<std::size_t, 2> ours{ disable, frame };
	const auto                       inside = Trace::Inside(rows, release, wait, ours);
	CHECK(inside.frames == 2);
	CHECK(inside.inside == 1);
	CHECK(inside.firstInside == std::optional<std::uint32_t>{ 2 });
	CHECK(Trace::Describe(inside, "ReleaseList_4C18D0", "JobList_Wait") == "between ReleaseList_4C18D0..JobList_Wait frames=2 inside=1 firstInside=2 firstProbe=f4mp_disable");
}

TEST("EngineTrace: the dump's lines and rows read as a rig plan's regexes expect")
{
	Trace::Stats s{ .calls = 12, .main = 10, .other = 2, .filtered = 3, .first = 4501, .last = 4620, .threads = 2 };
	CHECK(Trace::Line("Actor_Reset3D", "on", s, 12) == "EngineTrace: Actor_Reset3D on calls=12 main=10 other=2 threads=2 frames=4501-4620 filtered=3 ring=12");
	CHECK(Trace::Line("JobList_Wait", "off", Trace::Stats{}, 0) == "EngineTrace: JobList_Wait off calls=0 main=0 other=0 threads=0 frames=none filtered=0 ring=0");
	s.moreThreads = true;
	CHECK(Trace::Line("X", "on", s, 0).find("threads=2+ ") != std::string::npos);
	const Trace::Row row{ .seq = 5, .frame = 77, .thread = 1234, .tag = 0xFF000801, .extra = 3, .probe = Index("TESQuest_SetStage"), .main = true };
	CHECK(Trace::CsvRow(row) == "5,77,TESQuest_SetStage,1234,1,FF000801,3");
	CHECK(Trace::CSV_HEADER == "seq,frame,probe,thread,main,tag,extra");
}

TEST("EngineTrace: probe lists and form IDs as the command takes them")
{
	CHECK(Trace::ParseProbes("all")->size() == COUNT);
	const auto two = Trace::ParseProbes("Actor_Reset3D,JobList_Wait,Actor_Reset3D");
	REQUIRE(two);
	CHECK(two->size() == 2);
	std::string bad;
	CHECK(!Trace::ParseProbes("Actor_Reset3D,Nope", &bad));
	CHECK(bad == "Nope");
	CHECK(!Trace::ParseProbes(",", &bad));
	CHECK(bad.empty());
	CHECK(Trace::ParseFormId("FF000801") == std::optional<std::uint32_t>{ 0xFF000801 });
	CHECK(Trace::ParseFormId("0x14") == std::optional<std::uint32_t>{ 0x14 });
	CHECK(!Trace::ParseFormId("0"));
	CHECK(!Trace::ParseFormId("xyz"));
	CHECK(!Trace::ParseFormId("123456789"));
}

TEST("EngineTrace: a mark's F4SE message is read only at its type, length and version")
{
	const Trace::MarkMessage sent{ .mark = static_cast<std::uint32_t>(Trace::MarkId::kDisable), .tag = 0xFF000801, .extra = 0 };
	const auto               read = Trace::ReadMark(Trace::MARK_MESSAGE, &sent, sizeof(sent));
	REQUIRE(read);
	CHECK(read->mark == 2);
	CHECK(read->tag == 0xFF000801);
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE + 1, &sent, sizeof(sent)));
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, &sent, sizeof(sent) - 1));
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, nullptr, sizeof(sent)));
	Trace::MarkMessage later = sent;
	later.version = 2;
	CHECK(!Trace::ReadMark(Trace::MARK_MESSAGE, &later, sizeof(later)));
	// The numbers are the senders': fixed.
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kFrame) == 1);
	static_assert(static_cast<std::uint32_t>(Trace::MarkId::kDrop3DRelease) == 5);
	static_assert(Trace::MARK_MESSAGE == 0x4B4D5254);
}
