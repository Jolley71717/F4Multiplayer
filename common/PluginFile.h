#pragma once

#include <cstdint>
#include <cstring>
#include <istream>
#include <string_view>
#include <vector>

// The records of a plugin's file (.esm, .esp, .esl), as far as PluginTalks.h and PluginDoors.h read them.
namespace PluginFile
{
	constexpr std::size_t   HEADER = 24;
	constexpr std::uint32_t COMPRESSED = 0x40000;
	constexpr std::uint32_t MAX_RECORD = 16u << 20;
	constexpr std::uint32_t TOP = 0, QUEST_CHILDREN = 10;

	struct Header
	{
		char          bytes[HEADER]{};
		std::uint32_t U32(std::size_t a_at) const
		{
			std::uint32_t v = 0;
			std::memcpy(&v, bytes + a_at, sizeof(v));
			return v;
		}
		bool Is(std::string_view a_type) const { return std::string_view{ bytes, 4 } == a_type; }
	};

	// Over the next a_size bytes. False: the file ends before. (One on disk is glad to seek past its end, so the last byte is read.)
	inline bool Skip(std::istream& a_file, std::uint64_t a_size)
	{
		return a_size == 0 || (a_file.seekg(static_cast<std::streamoff>(a_size - 1), std::ios::cur) && a_file.get() != std::istream::traits_type::eof());
	}

	// a_visit(type, data, size) for each field; false: one runs past the record's end.
	template <class Visit>
	bool Fields(const std::vector<char>& a_data, Visit a_visit)
	{
		std::uint32_t longer = 0;
		for (std::size_t at = 0; at < a_data.size();) {
			if (a_data.size() - at < 6) {
				return false;
			}
			const std::string_view type{ a_data.data() + at, 4 };
			std::uint16_t          small = 0;
			std::memcpy(&small, a_data.data() + at + 4, sizeof(small));
			const std::size_t size = longer ? longer : small;
			longer = 0;
			at += 6;
			if (size > a_data.size() - at) {
				return false;
			}
			if (type == "XXXX" && size == 4) {  // the next field's size, too long for its own
				std::memcpy(&longer, a_data.data() + at, sizeof(longer));
			} else {
				a_visit(type, a_data.data() + at, size);
			}
			at += size;
		}
		return true;
	}
}
