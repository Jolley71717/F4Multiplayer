#include "Test.h"

#include "game/ExitAnimation.h"

using ExitAnimation::StepList;
using ExitAnimation::TakeAll;

TEST("exit animation: every graph left in the list is taken out once, and the exit handler finds none")
{
	std::array<int, 33>  graphs{};
	std::array<void*, 4> more{ &graphs[30], &graphs[31], &graphs[32], &graphs[0] };  // the last is past the count: not the list's
	StepList             list{};
	for (std::size_t i = 0; i < list.first.size(); ++i) {
		list.first[i] = &graphs[i];
	}
	list.count = 30;
	list.more = more.data();
	list.moreRoom = 4;
	list.moreCount = 3;

	const auto taken = TakeAll(list);
	CHECK(taken.size() == graphs.size());
	for (std::size_t i = 0; i < taken.size(); ++i) {
		CHECK(taken[i] == &graphs[i]);
	}
	CHECK(list.count == 0);
	CHECK(list.moreCount == 0);
	CHECK(list.more == more.data());  // its memory is the exit handler's to free
	CHECK(more[3] == &graphs[0]);
	for (const auto place : list.first) {
		CHECK(place == nullptr);
	}
	CHECK(TakeAll(list).empty());
}

TEST("exit animation: a graph past the list's count is held too, so it is let go of as well")
{
	int      graph = 0;
	StepList list{};
	list.first[7] = &graph;
	const auto taken = TakeAll(list);
	CHECK(taken.size() == 1);
	CHECK(list.first[7] == nullptr);
}

TEST("exit animation: an empty list gives nothing")
{
	StepList list{};
	CHECK(TakeAll(list).empty());
}
