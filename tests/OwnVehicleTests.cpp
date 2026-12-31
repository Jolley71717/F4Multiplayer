// The vehicle our own player drives or left standing, and the friends' stand-ins (src/game/OwnVehicle.h): no body of
// theirs may meet it, wherever they are put.

#include "Test.h"
#include "SourceTree.h"

#include "game/OwnVehicle.h"

#include <set>

using namespace OwnVehicle;

namespace
{
	using Want = Contact::Want;
	constexpr std::uint32_t OWN = 577u << 16 | 30, CAR = 9;

	// A body that takes what it is given.
	struct Body
	{
		std::uint32_t filter = OWN;
		bool          takes = true;

		void Take(const Contact::Do& a_do)
		{
			if (a_do.group && takes) {
				filter = (filter & 0xFFFF) | *a_do.group << 16;
			}
			if (a_do.off) {
				filter = *a_do.off ? filter | Contact::OFF : filter & ~Contact::OFF;
			}
		}

		[[nodiscard]] bool Meets(std::uint32_t a_group) const { return (filter & Contact::OFF) == 0 && (a_group == 0 || filter >> 16 != a_group); }
	};
}

TEST("own vehicle: it is ours from the first moment in it until it is gone, and another one takes its place")
{
	constexpr std::uint32_t A = 0xFF000100, B = 0xFF000200;
	std::set<std::uint32_t> world{ A, B };
	Which      which;
	const auto frame = [&](std::uint32_t a_seat, std::uint32_t a_told) { return which.Frame(a_seat, a_told, [&](std::uint32_t a_ref) { return world.contains(a_ref); }); };
	CHECK(frame(0, 0) == 0);
	CHECK(frame(A, 0) == A);  // in it, and not yet told to the others
	CHECK(frame(A, A) == A);
	CHECK(frame(0, A) == A);  // left standing
	CHECK(frame(0, 0) == A);  // told no more, yet it still stands there
	CHECK(frame(B, A) == B);
	CHECK(frame(0, A) == B);  // out of it before it had gone a way
	CHECK(frame(0, B) == B);
	world.erase(B);
	CHECK(frame(0, B) == 0);
	CHECK(frame(0, A) == A);
	world.clear();
	CHECK(frame(0, A) == 0);
	CHECK(frame(0, 0) == 0);
}

TEST("own vehicle: while there is one a body is of its group, a new one too, and its own comes back once")
{
	Contact contact;
	Body    body;
	int     changes = 0;
	const auto frame = [&](Want a_want, std::uint32_t a_group = CAR, std::uint32_t a_figure = 70) {
		const auto then = contact.Frame(a_figure, a_want, a_group, body.filter);
		changes += then.Any();
		body.Take(then);
	};
	frame(Want::kOwn);
	CHECK(changes == 0);
	for (int i = 0; i < 100; ++i) {
		frame(Want::kGroup);
		CHECK(!body.Meets(CAR));
	}
	CHECK(changes == 1);
	CHECK((body.filter & 0xFFFF) == (OWN & 0xFFFF));
	// Parked, the vehicle has another group.
	frame(Want::kGroup, 12);
	CHECK(!body.Meets(12));
	// A new 3D comes with a group of its own, and that is what comes back.
	body.filter = 600u << 16 | 30;
	frame(Want::kGroup, 12);
	CHECK(!body.Meets(12));
	changes = 0;
	for (int i = 0; i < 10; ++i) {
		frame(Want::kOwn);
	}
	CHECK(changes == 1);
	CHECK(body.filter == (600u << 16 | 30));
	// Another stand-in in its place is given nothing of the old one's.
	frame(Want::kGroup);
	body.filter = OWN;
	frame(Want::kOwn, CAR, 71);
	CHECK(body.filter == OWN);
	// The engine gave it another since: left as it is.
	frame(Want::kGroup, CAR, 71);
	body.filter = 900u << 16;
	frame(Want::kOwn, CAR, 71);
	CHECK(body.filter == 900u << 16);
}

TEST("own vehicle: where the group can't be the way, the body meets nothing while there is a vehicle, and does again after")
{
	// The vehicle has no group.
	{
		Contact contact;
		Body    body;
		body.Take(contact.Frame(70, Want::kGroup, 0, body.filter));
		CHECK(!body.Meets(0));
		CHECK(body.filter >> 16 == OWN >> 16);
		CHECK(!contact.Frame(70, Want::kGroup, 0, body.filter).Any());
		body.Take(contact.Frame(70, Want::kOwn, 0, body.filter));
		CHECK(body.filter == OWN);
		CHECK(!contact.Frame(70, Want::kOwn, 0, body.filter).Any());
	}
	// The body has none.
	{
		Contact contact;
		Body    body{ .filter = 30 };
		body.Take(contact.Frame(70, Want::kGroup, CAR, body.filter));
		CHECK(!body.Meets(CAR));
		body.Take(contact.Frame(70, Want::kOwn, CAR, body.filter));
		CHECK(body.filter == 30u);
	}
	// It doesn't take it: a few tries, then off.
	{
		Contact contact;
		Body    body{ .takes = false };
		int     met = 0;
		for (int i = 0; i < 100; ++i) {
			body.Take(contact.Frame(70, Want::kGroup, CAR, body.filter));
			met += body.Meets(CAR);
		}
		CHECK(met < Through::TRIES);
		body.Take(contact.Frame(70, Want::kOwn, 0, body.filter));
		CHECK(body.filter == OWN);
	}
	// A friend who drives: their own group stays, as the vehicle they drive here has it. They get out, then our vehicle is gone.
	{
		Contact contact;
		Body    body;
		body.Take(contact.Frame(70, Want::kGroup, CAR, body.filter));
		body.Take(contact.Frame(70, Want::kOff, CAR, body.filter));
		CHECK(!body.Meets(CAR));
		CHECK(body.filter >> 16 == OWN >> 16);
		body.Take(contact.Frame(70, Want::kGroup, CAR, body.filter));
		CHECK(!body.Meets(CAR));
		CHECK((body.filter & Contact::OFF) == 0);
		body.Take(contact.Frame(70, Want::kOwn, 0, body.filter));
		CHECK(body.filter == OWN);
	}
	// What the engine had off itself stays so, and one with no body yet is asked nothing.
	{
		Contact contact;
		Body    body{ .filter = OWN | Contact::OFF };
		body.Take(contact.Frame(70, Want::kOff, CAR, body.filter));
		body.Take(contact.Frame(70, Want::kOwn, 0, body.filter));
		CHECK(body.filter == (OWN | Contact::OFF));
		CHECK(!contact.Frame(70, Want::kGroup, CAR, std::nullopt).Any());
	}
}

namespace
{
	// Our game: its vehicle, and one friend's stand-in, which is put anywhere at any time and gets new bodies. How often the two met.
	struct Game
	{
		std::uint32_t ours = 0;  // the vehicle there is, and its group
		std::uint32_t group = 0;
		std::uint32_t figure = 0;
		Body          body;
		Contact       contact;
		int           met = 0;

		// Our frame, then the engine's: the stand-in may be anywhere, so also in the vehicle.
		void Frame()
		{
			if (figure != 0) {
				body.Take(contact.Frame(figure, ours != 0 ? Want::kGroup : Want::kOwn, group, body.filter));
				met += ours != 0 && body.Meets(group);
			}
		}
		void Frames(int a_count)
		{
			for (int i = 0; i < a_count; ++i) {
				Frame();
			}
		}
	};
}

TEST("own vehicle: a stand-in placed after one that never took the group is given it")
{
	Contact contact;
	for (int i = 0; i < 100; ++i) {
		static_cast<void>(contact.Frame(70, Want::kGroup, CAR, OWN));  // it stays as it was
	}
	CHECK(!contact.Frame(70, Want::kGroup, CAR, OWN).group);
	const auto next = contact.Frame(71, Want::kGroup, CAR, OWN);
	CHECK(next.group == CAR);
	CHECK(!next.off);
}

TEST("own vehicle: whichever comes first, the vehicle or the friend, the two never meet")
{
	for (const std::uint32_t group : { CAR, 0u }) {
		{  // the vehicle, then a friend who joins, and gets a new body
			Game game{ .ours = 1, .group = group };
			game.Frames(10);
			game.figure = 70;
			game.Frames(10);
			game.body.filter = 600u << 16 | 30;
			game.Frames(10);
			game.figure = 71;  // placed again
			game.body = {};
			game.Frames(10);
			CHECK(game.met == 0);
			game.ours = game.group = 0;
			game.Frame();
			CHECK(game.body.filter == OWN);
		}
		{  // the friend, then the vehicle
			Game game{ .figure = 70 };
			game.Frames(10);
			CHECK(game.body.filter == OWN);
			game.ours = 1;
			game.group = group;
			game.Frames(10);
			game.group = 577;  // parked: a group of its own
			game.Frames(10);
			game.ours = 2;  // another vehicle
			game.group = 12;
			game.Frames(10);
			CHECK(game.met == 0);
			game.ours = game.group = 0;
			game.Frame();
			CHECK(game.body.filter == OWN);
		}
	}
}

// Played with two games: the host drove into a friend who stood in the road. The stand-in was thrown, and brought back a few seconds
// later it threw the standing car, up to 2,250 units a second.
TEST("own vehicle: a friend who stood still from before the drive began, and never rode, is not hit, nor is the car as they are put back")
{
	Game game{ .figure = 70 };
	game.Frames(600);  // they stand in the road
	CHECK(game.body.filter == OWN);
	game.ours = 1;  // the host gets in, and the first frame already is safe
	game.group = CAR;
	game.Frame();
	CHECK(game.met == 0);
	CHECK(!game.body.Meets(CAR));
	game.Frames(300);  // through them
	game.group = 577;  // stopped, and out of it
	game.Frames(300);
	CHECK(game.met == 0);
	CHECK(!game.body.Meets(577));
	CHECK(game.body.Meets(8));   // our own player's group: on foot they still bump into them, and shots hit
	CHECK(game.body.Meets(77));  // and an NPC's
}

namespace
{
	std::string PluginCodeOf(std::string_view a_file)
	{
		if (const auto root = SourceTree::Root()) {
			for (auto& [file, code] : SourceTree::PluginCode(*root)) {
				if (file == a_file) {
					std::erase(code, '\r');
					return code;
				}
			}
		}
		return {};
	}

	std::string Function(const std::string& a_code, std::string_view a_start, std::string_view a_end = "\n\t\t}\n")
	{
		const auto at = a_code.find(a_start);
		return at == std::string::npos ? std::string{} : a_code.substr(at, a_code.find(a_end, at) - at);
	}
}

TEST("own vehicle: the game's side looks at every stand-in each frame, asks for no distance, and writes to theirs alone")
{
	const auto models = PluginCodeOf("src/game/VehicleModels.cpp");
	const auto frame = Function(models, "void Frame()", "\n\t}\n");
	REQUIRE(frame.find("KeepApart();") != std::string::npos);
	CHECK(frame.find("KeepApart();") < frame.find("players.empty() && vehicles.empty()"));  // with no friend's vehicle too
	const auto apart = Function(models, "void KeepApart()");
	CHECK(apart.find("RemotePlayers::EachStandIn(") != std::string::npos);
	CHECK(apart.find("KeepBodies(it->second, a_figure, ourVehicle != 0);") != std::string::npos);
	CHECK(apart.find("Set") == std::string::npos);
	const auto keep = Function(models, "void KeepBodies(");
	REQUIRE(!keep.empty());
	CHECK(keep.find("const WorldLock lock{") < keep.find("set(controller, *body.group);"));
	CHECK(keep.find("RE::bhkWorld::SetCollisionGroup(root, *limbs.group") != std::string::npos);
	CHECK(keep.find("second->SetCollisionFilterInfo(filter);") != std::string::npos);
	CHECK(keep.find("FilterUnder(root, a_apart ? ourGroup : 0)") != std::string::npos);  // one limb of another group is enough to set them anew
	CHECK(keep.find("LookUp") == std::string::npos);  // it knows the vehicle's group, not the vehicle
	const auto ours = Function(models, "std::uint32_t OurVehicle()");
	REQUIRE(!ours.empty());
	CHECK(ours.find("Set") == std::string::npos);
	const auto friends = PluginCodeOf("src/game/RemotePlayers.cpp");
	const auto all = Function(friends, "void EachStandIn(", "\n\t}\n");
	CHECK(all.find("graveyard") != std::string::npos);  // one that waits to be taken away stands there still
}
