#include "game/SoundSnapshot.h"

#include <cstring>

namespace SoundSnapshot
{
	std::size_t Take(RE::BSAudioManager* a_audio, Row* a_rows, std::size_t a_max, bool* a_more)
	{
		std::size_t count = 0;
		__try {
			for (const auto& [id, sound] : a_audio->soundMap) {
				if (count == a_max) {
					*a_more = true;
					break;
				}
				auto& row = a_rows[count++];
				row.id = id;
				const auto follow = a_audio->movingRefrMap.find(id);
				if (follow == a_audio->movingRefrMap.end() || !follow->second) {
					continue;
				}
				const RE::NiAVObject* node = follow->second.get();
				row.follows = true;
				if (const auto name = node->name.c_str()) {
					strncpy_s(row.node, name, _TRUNCATE);
				}
				for (auto at = node; at && row.chain < row.userData.size(); at = at->parent) {
					const auto data = at->userData;
					row.userData[row.chain] = data;
					if (data) {
						std::uintptr_t head[3];
						std::memcpy(head, reinterpret_cast<const void*>(data), sizeof(head));
						row.formId[row.chain] = static_cast<std::uint32_t>(head[2] >> 32);
					}
					++row.chain;
				}
			}
		} __except (1) {  // EXCEPTION_EXECUTE_HANDLER
			*a_more = true;
		}
		return count;
	}
}
