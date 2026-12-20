#include "Test.h"
#include "game/DisabledParents.h"
#include "game/OfficialFiles.h"

#include <string>
#include <vector>

TEST("OfficialFiles: the game's masters are its own, by name in any case")
{
	for (const auto name : { "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm", "DLCworkshop03.esm",
			 "DLCNukaWorld.esm", "DLCUltraHighResolution.esm", "DLCDummy10thAnniversary.esm" }) {
		CHECK(OfficialFiles::IsGameMaster(name));
		CHECK(OfficialFiles::IsOfficial(name, false, {}));
	}
	CHECK(OfficialFiles::IsOfficial("FALLOUT4.ESM", false, {}));
	CHECK(OfficialFiles::IsOfficial("dlccoast.esm", false, {}));
	CHECK(!OfficialFiles::IsGameMaster("Fallout4.esp"));
	CHECK(!OfficialFiles::IsGameMaster("DLCCoast.esm.bak"));
	CHECK(!OfficialFiles::IsOfficial("", true, {}));
}

TEST("OfficialFiles: a Creation is the game's own when the game lists it, not by its name")
{
	CHECK(OfficialFiles::IsOfficial("ccOTMFO4001-Remnants.esl", true, {}));
	CHECK(OfficialFiles::IsOfficial("ccRZRFO4001-TunnelSnakes.esm", true, {}));  // a Creation may be a full master too
	// A mod named like a Creation that the game's Creation list doesn't name is a mod.
	CHECK(!OfficialFiles::IsOfficial("ccMyOwnQuestMod.esl", false, {}));
	CHECK(!OfficialFiles::IsOfficial("SomeStory.esp", false, {}));
}

TEST("OfficialFiles: a Creation the host lets differ is not counted, a master always is")
{
	const std::vector<std::string> letDiffer{ "CCOTMFO4001-REMNANTS.ESL", "DLCCoast.esm" };
	CHECK(!OfficialFiles::IsOfficial("ccOTMFO4001-Remnants.esl", true, letDiffer));
	CHECK(OfficialFiles::IsOfficial("ccBGSFO4115-X02.esl", true, letDiffer));
	CHECK(OfficialFiles::IsOfficial("DLCCoast.esm", false, letDiffer));
}

TEST("OfficialFiles: a form's own id is the last 12 bits in a light plugin, 24 in a full one")
{
	CHECK(OfficialFiles::LocalId(0x0019C046, false) == 0x0019C046u);
	CHECK(OfficialFiles::LocalId(0x0401C9F4, false) == 0x0001C9F4u);
	CHECK(OfficialFiles::LocalId(0xFE00A508, true) == 0x00000508u);  // light index 00A, form 508
	CHECK(OfficialFiles::LocalId(0xFE123FC6, true) == 0x00000FC6u);
	static_assert(OfficialFiles::LocalId(0xFE001000, true) == 0);
}

TEST("OfficialFiles: DisabledParents finds a light Creation's references by their own id")
{
	// ccOTMFO4001_EnableMarker_CaravanDead (Remnants), at whatever light index the load order gives it.
	CHECK(DisabledParents::Contains("ccOTMFO4001-Remnants.esl", OfficialFiles::LocalId(0xFE00A507, true)));
	CHECK(DisabledParents::Contains("ccotmfo4001-remnants.esl", OfficialFiles::LocalId(0xFE3FF507, true)));
	CHECK(!DisabledParents::Contains("ccOTMFO4001-Remnants.esl", OfficialFiles::LocalId(0xFE00A001, true)));
	CHECK(DisabledParents::Covers("ccOTMFO4001-Remnants.esl"));
	// A Creation's script turning off a Fallout4.esm reference counts for Fallout4.esm's (the Heavy Flamer's smelter).
	CHECK(DisabledParents::Contains("Fallout4.esm", 0x0020DCE2));
	// Every light Creation's row holds the 12-bit id the game keeps of it.
	for (const auto& entry : DisabledParents::PARENTS) {
		const auto file = DisabledParents::FILES[entry.file];
		if (file.ends_with(".esl") || file.ends_with(".ESL")) {
			CHECK(entry.id <= 0xFFFu);
		}
	}
	// A Creation the scan didn't find installed says nothing of its references.
	CHECK(!DisabledParents::Covers("ccBGSFO4019-ChineseStealthArmor.esl"));
}
