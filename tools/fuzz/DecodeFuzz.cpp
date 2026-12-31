// Every decoder of common/Protocol.h on any bytes at all. The input is one packet, as it comes off the wire.

#include "Seeds.h"

namespace
{
	Seeds::Counts taken{};

	template <class Fn>
	void Run(Fn a_decode, std::span<const std::uint8_t> a_data)
	{
		const auto decoded = a_decode(a_data);
		static_cast<void>(decoded);
	}
}

extern "C" int LLVMFuzzerInitialize(int* a_argc, char*** a_argv)
{
	if (Seeds::Counting()) {
		std::map<std::string, std::uint16_t> types;
		for (int type = 0; type <= 0xFFFF; ++type) {
			if (ProtocolSamples::IsMessageType(static_cast<std::uint16_t>(type))) {
				types[std::format("type {}", type)] = static_cast<std::uint16_t>(type);
			}
		}
		Seeds::CountAtEnd(taken, std::move(types), {});
	}
	return Seeds::WriteIfAsked(a_argc, a_argv, [](const Seeds::Bytes& a_packet) { return a_packet; });
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* a_bytes, std::size_t a_size)
{
	const std::span<const std::uint8_t> data{ a_bytes, a_size };
	if (data.empty()) {
		return 0;
	}
	if (Seeds::Decodes(data)) {
		++taken[ProtocolSamples::TypeNumber(data)];
	}
	// The layouts only a session file has: no message type picks them, so they read every input.
	Run([](auto a_data) { return Protocol::DecodeWorkshopItemsBeforeWires(a_data); }, data);
	Run([](auto a_data) { return Protocol::DecodeKeptWorkshopItems(a_data); }, data);
	Run([](auto a_data) { return Protocol::DecodeKeptWorldTime(a_data); }, data);
	Run([](auto a_data) { return Protocol::DecodeDropListBeforeHolders(a_data); }, data);
	Run([](auto a_data) { return Protocol::DecodeDropListWithCharacters(a_data); }, data);
	Run([](auto a_data) { return Protocol::DecodeDropListWithReceivers(a_data); }, data);
	for (const bool globals : { false, true }) {
		for (const bool pickers : { false, true }) {
			for (const bool marks : { false, true }) {
				Run([&](auto a_data) { return Protocol::DecodeKeptWorldState(a_data, globals, pickers, marks); }, data);
			}
		}
	}
	return 0;
}
