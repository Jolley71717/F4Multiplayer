#pragma once

// An input that is a list of steps, for ServerFuzz and LinkFuzz: a byte for the whole (its setup), then for each step a byte
// for what happens, two for a length, and as many bytes.

#include "Seeds.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <span>
#include <vector>

extern "C" std::size_t LLVMFuzzerMutate(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max);

namespace Steps
{
	constexpr std::size_t MAX_STEPS = 64;

	struct Step
	{
		std::uint8_t what = 0;
		Seeds::Bytes bytes;
	};

	inline std::vector<Step> Read(std::span<const std::uint8_t> a_data)
	{
		std::vector<Step> steps;
		a_data = a_data.empty() ? a_data : a_data.subspan(1);
		while (a_data.size() >= 3 && steps.size() < MAX_STEPS) {
			const auto length = std::min<std::size_t>(a_data[1] | a_data[2] << 8, a_data.size() - 3);
			steps.push_back({ a_data[0], { a_data.begin() + 3, a_data.begin() + 3 + static_cast<std::ptrdiff_t>(length) } });
			a_data = a_data.subspan(3 + length);
		}
		return steps;
	}

	// The steps as an input again; those that don't fit in a_max are left out.
	inline Seeds::Bytes Write(std::uint8_t a_setup, const std::vector<Step>& a_steps, std::size_t a_max)
	{
		Seeds::Bytes out{ a_setup };
		for (const auto& step : a_steps) {
			if (step.bytes.size() > 0xFFFF || out.size() + 3 + step.bytes.size() > a_max) {
				continue;
			}
			out.push_back(step.what);
			out.push_back(static_cast<std::uint8_t>(step.bytes.size()));
			out.push_back(static_cast<std::uint8_t>(step.bytes.size() >> 8));
			out.insert(out.end(), step.bytes.begin(), step.bytes.end());
		}
		return out;
	}

	// For LLVMFuzzerCustomMutator. Changes one step and leaves the others whole: bytes put in at random would shift every length
	// after them. a_pool: what a new step's bytes are taken from. a_setups: the bits of the setup that may flip.
	inline std::size_t Mutate(std::uint8_t* a_data, std::size_t a_size, std::size_t a_max, unsigned int a_seed, const std::vector<Seeds::Bytes>& a_pool, std::uint8_t a_setups)
	{
		std::minstd_rand random{ a_seed };
		const auto       below = [&](std::size_t a_n) { return static_cast<std::size_t>(random()) % a_n; };
		auto             steps = Read({ a_data, a_size });
		auto             setup = a_size != 0 ? a_data[0] : std::uint8_t{ 0 };
		const auto       choice = below(10);
		if (below(40) == 0) {
			setup ^= static_cast<std::uint8_t>(random() >> 8) & a_setups;
		}
		if (steps.empty() || (choice < 3 && steps.size() < MAX_STEPS)) {
			// Another message from someone, often a valid one.
			const auto& packet = a_pool[below(a_pool.size())];
			steps.insert(steps.begin() + static_cast<std::ptrdiff_t>(below(steps.size() + 1)), { static_cast<std::uint8_t>(random() >> 8), packet });
		} else if (choice == 3) {
			steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(below(steps.size())));
		} else if (choice == 4) {
			steps[below(steps.size())].what = static_cast<std::uint8_t>(random() >> 8);
		} else if (choice == 5 && steps.size() < MAX_STEPS) {
			steps.push_back(steps[below(steps.size())]);
		} else {
			auto&        step = steps[below(steps.size())];
			const auto   used = Write(setup, steps, a_max).size();
			const auto   room = std::min<std::size_t>(0xFFFF, step.bytes.size() + (a_max > used ? a_max - used : 0));
			Seeds::Bytes bytes(std::max<std::size_t>(room, 1));
			std::ranges::copy(step.bytes, bytes.begin());
			bytes.resize(LLVMFuzzerMutate(bytes.data(), step.bytes.size(), bytes.size()));
			step.bytes = std::move(bytes);
		}
		const auto out = Write(setup, steps, a_max);
		std::memcpy(a_data, out.data(), out.size());
		return out.size();
	}
}
