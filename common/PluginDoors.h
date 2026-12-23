#pragma once

#include "PluginFile.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <functional>
#include <istream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What stands behind the door properties of a plugin's quest, scene and line scripts, read from the plugins' files, and what else
// of theirs a player can be made to activate, as far as it can be told.
//
// A script that has the player activate a door may send them through it, or may only open a gate or lift a bar. The door's
// record says which: a load door has teleport data (XTEL). A plain one can still have a script that moves the player, so the
// scripts on it and on its base are named too, for the classifier to read. The game can't be asked: such a reference is
// often not persistent, and is in memory only near its cell.
//
// A property holds the reference itself, or an alias, filled by a reference (ALFR) or by whatever is tagged so (ALRT) in
// the place of a location alias (ALFA, that one's ALFL): every reference with that tag in the location's list counts.
namespace PluginDoors
{
	struct Key
	{
		std::string   plugin;  // in small letters
		std::uint32_t local = 0;

		auto operator<=>(const Key&) const = default;
	};

	struct Door
	{
		std::string              script, property;
		bool                     told = false;       // every reference it may hold was found, with its base
		bool                     teleports = false;  // one of them is a load door
		std::vector<std::string> scripts;            // on them, on their bases and on the alias, each once
	};

	// A plugin's file by its name, or null.
	using Open = std::function<std::unique_ptr<std::istream>(const std::string&)>;

	namespace Detail
	{
		using namespace PluginFile;

		inline std::string Lower(std::string_view a_text)
		{
			std::string s{ a_text };
			std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		// Script data (VMAD). Past its end every read gives nothing and `bad` stays set.
		struct Vmad
		{
			struct Object
			{
				std::uint32_t form = 0;
				int           alias = -1;
			};
			struct Property
			{
				std::string         name;
				std::vector<Object> objects;
			};
			struct Script
			{
				std::string           name;
				std::vector<Property> properties;
			};

			const char* data;
			std::size_t size;
			std::size_t at = 0;
			int         format = 2;
			bool        bad = false;

			template <class T>
			T Get()
			{
				T v{};
				if (bad || size - at < sizeof(T)) {
					bad = true;
					return v;
				}
				std::memcpy(&v, data + at, sizeof(T));
				at += sizeof(T);
				return v;
			}
			std::uint8_t  U8() { return Get<std::uint8_t>(); }
			std::uint16_t U16() { return Get<std::uint16_t>(); }
			std::uint32_t U32() { return Get<std::uint32_t>(); }
			std::string   Text()
			{
				const std::size_t n = U16();
				if (bad || size - at < n) {
					bad = true;
					return {};
				}
				std::string s{ data + at, n };
				at += n;
				return s;
			}
			Object ReadObject()
			{
				Object o;
				if (format == 1) {
					o.form = U32();
					o.alias = Get<std::int16_t>();
					U16();
				} else {
					U16();
					o.alias = Get<std::int16_t>();
					o.form = U32();
				}
				return o;
			}
			void Value(int a_type, std::vector<Object>* a_into, int a_depth = 0)
			{
				if (bad || a_depth > 8) {
					bad = true;
					return;
				}
				const auto members = [&] {
					for (auto n = U32(); n > 0 && !bad; --n) {
						Text();
						const auto type = U8();
						U8();
						Value(type, nullptr, a_depth + 1);
					}
				};
				if (a_type == 0) {
					return;
				}
				if (a_type == 1) {
					const auto o = ReadObject();
					if (a_into && !bad) {
						a_into->push_back(o);
					}
				} else if (a_type == 2) {
					Text();
				} else if (a_type == 3 || a_type == 4) {
					U32();
				} else if (a_type == 5) {
					U8();
				} else if (a_type == 6) {
					const auto type = U8();
					Value(type, a_into, a_depth + 1);
				} else if (a_type == 7) {
					members();
				} else if (a_type >= 11 && a_type <= 16) {
					for (auto n = U32(); n > 0 && !bad; --n) {
						Value(a_type - 10, a_into, a_depth + 1);
					}
				} else if (a_type == 17) {
					for (auto n = U32(); n > 0 && !bad; --n) {
						members();
					}
				} else {
					bad = true;
				}
			}
			Script ReadScript()
			{
				Script s;
				s.name = Text();
				if (s.name.empty()) {
					return s;
				}
				U8();
				for (auto n = U16(); n > 0 && !bad; --n) {
					Property p;
					p.name = Text();
					const auto type = U8();
					U8();
					Value(type, &p.objects);
					s.properties.push_back(std::move(p));
				}
				return s;
			}
			std::vector<Script> Scripts()
			{
				std::vector<Script> all;
				for (auto n = U16(); n > 0 && !bad; --n) {
					all.push_back(ReadScript());
				}
				return all;
			}
			std::vector<Script> Begin()
			{
				U16();
				format = U16();
				return Scripts();
			}
		};

		// The file from front to back, in large pieces.
		class Walk
		{
		public:
			explicit Walk(std::istream& a_file) :
				_file(a_file), _buffer(1 << 20) {}

			bool Read(char* a_into, std::size_t a_size)
			{
				while (a_size > 0) {
					if (_at == _end && !Fill()) {
						return false;
					}
					const auto n = (std::min)(a_size, _end - _at);
					std::memcpy(a_into, _buffer.data() + _at, n);
					a_into += n;
					a_size -= n;
					_at += n;
				}
				return true;
			}
			bool Skip(std::size_t a_size)
			{
				if (a_size <= _end - _at) {
					_at += a_size;
					return true;
				}
				a_size -= _end - _at;
				_at = _end = 0;
				// a file on disk is glad to seek past its end: the last byte to skip has to be there
				if (!_file.seekg(static_cast<std::streamoff>(a_size - 1), std::ios::cur) || !Fill()) {
					return false;
				}
				_at = 1;
				return true;
			}
			bool          AtEnd() { return _at == _end && !Fill(); }
			std::uint64_t At() const { return _before + _at; }  // bytes read or skipped until now

		private:
			bool Fill()
			{
				_before = static_cast<std::uint64_t>(static_cast<std::streamoff>(_file.tellg()));
				_file.read(_buffer.data(), static_cast<std::streamsize>(_buffer.size()));
				_at = 0;
				_end = static_cast<std::size_t>(_file.gcount());
				_file.clear();
				return _end > 0;
			}

			std::istream&     _file;
			std::vector<char> _buffer;
			std::size_t       _at = 0, _end = 0;
			std::uint64_t     _before = 0;  // where in the file the buffer begins
		};

		// Each record of the types asked for, in the groups named so at the top: a_visit(type, form, fields' bytes, the
		// file's own key of a form in it). A compressed one, or one with another flag of a_odd, has null for its bytes, or goes to
		// a_packed(form, bytes) as it is. False: the file can't be read, or not to its end, or it ends before one of its groups does.
		template <class Visit>
		bool Records(std::istream& a_file, const std::string& a_plugin, const std::set<std::string>& a_groups, const std::set<std::string>& a_types, Visit a_visit,
			const std::function<void(const Key&, const std::vector<char>&)>& a_packed = {}, std::uint32_t a_odd = COMPRESSED)
		{
			Walk              walk{ a_file };
			Header            header;
			std::vector<char> data;
			const auto        body = [&](std::uint32_t a_size) {
                if (a_size > MAX_RECORD) {
                    return false;
                }
                data.resize(a_size);
                return walk.Read(data.data(), a_size);
			};
			if (!walk.Read(header.bytes, HEADER) || !header.Is("TES4") || !body(header.U32(4))) {
				return false;
			}
			std::vector<std::string> masters;
			Fields(data, [&](std::string_view a_type, const char* a_data, std::size_t a_size) {
				if (a_type == "MAST" && a_size > 0) {
					masters.push_back(Lower(std::string_view{ a_data, strnlen(a_data, a_size) }));
				}
			});
			const auto key = [&](std::uint32_t a_form) {
				const auto index = a_form >> 24;
				return Key{ index < masters.size() ? masters[index] : a_plugin, a_form & 0xFFFFFF };
			};
			std::uint64_t groupsEnd = 0;
			while (!walk.AtEnd()) {
				if (!walk.Read(header.bytes, HEADER)) {
					return false;
				}
				if (header.Is("GRUP")) {
					if (header.U32(4) < HEADER) {
						return false;
					}
					groupsEnd = (std::max)(groupsEnd, walk.At() - HEADER + header.U32(4));
					if (header.U32(12) == TOP && !a_groups.contains(std::string{ header.bytes + 8, 4 }) && !walk.Skip(header.U32(4) - HEADER)) {
						return false;
					}
					continue;  // what a group within holds follows
				}
				const std::string type{ header.bytes, 4 };
				const auto        size = header.U32(4), flags = header.U32(8), form = header.U32(12);
				const bool packed = (flags & a_odd) != 0;
				const bool read = a_types.contains(type) && (!packed || a_packed);
				if (!(read ? body(size) : walk.Skip(size))) {
					return false;
				}
				if (read && packed) {
					a_packed(key(form), data);
				} else if (a_types.contains(type)) {
					a_visit(type, key(form), read ? &data : nullptr, key);
				}
			}
			return walk.At() >= groupsEnd;
		}

		inline std::uint32_t U32At(const char* a_data)
		{
			std::uint32_t v = 0;
			std::memcpy(&v, a_data, sizeof(v));
			return v;
		}

		inline bool IsDoorName(std::string_view a_name) { return Lower(a_name).find("door") != std::string::npos; }

		struct Alias
		{
			std::vector<std::string> scripts;
			std::uint32_t            forced = 0;  // ALFR, or a location alias's ALFL
			std::set<std::uint32_t>  tags;        // ALRT
			int                      in = -1;     // ALFA
			bool                     other = false;  // filled some other way
		};

		// A property as the file has it: what it may hold is known once the locations are read.
		struct Held
		{
			std::string              script, property;
			std::set<Key>            refs;
			std::vector<std::string> scripts;
			std::vector<std::pair<Key, std::set<Key>>> places;  // a location, and the tags looked for in it
			bool                     told = true;
		};

		struct Placed
		{
			bool                     teleports = false;
			std::optional<Key>       base;
			std::vector<std::string> scripts;
		};
	}

	// The doors of a plugin's scripts. A scene's and a line's too. Those whose record can't be read are not told.
	inline std::vector<Door> Find(const std::string& a_plugin, const Open& a_open)
	{
		using namespace Detail;
		const auto        plugin = Lower(a_plugin);
		bool              cut = false;  // a file couldn't be read to its end: what is missing may be the very door
		std::vector<Held> all;
		{
			const auto file = a_open(plugin);
			if (!file) {
				return {};
			}
			cut = !Records(*file, plugin, { "QUST" }, { "QUST", "SCEN", "INFO" }, [&](const std::string& a_type, const Key& a_self, const std::vector<char>* a_data, const auto& a_key) {
				if (!a_data) {
					return;
				}
				std::vector<Vmad::Script> scripts;
				std::map<int, Alias>      aliases;
				std::map<int, std::vector<std::string>> aliasScripts;
				Alias*                    alias = nullptr;
				bool                      bad = false;
				Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
					if (a_field == "VMAD") {
						Vmad v{ a_bytes, a_size };
						scripts = v.Begin();
						if (v.at < v.size && !v.bad) {
							v.U8();
							if (a_type == "QUST") {
								const auto rows = v.U16();
								scripts.push_back(v.ReadScript());
								for (auto n = rows; n > 0 && !v.bad; --n) {
									v.U16();
									v.U16();
									v.U32();
									v.U8();
									v.Text();
									v.Text();
								}
								for (auto n = v.U16(); n > 0 && !v.bad; --n) {
									const auto o = v.ReadObject();
									v.U16();
									v.format = v.U16();
									for (const auto& s : v.Scripts()) {
										aliasScripts[o.alias].push_back(s.name);
									}
								}
							} else {
								v.U8();
								scripts.push_back(v.ReadScript());
							}
						}
						bad = v.bad;
					} else if (a_type == "QUST" && a_size >= 4) {
						const auto value = U32At(a_bytes);
						if (a_field == "ALST" || a_field == "ALLS" || a_field == "ALCS") {
							alias = &aliases[static_cast<int>(value)];
							alias->other = a_field == "ALCS";
						} else if (alias && (a_field == "ALFR" || a_field == "ALFL")) {
							alias->forced = value;
						} else if (alias && a_field == "ALFA") {
							alias->in = static_cast<int>(value);
						} else if (alias && a_field == "ALRT") {
							for (std::size_t k = 0; k + 4 <= a_size; k += 4) {
								alias->tags.insert(U32At(a_bytes + k));
							}
						}
					}
				});
				for (const auto& script : scripts) {
					for (const auto& p : script.properties) {
						if (p.objects.empty()) {
							continue;
						}
						Held held{ script.name, p.name };
						held.told = !bad;
						for (const auto& o : p.objects) {
							if (o.alias < 0) {
								if (o.form) {
									held.refs.insert(a_key(o.form));
								}
								continue;
							}
							// an alias of another quest, or one filled as the quest starts by conditions: it can't be told
							const auto it = aliases.find(o.alias);
							if (a_type != "QUST" || a_key(o.form) != a_self || it == aliases.end() || it->second.other) {
								held.told = false;
								continue;
							}
							const auto& a = it->second;
							if (const auto s = aliasScripts.find(o.alias); s != aliasScripts.end()) {
								held.scripts.insert(held.scripts.end(), s->second.begin(), s->second.end());
							}
							if (a.forced) {
								held.refs.insert(a_key(a.forced));
							} else if (const auto place = aliases.find(a.in); place != aliases.end() && place->second.forced && !a.tags.empty()) {
								std::set<Key> tags;
								for (const auto tag : a.tags) {
									tags.insert(a_key(tag));
								}
								held.places.emplace_back(a_key(place->second.forced), std::move(tags));
							} else {
								held.told = false;
							}
						}
						all.push_back(std::move(held));
					}
				}
			});
		}
		if (all.empty()) {
			return {};
		}

		// Then the places, the references and their bases, each in the plugin that made it; the quest's own plugin may
		// change another's record, so it is read last and wins.
		const auto each = [&](std::set<std::string> a_plugins, const std::set<std::string>& a_groups, const std::set<std::string>& a_types, const auto& a_visit) {
			a_plugins.erase(plugin);
			std::vector<std::string> order{ a_plugins.begin(), a_plugins.end() };
			order.push_back(plugin);
			for (const auto& p : order) {
				if (const auto file = a_open(p)) {
					cut = !Records(*file, p, a_groups, a_types, a_visit) || cut;
				}
			}
		};
		std::set<std::string> from;
		for (const auto& held : all) {
			for (const auto& [place, tags] : held.places) {
				from.insert(place.plugin);
			}
		}
		if (!from.empty()) {
			std::map<Key, std::set<std::pair<Key, Key>>> tagged;  // a location -> tag and reference
			std::set<Key>                                unread;
			each(from, { "LCTN" }, { "LCTN" }, [&](const std::string&, const Key& a_self, const std::vector<char>* a_data, const auto& a_key) {
				if (!a_data) {
					unread.insert(a_self);
					return;
				}
				Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
					if (a_field == "LCSR" || a_field == "ACSR") {  // the tag, the reference, its world or cell, its square
						for (std::size_t k = 0; k + 16 <= a_size; k += 16) {
							tagged[a_self].emplace(a_key(U32At(a_bytes + k)), a_key(U32At(a_bytes + k + 4)));
						}
					}
				});
			});
			for (auto& held : all) {
				for (const auto& [place, tags] : held.places) {
					bool any = false;
					for (const auto& [tag, ref] : tagged[place]) {
						if (tags.contains(tag)) {
							held.refs.insert(ref);
							any = true;
						}
					}
					held.told = held.told && any && !unread.contains(place);
				}
			}
		}

		std::map<Key, Placed> refs;
		std::set<Key>         wanted, chained;  // chained: activating it activates others
		from.clear();
		for (const auto& held : all) {
			if (held.told) {
				for (const auto& ref : held.refs) {
					wanted.insert(ref);
					from.insert(ref.plugin);
				}
			}
		}
		if (!wanted.empty()) {
			each(from, { "CELL", "WRLD" }, { "REFR" }, [&](const std::string&, const Key& a_self, const std::vector<char>* a_data, const auto& a_key) {
				const bool ours = wanted.contains(a_self);
				if (!a_data) {
					if (ours) {
						refs[a_self] = {};  // no base: not told, whatever its master says of it
					}
					return;
				}
				Placed placed;
				Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
					if (a_field == "XAPR" && a_size >= 4) {
						if (const auto parent = a_key(U32At(a_bytes)); wanted.contains(parent)) {
							chained.insert(parent);
						}
					} else if (ours && a_field == "NAME" && a_size >= 4) {
						placed.base = a_key(U32At(a_bytes));
					} else if (ours && a_field == "XTEL") {
						placed.teleports = true;
					} else if (ours && a_field == "VMAD") {
						Vmad v{ a_bytes, a_size };
						for (const auto& s : v.Begin()) {
							placed.scripts.push_back(s.name);
						}
						if (v.bad) {
							placed.scripts.emplace_back("(script data that can't be read)");
						}
					}
				});
				if (ours) {
					refs[a_self] = std::move(placed);
				}
			});
		}

		std::map<Key, std::vector<std::string>> bases;
		wanted.clear();
		from.clear();
		for (const auto& [key, placed] : refs) {
			if (placed.base) {
				wanted.insert(*placed.base);
				from.insert(placed.base->plugin);
			}
		}
		if (!wanted.empty()) {
			const std::set<std::string> kinds{ "DOOR", "ACTI", "MSTT", "STAT" };  // what else may be activated can't be told
			each(from, kinds, kinds, [&](const std::string&, const Key& a_self, const std::vector<char>* a_data, const auto&) {
				if (!wanted.contains(a_self)) {
					return;
				}
				if (!a_data) {
					bases.erase(a_self);
					return;
				}
				std::vector<std::string> scripts;
				Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
					if (a_field == "VMAD") {
						Vmad v{ a_bytes, a_size };
						for (const auto& s : v.Begin()) {
							scripts.push_back(s.name);
						}
						if (v.bad) {
							scripts.emplace_back("(script data that can't be read)");
						}
					}
				});
				bases[a_self] = std::move(scripts);
			});
		}

		std::vector<Door> doors;
		for (auto& held : all) {
			Door door{ held.script, held.property,  // a door by its name, or by its record: a load door is one whatever the property is called
				 held.told && !held.refs.empty() && !cut, false, std::move(held.scripts) };
			for (const auto& key : held.refs) {
				const auto ref = refs.find(key);
				const auto base = ref == refs.end() || !ref->second.base ? bases.end() : bases.find(*ref->second.base);
				if (base == bases.end() || chained.contains(key)) {
					door.told = false;
				}
				if (ref != refs.end()) {
					door.teleports = door.teleports || ref->second.teleports;
					door.scripts.insert(door.scripts.end(), ref->second.scripts.begin(), ref->second.scripts.end());
				}
				if (base != bases.end()) {
					door.scripts.insert(door.scripts.end(), base->second.begin(), base->second.end());
				}
			}
			if (!door.teleports && !door.told && !IsDoorName(held.property)) {
				continue;  // a marker, a person, a faction: nothing here says what activating it does
			}
			std::erase(door.scripts, std::string{});
			std::ranges::sort(door.scripts);
			door.scripts.erase(std::ranges::unique(door.scripts).begin(), door.scripts.end());
			doors.push_back(std::move(door));
		}
		return doors;
	}
}
