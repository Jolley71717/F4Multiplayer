#include "Test.h"

#include "game/VoiceSteps.h"

#include <array>
#include <string>
#include <vector>

using namespace VoiceSteps;

TEST("voice steps: the output device steps from the default through the names and back; one gone goes to the default")
{
	const std::array<std::string, 2> names{ "Speakers", "Headset" };
	CHECK(NextOutput(names, "") == "Speakers");
	CHECK(NextOutput(names, "Speakers") == "Headset");
	CHECK(NextOutput(names, "Headset") == "");
	CHECK(NextOutput(names, "Unplugged") == "");
	CHECK(NextOutput({}, "") == "");
}

TEST("voice steps: louder samples stop at full scale instead of wrapping round")
{
	CHECK(Scaled(1000, 0.5f) == 500);
	CHECK(Scaled(30000, 1.5f) == 32767);
	CHECK(Scaled(-30000, 1.5f) == -32768);
}

TEST("voice steps: the level bar runs from -60 dB to 0 dB")
{
	CHECK(Bar(-120.0f).empty());
	CHECK(Bar(-60.0f).empty());
	CHECK(Bar(-30.0f, 24).size() == 12);
	CHECK(Bar(0.0f, 24).size() == 24);
	CHECK(Bar(6.0f, 24).size() == 24);
}

TEST("voice steps: a device's name comes over to UTF-8")
{
	CHECK(Utf8(u"Speakers") == "Speakers");
	CHECK(Utf8(u"Haut-parleurs \u00E9") == "Haut-parleurs \xC3\xA9");
	CHECK(Utf8(u"\u30DE\u30A4\u30AF") == "\xE3\x83\x9E\xE3\x82\xA4\xE3\x82\xAF");
	CHECK(Utf8(u"\U0001F3A4") == "\xF0\x9F\x8E\xA4");
}

TEST("voice steps: decoded samples are as many as were written, whole ones, and end with the buffer whatever is said")
{
	std::vector<std::int16_t> buffer(100);
	CHECK(VoiceSteps::Decoded(buffer, 0).empty());
	CHECK(VoiceSteps::Decoded(buffer, 41).size() == 20u);
	CHECK(VoiceSteps::Decoded(buffer, 200).size() == 100u);
	CHECK(VoiceSteps::Decoded(buffer, 202).size() == 100u);
	CHECK(VoiceSteps::Decoded(buffer, 0xFFFFFFFF).size() == 100u);
	CHECK(VoiceSteps::Decoded(buffer, 200).data() == buffer.data());
}
