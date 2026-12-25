#pragma once

// What both fuzzers start from: one valid packet of every message type, the protocol tests' own (tests/ProtocolSamples.h).

#include "ProtocolSamples.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <string>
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
		const auto type = ProtocolSamples::TypeNumber(a_packet);
		bool       taken = false;
		for (const auto& sample : All()) {
			if (ProtocolSamples::TypeNumber(sample.packet) == type) {
				taken = sample.decode(a_packet) || taken;
			}
		}
		return taken;
	}

	// With FUZZ_COUNT=1, for a run over what there is (-runs=0): at its end, how many messages of each type were taken. A type
	// of which none was, and that a_never (type and reason) doesn't name, ends the program with an error.
	using Counts = std::array<std::atomic<std::uint32_t>, 0x10000>;
	inline bool Counting() { return std::getenv("FUZZ_COUNT") != nullptr; }
	inline void CountAtEnd(const Counts& a_counts, std::map<std::string, std::uint16_t> a_types, std::map<std::string, std::string> a_never)
	{
		static const Counts& counts = a_counts;
		static const auto    types = std::move(a_types);
		static const auto    never = std::move(a_never);
		std::atexit([] {
			std::size_t reached = 0;
			std::string missed;
			for (const auto& [name, type] : types) {
				const auto count = counts[type].load();
				reached += count != 0 ? 1 : 0;
				if (count != 0) {
					std::fprintf(stderr, "COUNT %-28s %u%s\n", name.c_str(), count, never.contains(name) ? "  (on the list of those never reached: take it off)" : "");
				} else if (const auto why = never.find(name); why != never.end()) {
					std::fprintf(stderr, "COUNT %-28s none: %s\n", name.c_str(), why->second.c_str());
				} else {
					missed += " " + name;
				}
			}
			std::fprintf(stderr, "REACHED %zu of %zu types. NEVER, and for no known reason:%s\n", reached, types.size(), missed.empty() ? " none" : missed.c_str());
			if (!missed.empty() || types.empty()) {
				std::fflush(stderr);
				std::_Exit(1);
			}
		});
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
