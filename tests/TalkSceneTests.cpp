// Which scene the game may put our player in while they talk to someone (TalkScene.h).

#include "Test.h"

#include "game/TalkScene.h"

using namespace std::chrono_literals;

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
	constexpr TalkScene::Facts STREET{ .scene = true, .session = true };

	TalkScene::Facts Of(const Scene& a_scene, bool a_castsPlayer)
	{
		return { .scene = true, .session = true, .playerDialogue = TalkScene::HasFlag(&a_scene, PLAYER_DIALOGUE), .castsPlayer = a_castsPlayer };
	}
}

TEST("talk scene: a scene of other people's is refused, and one with our player in it is not")
{
	const Scene street{ .flags = ~(1u << PLAYER_DIALOGUE) };  // every flag but that one
	CHECK(TalkScene::Refuse(Of(street, false)));
	CHECK(!TalkScene::Refuse(Of(street, true)));
}

TEST("talk scene: a player dialogue goes through, cast or not")
{
	const Scene talk{ .flags = 1u << PLAYER_DIALOGUE };
	CHECK(!TalkScene::Refuse(Of(talk, false)));
	CHECK(!TalkScene::Refuse(Of(talk, true)));
}

TEST("talk scene: a scene made from a template has the template's flag, not its own")
{
	const Scene talk{ .flags = 1u << PLAYER_DIALOGUE };
	const Scene street{};
	const Scene fromTalk{ .templateScene = &talk, .flags = 0 };
	const Scene fromStreet{ .templateScene = &street, .flags = 1u << PLAYER_DIALOGUE };
	const Scene twice{ .templateScene = &fromTalk, .flags = 0 };
	CHECK(!TalkScene::Refuse(Of(fromTalk, false)));
	CHECK(TalkScene::Refuse(Of(fromStreet, false)));
	CHECK(!TalkScene::Refuse(Of(twice, false)));
}

TEST("talk scene: being taken out of a scene always goes through")
{
	auto none = STREET;
	none.scene = false;
	CHECK(!TalkScene::Refuse(none));
}

TEST("talk scene: out of a session, or in the opening, the game does as it always did")
{
	auto alone = STREET;
	CHECK(TalkScene::Refuse(alone));
	alone.session = false;
	CHECK(!TalkScene::Refuse(alone));
}

TEST("talk scene: a scene asked for every frame is one refusal, and only the first ones are logged")
{
	TalkScene::Refusals refusals;
	auto                now = TalkScene::Refusals::Clock::now();
	CHECK(refusals.Total() == 0);
	CHECK(refusals.Add(STREET_SCENE, now));
	for (int frame = 0; frame < 600; ++frame) {  // ten seconds of looking that way
		now += 16ms;
		CHECK(!refusals.Add(STREET_SCENE, now));
	}
	CHECK(refusals.Total() == 1);
	CHECK(refusals.Add(OTHER_SCENE, now));  // another scene
	CHECK(refusals.Total() == 2);
	now += TalkScene::Refusals::AGAIN;
	CHECK(refusals.Add(OTHER_SCENE, now));  // the same one, looked at again later
	CHECK(refusals.Total() == 3);
	for (auto count = refusals.Total(); count < TalkScene::Refusals::MAX_LOGGED; ++count) {
		now += TalkScene::Refusals::AGAIN;
		CHECK(refusals.Add(STREET_SCENE, now));
	}
	now += TalkScene::Refusals::AGAIN;
	CHECK(!refusals.Add(STREET_SCENE, now));  // counted, no longer logged
	CHECK(refusals.Total() == TalkScene::Refusals::MAX_LOGGED + 1);
}
