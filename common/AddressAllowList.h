#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Which source addresses may connect over UDP (sAllowedAddresses in the game's ini, --allowed-addresses on F4MPServer.exe):
// a forwarded port is reachable from anywhere on the internet, and the host may want only their friends' addresses to
// get as far as the password. The list is IPv4 addresses and CIDR ranges ("203.0.113.7, 198.51.100.0/24"), split by
// commas or spaces; ENet here is IPv4 only. An empty list lets every address in, as before the list existed. This
// machine (127.0.0.0/8: the host's own game) is always let in, and Steam connections never come through it.
//
// An entry that can't be read is left out and said (Errors) rather than read as "everyone": a typo never opens the
// port wider. A list that names entries but none it can read is unusable: the server refuses to start with it.
//
// Addresses here are numbers in host byte order (198.51.100.7 is 0xC6336407).
class AddressAllowList
{
public:
	// A game whose address isn't on the list is dropped as it connects with this as the disconnect's data (ENet carries
	// it in the disconnect itself, so no packet waits on the dropped peer and its place is free at once). A game that knows
	// it (ClientConnection::Failure::kNotAllowed) says REFUSAL and tries again in a minute; an older one sees a plain
	// disconnect (0) as before. Not 0, and no other disconnect of ours uses it.
	static constexpr std::uint32_t REFUSED = 0x414C4C57;  // "ALLW"
	// What that game tells its player, in English as a server's refusals are (Text::Reject shows a text it doesn't know as
	// it came).
	static constexpr std::string_view REFUSAL = "The host lets in only the addresses on its list, and yours isn't on it. Ask the host to add it.";

	struct Range
	{
		std::uint32_t base = 0;  // its host bits are zero
		std::uint8_t  bits = 32;  // the prefix length, 0 to 32

		[[nodiscard]] bool Contains(std::uint32_t a_ip) const { return (a_ip & Mask(bits)) == base; }
	};

	// An entry left out, by its place in the list (1 for the first) and why. The entry's own text is not kept: it
	// can be most of someone's address, and players share their logs.
	struct Error
	{
		std::size_t index = 0;
		std::string reason;
	};

	// a_text as the setting holds it.
	[[nodiscard]] static AddressAllowList Parse(std::string_view a_text)
	{
		AddressAllowList list;
		std::size_t      index = 0;
		std::size_t      pos = 0;
		while (pos < a_text.size()) {
			if (IsSeparator(a_text[pos])) {
				++pos;
				continue;
			}
			auto end = pos;
			while (end < a_text.size() && !IsSeparator(a_text[end])) {
				++end;
			}
			const auto entry = a_text.substr(pos, end - pos);
			pos = end;
			++index;
			std::string reason;
			if (const auto range = ParseEntry(entry, reason)) {
				list.ranges.push_back(*range);
			} else {
				list.errors.push_back({ index, std::move(reason) });
			}
		}
		list.entries = index;
		return list;
	}

	// The dotted IPv4 address a_text in host byte order: four decimal parts of 0 to 255, no leading zeros (010 would
	// read as 8 in some tools and 10 in others).
	[[nodiscard]] static std::optional<std::uint32_t> ParseAddress(std::string_view a_text)
	{
		std::string reason;
		return ParseAddress(a_text, reason);
	}

	[[nodiscard]] static constexpr std::uint32_t Mask(std::uint8_t a_bits)
	{
		return a_bits == 0 ? 0u : ~std::uint32_t{ 0 } << (32 - a_bits);
	}

	// 127.0.0.0/8: this machine.
	[[nodiscard]] static constexpr bool IsLoopback(std::uint32_t a_ip) { return (a_ip >> 24) == 127; }

	// The list names no entry at all: every address is let in.
	[[nodiscard]] bool AllowsAll() const { return entries == 0; }

	// Every address it lets in is one the list names (or the list is empty). False: it named entries and none could
	// be read, so it would let in nobody but this machine; the server refuses it.
	[[nodiscard]] bool Usable() const { return entries == 0 || !ranges.empty(); }

	// a_ip (host byte order) may connect.
	[[nodiscard]] bool Allows(std::uint32_t a_ip) const
	{
		if (AllowsAll() || IsLoopback(a_ip)) {
			return true;
		}
		for (const auto& range : ranges) {
			if (range.Contains(a_ip)) {
				return true;
			}
		}
		return false;
	}

	[[nodiscard]] const std::vector<Range>& Ranges() const { return ranges; }
	[[nodiscard]] const std::vector<Error>& Errors() const { return errors; }
	[[nodiscard]] std::size_t               Entries() const { return entries; }

	// One entry ("203.0.113.7" or "198.51.100.0/24"), or nothing with why not in a_reason.
	[[nodiscard]] static std::optional<Range> ParseOne(std::string_view a_entry, std::string& a_reason)
	{
		const auto first = a_entry.find_first_not_of(" \t");
		if (first == std::string_view::npos) {
			a_reason = "no address given";
			return std::nullopt;
		}
		a_entry = a_entry.substr(first, a_entry.find_last_not_of(" \t") - first + 1);
		return ParseEntry(a_entry, a_reason);
	}

	// "203.0.113.7", or "198.51.100.0/24" for a range: as the setting is written.
	[[nodiscard]] static std::string Text(const Range& a_range)
	{
		auto text = Dotted(a_range.base);
		if (a_range.bits != 32) {
			text += "/" + std::to_string(a_range.bits);
		}
		return text;
	}

	// The same with its last part hidden ("203.0.113.x", "198.51.100.x/24"), for the screen and the log.
	[[nodiscard]] static std::string Masked(const Range& a_range)
	{
		auto text = Dotted(a_range.base);
		text = text.substr(0, text.rfind('.') + 1) + "x";
		if (a_range.bits != 32) {
			text += "/" + std::to_string(a_range.bits);
		}
		return text;
	}

	// The list as the setting is written: its entries that could be read, ", " between them ("" when it has none).
	[[nodiscard]] std::string ToText() const
	{
		std::string text;
		for (const auto& range : ranges) {
			text += (text.empty() ? "" : ", ") + Text(range);
		}
		return text;
	}

	// a_range added (false: it is on the list already). Entries that could not be read are dropped: the list is now
	// what ToText says.
	bool Add(const Range& a_range)
	{
		errors.clear();
		entries = ranges.size();
		for (const auto& range : ranges) {
			if (range.base == a_range.base && range.bits == a_range.bits) {
				return false;
			}
		}
		ranges.push_back({ a_range.base & Mask(a_range.bits), a_range.bits });
		entries = ranges.size();
		return true;
	}

	// a_range taken off (false: it was not on the list). The last one taken off leaves an empty list, which lets every
	// address in: the menu and the console say so first.
	bool Remove(const Range& a_range)
	{
		errors.clear();
		const auto before = ranges.size();
		std::erase_if(ranges, [&](const Range& a_entry) { return a_entry.base == a_range.base && a_entry.bits == a_range.bits; });
		entries = ranges.size();
		return ranges.size() != before;
	}

private:
	static std::string Dotted(std::uint32_t a_ip)
	{
		return std::to_string(a_ip >> 24) + "." + std::to_string((a_ip >> 16) & 0xFF) + "." + std::to_string((a_ip >> 8) & 0xFF) + "." + std::to_string(a_ip & 0xFF);
	}

	static constexpr bool IsSeparator(char a_c) { return a_c == ',' || a_c == ' ' || a_c == '\t' || a_c == '\r' || a_c == '\n'; }
	static constexpr bool IsDigit(char a_c) { return a_c >= '0' && a_c <= '9'; }

	static std::optional<std::uint32_t> ParseAddress(std::string_view a_text, std::string& a_reason)
	{
		if (a_text.find(':') != std::string_view::npos) {
			// "::1", "2001:db8::/32" or "203.0.113.7:7779".
			a_reason = a_text.find('.') != std::string_view::npos && a_text.find(':') == a_text.rfind(':') ?
			               "a port is not part of the address (leave out the colon and what follows it)" :
			               "IPv6 addresses are not supported (joins by address are IPv4 only)";
			return std::nullopt;
		}
		std::uint32_t ip = 0;
		std::size_t   pos = 0;
		for (int part = 0; part < 4; ++part) {
			if (part > 0) {
				if (pos >= a_text.size() || a_text[pos] != '.') {
					a_reason = "not an IPv4 address (four numbers with dots between them, like 203.0.113.7)";
					return std::nullopt;
				}
				++pos;
			}
			const auto start = pos;
			unsigned   value = 0;
			while (pos < a_text.size() && IsDigit(a_text[pos]) && pos - start < 4) {
				value = value * 10 + static_cast<unsigned>(a_text[pos] - '0');
				++pos;
			}
			if (pos == start || (pos < a_text.size() && IsDigit(a_text[pos]))) {
				a_reason = "not an IPv4 address (four numbers with dots between them, like 203.0.113.7)";
				return std::nullopt;
			}
			if (value > 255) {
				a_reason = "a part of the address is past 255";
				return std::nullopt;
			}
			if (pos - start > 1 && a_text[start] == '0') {
				a_reason = "a part of the address starts with 0 (write 10, not 010)";
				return std::nullopt;
			}
			ip = (ip << 8) | value;
		}
		if (pos != a_text.size()) {
			a_reason = "not an IPv4 address (four numbers with dots between them, like 203.0.113.7)";
			return std::nullopt;
		}
		return ip;
	}

	static std::optional<Range> ParseEntry(std::string_view a_entry, std::string& a_reason)
	{
		const auto slash = a_entry.find('/');
		const auto ip = ParseAddress(a_entry.substr(0, slash), a_reason);
		if (!ip) {
			return std::nullopt;
		}
		std::uint8_t bits = 32;
		if (slash != std::string_view::npos) {
			const auto prefix = a_entry.substr(slash + 1);
			unsigned   value = 0;
			bool       digits = !prefix.empty() && prefix.size() <= 2;
			for (const char c : prefix) {
				digits = digits && IsDigit(c);
				value = value * 10 + static_cast<unsigned>(c - '0');
			}
			if (!digits || value > 32 || (prefix.size() > 1 && prefix.front() == '0')) {
				a_reason = "the range after the / is not a number from 0 to 32";
				return std::nullopt;
			}
			bits = static_cast<std::uint8_t>(value);
		}
		// 198.51.100.7/24 means the range it is in, 198.51.100.0/24.
		return Range{ *ip & Mask(bits), bits };
	}

	std::vector<Range> ranges;
	std::vector<Error> errors;
	std::size_t        entries = 0;
};

// Which refused addresses to log: each at most once a minute, so a stranger knocking all day fills no log. Used on one
// thread (the server's).
class RefusalLog
{
public:
	using Clock = std::chrono::steady_clock;

	static constexpr std::chrono::seconds EVERY{ 60 };
	static constexpr std::size_t          MAX_ADDRESSES = 1024;  // past it, those not logged within EVERY are forgotten

	// Log the refusal of a_ip now.
	[[nodiscard]] bool ShouldLog(std::uint32_t a_ip, Clock::time_point a_now)
	{
		if (const auto it = last.find(a_ip); it != last.end() && a_now - it->second < EVERY) {
			return false;
		}
		if (last.size() >= MAX_ADDRESSES) {
			std::erase_if(last, [&](const auto& a_entry) { return a_now - a_entry.second >= EVERY; });
			if (last.size() >= MAX_ADDRESSES) {
				return false;  // over a thousand addresses within the minute: they are not each worth a line
			}
		}
		last[a_ip] = a_now;
		return true;
	}

	[[nodiscard]] std::size_t Size() const { return last.size(); }

private:
	std::unordered_map<std::uint32_t, Clock::time_point> last;
};
