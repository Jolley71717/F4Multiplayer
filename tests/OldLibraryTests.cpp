// Steam on old Fallout 4 (src/steam/OldLibrary.h). The places in Steam's tables are held against
// 1.11.240's own steam_api64.dll where F4MP_GAME_FOLDER names that game's folder. The file is only read.

#include "Test.h"

#include "GameFiles.h"
#include "steam/OldLibrary.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

using namespace SteamApi::OldLibrary;

namespace
{
	// A 64-bit DLL as it lies on disk: the first bytes of an exported function.
	class Dll
	{
	public:
		explicit Dll(const std::filesystem::path& a_path)
		{
			std::ifstream in{ a_path, std::ios::binary };
			bytes.assign(std::istreambuf_iterator<char>{ in }, {});
		}

		std::string Export(std::string_view a_name, std::size_t a_length) const
		{
			const auto pe = Get<std::uint32_t>(0x3C);
			const auto table = Place(Get<std::uint32_t>(pe + 24 + 112));
			const auto count = Get<std::uint32_t>(table + 24);
			const auto functions = Place(Get<std::uint32_t>(table + 28));
			const auto names = Place(Get<std::uint32_t>(table + 32));
			const auto ordinals = Place(Get<std::uint32_t>(table + 36));
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto at = Place(Get<std::uint32_t>(names + i * 4));
				if (at < bytes.size() && a_name == bytes.c_str() + at) {
					const auto code = Place(Get<std::uint32_t>(functions + 4 * std::size_t{ Get<std::uint16_t>(ordinals + i * 2) }));
					return code < bytes.size() ? bytes.substr(code, a_length) : std::string{};
				}
			}
			return {};
		}

	private:
		template <class T>
		T Get(std::size_t a_at) const
		{
			T value{};
			if (a_at + sizeof(T) <= bytes.size()) {
				std::memcpy(&value, bytes.data() + a_at, sizeof(T));
			}
			return value;
		}

		std::size_t Place(std::uint32_t a_rva) const
		{
			const std::size_t pe = Get<std::uint32_t>(0x3C);
			const std::size_t first = pe + 24 + Get<std::uint16_t>(pe + 20);
			for (std::size_t i = 0; i < Get<std::uint16_t>(pe + 6); ++i) {
				const auto from = Get<std::uint32_t>(first + i * 40 + 12);
				if (a_rva >= from && a_rva - from < Get<std::uint32_t>(first + i * 40 + 16)) {
					return a_rva - from + Get<std::uint32_t>(first + i * 40 + 20);
				}
			}
			return bytes.size();
		}

		std::string bytes;
	};

	// Where an export goes in its interface's table: mov rax,[rcx], then jmp [rax+N], or mov r10,[rax+N] and jmp r10.
	std::optional<std::size_t> SlotIn(const std::string& a_code)
	{
		const auto byte = [&](std::size_t a_at) { return a_at < a_code.size() ? static_cast<unsigned char>(a_code[a_at]) : 0; };
		if (!a_code.starts_with("\x48\x8B\x01")) {
			return std::nullopt;
		}
		int mode = 0;
		if (byte(3) == 0x48 && byte(4) == 0xFF && (byte(5) & 0x3F) == 0x20) {
			mode = byte(5) >> 6;
		} else if (byte(3) == 0x4C && byte(4) == 0x8B && (byte(5) & 0x3F) == 0x10) {
			mode = byte(5) >> 6;
		} else {
			return std::nullopt;
		}
		if (mode == 0) {
			return 0;
		}
		if (mode == 1) {
			return byte(6);
		}
		return mode == 2 ? std::optional<std::size_t>{ byte(6) | byte(7) << 8 | byte(8) << 16 } : std::nullopt;
	}
}

TEST("old steam library: an interface is only let go of by the name it was asked for")
{
	int thing = 0;
	CHECK(Handed{}.As(MESSAGES) == nullptr);
	CHECK(Handed{}.As("") == nullptr);
	CHECK((Handed{ MESSAGES, nullptr }.As(MESSAGES) == nullptr));
	CHECK((Handed{ MESSAGES, &thing }.As(MESSAGES) == &thing));
	CHECK((Handed{ MESSAGES, &thing }.As(UTILS) == nullptr));
	CHECK((Handed{ "SteamNetworkingUtils003", &thing }.As(UTILS) == nullptr));
}

TEST("old steam library: relays only holds when it was taken and reads back as set, and not otherwise")
{
	constexpr ReadBack GOOD{ .result = 1, .type = SteamApi::CONFIG_TYPE_INT32, .size = 4, .value = SteamApi::ICE_DISABLE };
	CHECK(RelayOnlyHolds(true, GOOD));
	CHECK(!RelayOnlyHolds(false, GOOD));
	CHECK(!RelayOnlyHolds(true, {}));
	auto back = GOOD;
	back.result = -1;
	CHECK(!RelayOnlyHolds(true, back));
	back = GOOD;
	back.value = SteamApi::ICE_DEFAULT;
	CHECK(!RelayOnlyHolds(true, back));
	back = GOOD;
	back.type = 2;
	CHECK(!RelayOnlyHolds(true, back));
	back = GOOD;
	back.size = 8;
	CHECK(!RelayOnlyHolds(true, back));
}

TEST("old steam library: a message lets go of itself, and one without a way to is left alone")
{
	static int                  released = 0;
	SteamApi::NetworkingMessage message{};
	Release(nullptr);
	Release(&message);
	message.release = reinterpret_cast<void*>(+[](SteamApi::NetworkingMessage*) { ++released; });
	Release(&message);
	CHECK(released == 1);
	CHECK(offsetof(SteamApi::NetworkingMessage, release) == 0xB8u);  // where 1.11.240's library jumps through
}

TEST("old steam library: the places in Steam's tables are those 1.11.240's own library goes to")
{
	const auto      folder = GameFiles::Env("F4MP_GAME_FOLDER");
	const auto      path = std::filesystem::path{ folder.value_or("") } / "steam_api64.dll";
	std::error_code error;
	if (!folder || !std::filesystem::exists(path, error)) {
		std::printf("  skipped: F4MP_GAME_FOLDER has no steam_api64.dll\n");
		return;
	}
	const Dll dll{ path };
	for (const auto& slot : UTILS_SLOTS) {
		CHECK(SlotIn(dll.Export(slot.name, 16)) == slot.at);
	}
	for (const auto& slot : MESSAGES_SLOTS) {
		CHECK(SlotIn(dll.Export(slot.name, 16)) == slot.at);
	}
	// InitRelayNetworkAccess: mov rax,[rcx], movss xmm1,[the age], jmp [rax+38].
	const auto init = dll.Export("SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess", 15);
	REQUIRE(init.size() == 15);
	CHECK(init.starts_with("\x48\x8B\x01\xF3\x0F\x10\x0D"));
	CHECK(init.substr(11, 3) == "\x48\xFF\x60");
	CHECK(static_cast<std::size_t>(init[14]) == START_RELAY.at);
}
