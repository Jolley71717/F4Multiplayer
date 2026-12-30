#include "SourceTree.h"
#include "Test.h"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

// CommonLibF4 declares a few of the game's functions with a reference handle by value. The compiler then passes the handle
// itself, and the game, which takes a pointer to one, reads memory at the handle's value: a crash, and with some of them only
// now and then (IsReferenceInSynchronizedScene reads it only while a paired animation runs, #1430). Call the game's
// function through a relocation of our own that takes a pointer.
namespace
{
	constexpr std::array<std::string_view, 9> BY_VALUE{
		"IsReferenceInSynchronizedScene",
		"IsLockedOutOfTerminal",
		"LockOutOfTerminal",
		"OnEnterFurniture",
		"SetSelectedEditItem",
		"SetLastRiddenMount",
		"PopulateInventoryItemObj",
		"PopulateMenuObj",
		"GetTravelLocationRefr",  // declares its result twice, so every argument sits one place too far right
	};

	// Whether a_code calls a_name (its ID, with no bracket after it, is no call).
	bool Calls(std::string_view a_code, std::string_view a_name)
	{
		for (auto at = a_code.find(a_name); at != std::string_view::npos; at = a_code.find(a_name, at + 1)) {
			const bool whole = at == 0 || a_code[at - 1] == '>' || a_code[at - 1] == '.' || a_code[at - 1] == ':';
			const auto after = at + a_name.size();
			if (whole && after < a_code.size() && a_code[after] == '(') {
				return true;
			}
		}
		return false;
	}
}

TEST("handle calls: none of the library's functions that pass a handle by value is called")
{
	CHECK(Calls("a->LockOutOfTerminal(h);", "LockOutOfTerminal"));
	CHECK(!Calls("select{ RE::ID::Workshop::SetSelectedEditItem };", "SetSelectedEditItem"));

	const auto root = SourceTree::Root();
	REQUIRE(root.has_value());
	std::size_t files = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(*root / "src")) {
		const auto kind = entry.path().extension();
		if (!entry.is_regular_file() || (kind != ".cpp" && kind != ".h")) {
			continue;
		}
		++files;
		const auto code = SourceTree::CodeOnly(SourceTree::Read(entry.path()));
		for (const auto name : BY_VALUE) {
			const bool called = Calls(code, name);
			if (called) {
				Test::Print("  %s calls the library's %s\n", entry.path().filename().string().c_str(), std::string{ name }.c_str());
			}
			CHECK(!called);
		}
	}
	CHECK(files > 100);  // the source was found at all
}
