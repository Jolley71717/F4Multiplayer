// Which scene the game may put our player in while they talk to someone (TalkScene.h).

#include "Test.h"

#include "game/TalkScene.h"

#include <atomic>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using TalkScene::Verdict;

namespace
{
	constexpr std::uint32_t PLAYER_DIALOGUE = 5;       // BGSScene::FLAG::kPlayerDialogue
	constexpr std::uint32_t STREET_SCENE = 0x00022ED2;  // two residents chatting in Diamond City's market
	constexpr std::uint32_t OTHER_SCENE = 0x00090C1F;

	struct Scene
	{
		const Scene*  templateScene = nullptr;
		std::uint32_t flags = 0;
	};

	// A street scene of other people's, in a session: the one that is refused.
	constexpr TalkScene::Facts STREET{ .scene = true, .session = true, .quest = true };

	TalkScene::Facts Of(const Scene& a_scene, bool a_castsPlayer)
	{
		return { .scene = true, .session = true, .playerDialogue = TalkScene::HasFlag(&a_scene, PLAYER_DIALOGUE), .quest = true, .castsPlayer = a_castsPlayer };
	}
}

TEST("talk scene: a scene of other people's is refused, and one with our player in it is not")
{
	const Scene street{ .flags = ~(1u << PLAYER_DIALOGUE) };  // every flag but that one
	CHECK(TalkScene::Decide(Of(street, false)) == Verdict::kRefuse);
	CHECK(TalkScene::Decide(Of(street, true)) == Verdict::kCast);
}

TEST("talk scene: a player dialogue goes through, cast or not")
{
	const Scene talk{ .flags = 1u << PLAYER_DIALOGUE };
	CHECK(TalkScene::Decide(Of(talk, false)) == Verdict::kPlayerDialogue);
	CHECK(TalkScene::Decide(Of(talk, true)) == Verdict::kPlayerDialogue);
}

TEST("talk scene: a scene made from a template has the template's flag, not its own")
{
	const Scene talk{ .flags = 1u << PLAYER_DIALOGUE };
	const Scene street{};
	const Scene fromTalk{ .templateScene = &talk, .flags = 0 };
	const Scene fromStreet{ .templateScene = &street, .flags = 1u << PLAYER_DIALOGUE };
	const Scene twice{ .templateScene = &fromTalk, .flags = 0 };
	CHECK(TalkScene::Decide(Of(fromTalk, false)) == Verdict::kPlayerDialogue);
	CHECK(TalkScene::Decide(Of(fromStreet, false)) == Verdict::kRefuse);
	CHECK(TalkScene::Decide(Of(twice, false)) == Verdict::kPlayerDialogue);
}

TEST("talk scene: being taken out of a scene always goes through, and so does a scene whose cast can't be told")
{
	auto none = STREET;
	none.scene = false;
	CHECK(TalkScene::Decide(none) == Verdict::kNoScene);
	auto noQuest = STREET;
	noQuest.quest = false;
	CHECK(TalkScene::Decide(noQuest) == Verdict::kNoQuest);
}

TEST("talk scene: out of a session, or in the opening, the game does as it always did")
{
	TalkScene::Session session;
	const auto         street = [&] {
		auto facts = STREET;
		facts.session = session.On();
		return TalkScene::Decide(facts);
	};
	CHECK(street() == Verdict::kNoSession);  // before the first frame
	session.Frame(2, false);
	CHECK(street() == Verdict::kRefuse);
	session.Frame(2, true);  // a new character's opening
	CHECK(street() == Verdict::kNoSession);
	session.Frame(2, false);
	CHECK(street() == Verdict::kRefuse);
	session.Frame(0, false);  // a frame out of the session
	CHECK(street() == Verdict::kNoSession);
	session.Frame(1, false);
	CHECK(street() == Verdict::kRefuse);
	session.End();  // the session's end, before the next frame
	CHECK(street() == Verdict::kNoSession);
}

TEST("talk scene: a scene asked for every frame is one call, and only the first ones are logged")
{
	using TalkScene::Calls;

	Calls calls;
	auto  now = Calls::Clock::now();
	CHECK(calls.Total() == 0);
	CHECK(calls.Add(STREET_SCENE, now) == 1);
	for (int frame = 0; frame < 600; ++frame) {  // ten seconds of looking that way
		now += 16ms;
		CHECK(calls.Add(STREET_SCENE, now) == 0);
	}
	CHECK(calls.Total() == 1);
	CHECK(calls.Add(OTHER_SCENE, now) == 2);  // another scene
	now += Calls::AGAIN;
	CHECK(calls.Add(OTHER_SCENE, now) == 3);  // the same one, looked at again later
	CHECK(calls.Total() == 3);
	for (auto count = calls.Total(); count < Calls::MAX_LOGGED; ++count) {
		CHECK(!calls.AllLogged());
		now += Calls::AGAIN;
		CHECK(calls.Add(STREET_SCENE, now) == count + 1);
	}
	CHECK(calls.AllLogged());
	now += Calls::AGAIN;
	CHECK(calls.Add(STREET_SCENE, now) == 0);  // counted, no longer logged
	CHECK(calls.Total() == Calls::MAX_LOGGED + 1);
}

TEST("talk scene: calls from several threads at once are each counted, and each number is logged once")
{
	using TalkScene::Calls;

	constexpr std::uint32_t THREADS = 4;
	constexpr std::uint32_t EACH = 5000;

	Calls                      calls;
	const auto                 now = Calls::Clock::now();
	std::atomic<std::uint32_t> numbers = 0;  // the sum of those logged
	std::vector<std::thread>   threads;
	for (std::uint32_t thread = 0; thread < THREADS; ++thread) {
		threads.emplace_back([&, thread] {
			for (std::uint32_t i = 0; i < EACH; ++i) {
				numbers += calls.Add(1 + thread * EACH + i, now);  // no scene comes twice: every call is a new one
			}
		});
	}
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK(calls.Total() == THREADS * EACH);
	CHECK(numbers == Calls::MAX_LOGGED * (Calls::MAX_LOGGED + 1) / 2);
}
