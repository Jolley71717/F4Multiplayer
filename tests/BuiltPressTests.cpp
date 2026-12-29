#include "Test.h"

#include "../bot/BuiltPress.h"
#include "../bot/OwnPiece.h"

// F4MPBot's presses on built pieces (bot/BuiltPress.h), as a friend's game sends one.

using Protocol::BuiltWant;

TEST("bot: a press on a built piece is read, one or several")
{
	const auto one = BuiltPress::Parse("138BF4:open:6");
	REQUIRE(one);
	REQUIRE(one->size() == 1);
	CHECK((one->front() == BuiltPress::Press{ 0x00138BF4, BuiltWant::kOpen, 6 }));
	const auto two = BuiltPress::Parse("00138BF4:closed:0,000C01D0:press:12");
	REQUIRE(two);
	REQUIRE(two->size() == 2);
	CHECK((two->front() == BuiltPress::Press{ 0x00138BF4, BuiltWant::kClosed, 0 }));
	CHECK((two->back() == BuiltPress::Press{ 0x000C01D0, BuiltWant::kPress, 12 }));
}

TEST("bot: a press that is not whole is refused, and with it the flag")
{
	for (const auto* wrong : { "", "138BF4", "138BF4:open", "138BF4:off:6", ":open:6", "0:open:6", "138BF4:open:", "138BF4:open:-1", "138BF4:open:6s", "xyz:open:6", "138BF4:open:6,", "138BF4:open:6,C01D0" }) {
		CHECK(!BuiltPress::Parse(wrong));
	}
}

// A piece the bot built itself (bot/OwnPiece.h).
TEST("bot own piece: read, and reported as a game reports one it built, moved and scrapped")
{
	const auto piece = OwnPiece::Parse("4000BD1:250FE:-80100.5:90200:7800:40:300:80");
	REQUIRE(piece.has_value());
	CHECK((*piece == OwnPiece::Piece{ 0x04000BD1, 0x000250FE, -80100.5f, 90200.0f, 7800.0f, 40, 300.0f, 80 }));
	for (const auto& item : { piece->Placed(), piece->Moved(), piece->Scrapped() }) {
		const auto read = Protocol::DecodeWorkshopItem(Protocol::Encode(item, Protocol::MessageType::kReportWorkshopItem));
		REQUIRE(read.has_value());  // the server takes it
		CHECK(read->refId == OwnPiece::REF);
	}
	CHECK(piece->Moved().position[0] == -79800.5f);
	CHECK(piece->Scrapped().op == Protocol::WorkshopOp::kScrapped);
	CHECK(Protocol::DecodePowerStates(Protocol::Encode(piece->Powered(), Protocol::MessageType::kReportWorkshopPower)).has_value());
	CHECK(OwnPiece::Parse("4000BD1:250FE:1:2:3").has_value());
}

TEST("bot own piece: what is no such piece is refused")
{
	for (const auto text : { "", "4000BD1", "4000BD1:250FE:1:2", "0:250FE:1:2:3", "4000BD1:0:1:2:3", "4000BD1:250FE:1:2:x", "4000BD1:250FE:1:2:3:40", "4000BD1:250FE:1:2:3:40:5:40",
			 "4000BD1:250FE:1:2:3:0:5:40", "4000BD1:250FE:1:2:3:40:5:80:9" }) {
		CHECK(!OwnPiece::Parse(text));
	}
}
