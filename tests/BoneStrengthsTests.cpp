#include "Test.h"
#include "SourceTree.h"
#include "game/BoneStrengths.h"

#include <atomic>
#include <map>
#include <set>
#include <thread>

using BoneStrengths::Calls;
using BoneStrengths::SITES;

TEST("bone strengths: a change has the table to itself, against another change and against a read")
{
	BoneStrengths::Lock lock;
	for (const bool reading : { false, true }) {
		std::atomic_bool started = false;
		std::atomic_bool done = false;
		std::thread      other;
		lock.Change([&] {
			other = std::thread{ [&] {
				started = true;
				const auto mark = [&] { done = true; };
				reading ? lock.Read(mark) : lock.Change(mark);
			} };
			while (!started) {
				std::this_thread::yield();
			}
			std::this_thread::sleep_for(std::chrono::milliseconds{ 20 });
			CHECK(!done);
		});
		other.join();
		CHECK(done);
	}
}

TEST("bone strengths: reads don't wait for each other, and what a call answers is passed on")
{
	BoneStrengths::Lock lock;
	const int           answer = lock.Read([&] {
        int inner = 0;
        std::thread{ [&] { inner = lock.Read([] { return 7; }); } }.join();  // would never end if one kept the other out
        return inner;
	});
	CHECK(answer == 7);
	CHECK(lock.Change([] { return 3; }) == 3);
}

TEST("bone strengths: each of the game's calls is listed once, and each function's")
{
	std::set<std::pair<std::uint32_t, std::size_t>> places;
	std::map<Calls, int>                            calls;
	for (const auto& site : SITES) {
		CHECK(places.emplace(site.function, site.offset).second);
		++calls[site.calls];
	}
	CHECK(calls[Calls::kInsert] == 2);
	CHECK(calls[Calls::kRemove] == 3);
	CHECK(calls[Calls::kRead] == 3);
}

TEST("bone strengths: our own code reads the table through the lock only")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	std::size_t reads = 0;
	for (const auto& [name, code] : SourceTree::PluginCode(*root)) {
		const bool ours = name == "src/game/BoneStrengths.cpp";
		const bool found = code.find("->GetFacialBoneMorphIntensity(") != std::string::npos || code.find(".GetFacialBoneMorphIntensity(") != std::string::npos;
		CHECK(found == ours);
		reads += found ? 1 : 0;
	}
	CHECK(reads == 1u);
}
