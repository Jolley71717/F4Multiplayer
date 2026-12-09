#include "Test.h"

#include "game/GraphProbeRules.h"

#include <cstring>
#include <limits>
#include <string_view>

// The pure part of the dev graph probe (src/game/GraphProbeRules.h, `legsprobe`).

TEST("graph probe: a variable's type goes by the graph's naming")
{
	using GraphProbeRules::TypeOf;
	using GraphProbeRules::VarType;
	CHECK(TypeOf("bSyncDirection") == VarType::kBool);
	CHECK(TypeOf("iSyncDirection") == VarType::kInt);
	CHECK(TypeOf("Direction") == VarType::kFloat);
	// Lower case after the b or i is a word, not a prefix.
	CHECK(TypeOf("isMirrored") == VarType::kFloat);
	CHECK(TypeOf("blendSpeed") == VarType::kFloat);
	CHECK(TypeOf("b") == VarType::kFloat);
	CHECK(TypeOf("") == VarType::kFloat);
	// The list's own types agree with the naming, but for the ones named otherwise in the graph (IsPlayer...).
	for (const auto& var : GraphProbeRules::VARS) {
		if (var.name[0] == 'b' || var.name[0] == 'i') {
			CHECK(TypeOf(var.name) == var.type || var.name == "isMirrored");
		}
	}
}

TEST("graph probe: a frame's read is a row when it is the first, the graph gains or loses it, or it moved")
{
	using GraphProbeRules::Changed;
	using GraphProbeRules::VarType;
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	CHECK(Changed(true, false, false, 0.0f, 0.0f, VarType::kInt, 0.0f));
	CHECK(Changed(false, true, false, 1.0f, 1.0f, VarType::kInt, 0.0f));
	CHECK(Changed(false, false, true, 0.0f, 0.0f, VarType::kBool, 0.0f));
	CHECK(!Changed(false, false, false, 0.0f, 5.0f, VarType::kInt, 0.0f));
	CHECK(Changed(false, true, true, 0.0f, 1.0f, VarType::kInt, 0.0f));
	CHECK(!Changed(false, true, true, 1.0f, 1.0f, VarType::kBool, 0.0f));
	// A float moves its step or more.
	CHECK(!Changed(false, true, true, 0.50f, 0.505f, VarType::kFloat, 0.01f));
	CHECK(Changed(false, true, true, 0.50f, 0.52f, VarType::kFloat, 0.01f));
	CHECK(Changed(false, true, true, 0.0f, NaN, VarType::kFloat, 0.01f));
	CHECK(Changed(false, true, true, NaN, 0.0f, VarType::kFloat, 0.01f));
	CHECK(!Changed(false, true, true, NaN, NaN, VarType::kFloat, 0.01f));
}

TEST("graph probe: values are written whole for ints and bools, to four places for floats, '-' when lacked")
{
	using GraphProbeRules::ValueText;
	using GraphProbeRules::VarType;
	CHECK(ValueText(false, 3.0f, VarType::kInt) == "-");
	CHECK(ValueText(true, 1.0f, VarType::kInt) == "1");
	CHECK(ValueText(true, -2.0f, VarType::kInt) == "-2");
	CHECK(ValueText(true, 0.0f, VarType::kBool) == "0");
	CHECK(ValueText(true, 0.5f, VarType::kFloat) == "0.5000");
	CHECK(ValueText(true, 233.25f, VarType::kFloat) == "233.2500");
}

TEST("graph probe: a CSV field is cut to fit and keeps its row one row")
{
	char out[8];
	GraphProbeRules::CopyField(out, "moveBackward");
	CHECK(std::string_view{ out } == "moveBac");
	GraphProbeRules::CopyField(out, "a,b\nc");
	CHECK(std::string_view{ out } == "a;b c");
	GraphProbeRules::CopyField(out, "");
	CHECK(std::strlen(out) == 0);
	char one[1];
	GraphProbeRules::CopyField(one, "x");
	CHECK(one[0] == '\0');
}

TEST("graph probe: the variables one graph has and another lacks")
{
	using GraphProbeRules::Differs;
	CHECK(Differs({}).empty());
	CHECK(Differs({ { true, false } }).empty());
	CHECK(Differs({ { true, false, true }, { true, false, true } }).empty());
	const auto d = Differs({ { true, false, true }, { true, true, false } });
	CHECK(d.size() == 2 && d[0] == 1 && d[1] == 2);
	// Graphs of unlike length are compared as far as the shortest goes.
	const auto e = Differs({ { true, true, true }, { false } });
	CHECK(e.size() == 1 && e[0] == 0);
}
