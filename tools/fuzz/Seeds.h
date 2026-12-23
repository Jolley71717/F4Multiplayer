#pragma once

// What both fuzzers start from: one valid packet of every message type, the protocol tests' own (tests/ProtocolSamples.h).

#include "ProtocolSamples.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string_view>

namespace Seeds
{
	using Bytes = ProtocolSamples::Bytes;

	inline const std::vector<ProtocolSamples::Sample>& All()
	{
		static const auto samples = ProtocolSamples::Samples();
		return samples;
	}

	// Runs every decoder that reads a_packet's message type; true when one of them takes it.
	inline bool Decodes(std::span<const std::uint8_t> a_packet)
	{
		bool taken = false;
		for (const auto& sample : All()) {
			if (!a_packet.empty() && sample.packet[0] == a_packet[0]) {
				taken = sample.decode(a_packet) || taken;
			}
		}
		return taken;
	}

	// "--seeds <folder>" as the only arguments: writes each sample, as a_input makes it, to a file there and ends.
	template <class Fn>
	int WriteIfAsked(int* a_argc, char*** a_argv, Fn a_input)
	{
		if (*a_argc != 3 || std::string_view{ (*a_argv)[1] } != "--seeds") {
			return 0;
		}
		const std::filesystem::path folder = (*a_argv)[2];
		std::filesystem::create_directories(folder);
		std::size_t number = 0;
		for (const auto& sample : All()) {
			const auto    input = a_input(sample.packet);
			std::ofstream file{ folder / std::format("{:03}", number++), std::ios::binary };
			file.write(reinterpret_cast<const char*>(input.data()), static_cast<std::streamsize>(input.size()));
			if (!file.flush()) {
				std::fprintf(stderr, "could not write the seeds\n");
				std::exit(1);
			}
		}
		std::printf("%zu seeds\n", number);
		std::exit(0);
	}
}
