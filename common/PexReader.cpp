#include "PexReader.h"

#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>

namespace Pex
{
	namespace
	{
		struct Short : std::runtime_error
		{
			using std::runtime_error::runtime_error;
		};

		// questscan's GearScan.R: little-endian reads, strings by the file's string table
		struct Reader
		{
			std::span<const std::byte> bytes;
			std::size_t                at = 0;
			std::vector<std::string>   strings;

			void Need(std::size_t a_count) const
			{
				if (at > bytes.size() || bytes.size() - at < a_count) {
					throw Short{ std::format("cut short at byte {}", at) };
				}
			}

			template <class T>
			T Get()
			{
				Need(sizeof(T));
				T value{};
				std::memcpy(&value, bytes.data() + at, sizeof(T));
				at += sizeof(T);
				if constexpr (std::endian::native == std::endian::big) {
					value = std::byteswap(value);
				}
				return value;
			}

			std::uint8_t  U8() { return Get<std::uint8_t>(); }
			std::uint16_t U16() { return Get<std::uint16_t>(); }
			std::uint32_t U32() { return Get<std::uint32_t>(); }
			std::uint64_t U64() { return Get<std::uint64_t>(); }
			void          Skip(std::size_t a_count)
			{
				Need(a_count);
				at += a_count;
			}

			// a string written in place (a 16-bit length, then its bytes); as .NET's ASCII decoding, a byte past 0x7F reads as ?
			std::string W()
			{
				const auto  n = U16();
				Need(n);
				std::string text(n, '?');
				for (std::size_t k = 0; k < n; ++k) {
					const auto b = std::to_integer<unsigned char>(bytes[at + k]);
					text[k] = b < 0x80 ? static_cast<char>(b) : '?';
				}
				at += n;
				return text;
			}

			const std::string& Str()
			{
				const auto index = U16();
				if (index >= strings.size()) {
					throw Short{ std::format("string {} of {}", index, strings.size()) };
				}
				return strings[index];
			}

			std::string Var()
			{
				const auto type = U8();
				switch (type) {
				case 0:
					return "None";
				case 1:
					return Str();
				case 2:
					return "\"" + Str() + "\"";
				case 3:
					return std::to_string(static_cast<std::int32_t>(U32()));
				case 4:
					return FloatText(std::bit_cast<float>(U32()));
				case 5:
					return U8() != 0 ? "True" : "False";
				default:
					throw Short{ std::format("var type {}", type) };
				}
			}
		};

		Function ReadFunction(Reader& a_r, std::string_view a_object, std::string_view a_state, std::string a_name)
		{
			Function f{ std::string{ a_object }, std::string{ a_state }, std::move(a_name) };
			a_r.U16();  // return type
			a_r.U16();  // doc string
			a_r.U32();  // user flags
			a_r.U8();   // flags
			const auto params = a_r.U16();
			for (std::uint16_t k = 0; k < params; ++k) {
				auto name = a_r.Str();
				f.types.emplace_back(name, a_r.Str());
				f.params.push_back(std::move(name));
			}
			const auto locals = a_r.U16();
			for (std::uint16_t k = 0; k < locals; ++k) {
				auto name = a_r.Str();
				f.types.emplace_back(std::move(name), a_r.Str());
			}
			const auto count = a_r.U16();
			f.code.reserve(count);
			for (std::uint16_t k = 0; k < count; ++k) {
				Instr i{ a_r.U8() };
				if (i.op >= ARGS.size()) {
					throw Short{ std::format("opcode {}", i.op) };
				}
				for (std::uint8_t a = 0; a < ARGS[i.op]; ++a) {
					i.args.push_back(a_r.Var());
				}
				if (i.op == kCallMethod || i.op == kCallParent || i.op == kCallStatic) {
					const auto passed = a_r.Var();
					int        n = 0;
					const auto [end, error] = std::from_chars(passed.data(), passed.data() + passed.size(), n);
					if (error != std::errc{} || end != passed.data() + passed.size() || n < 0) {
						throw Short{ std::format("call argument count {}", passed) };
					}
					for (int a = 0; a < n; ++a) {
						i.args.push_back(a_r.Var());
					}
				}
				f.code.push_back(std::move(i));
			}
			return f;
		}
	}

	std::string FloatText(float a_value)
	{
		if (std::isnan(a_value)) {
			return "NaN";
		}
		if (std::isinf(a_value)) {
			return a_value > 0 ? "Infinity" : "-Infinity";
		}
		if (a_value == 0.0f) {
			return "0";  // .NET Framework writes -0 as 0
		}
		// "G" with float's seven digits: fixed notation for an exponent from -5 to 6, else d.ddddddE+xx, trailing zeros dropped
		return std::format("{:.7G}", static_cast<double>(a_value));
	}

	std::optional<Script> Read(std::span<const std::byte> a_bytes, std::string* a_error)
	{
		try {
			Reader r{ a_bytes };
			if (r.U32() != 0xFA57C0DE) {
				throw Short{ "not a .pex (no FA57C0DE)" };
			}
			r.U8();   // major
			r.U8();   // minor
			r.U16();  // game
			r.U64();  // compiled
			r.W();    // source
			r.W();    // user
			r.W();    // machine
			const auto strings = r.U16();
			r.strings.reserve(strings);
			for (std::uint16_t k = 0; k < strings; ++k) {
				r.strings.push_back(r.W());
			}
			if (r.U8() != 0) {  // debug info
				r.U64();
				const auto functions = r.U16();
				for (std::uint16_t k = 0; k < functions; ++k) {
					r.U16();
					r.U16();
					r.U16();
					r.U8();
					r.Skip(2 * static_cast<std::size_t>(r.U16()));
				}
				const auto groups = r.U16();
				for (std::uint16_t k = 0; k < groups; ++k) {
					r.U16();
					r.U16();
					r.U16();
					r.U32();
					r.Skip(2 * static_cast<std::size_t>(r.U16()));
				}
				const auto orders = r.U16();
				for (std::uint16_t k = 0; k < orders; ++k) {
					r.U16();
					r.U16();
					r.Skip(2 * static_cast<std::size_t>(r.U16()));
				}
			}
			const auto userFlags = r.U16();
			for (std::uint16_t k = 0; k < userFlags; ++k) {
				r.U16();
				r.U8();
			}
			Script     script;
			const auto objects = r.U16();
			for (std::uint16_t o = 0; o < objects; ++o) {
				Object obj;
				obj.name = r.Str();
				r.U32();  // size
				obj.parent = r.Str();
				r.U16();  // doc string
				r.U8();   // const
				r.U32();  // user flags
				r.U16();  // auto state
				const auto structs = r.U16();
				for (std::uint16_t s = 0; s < structs; ++s) {
					r.U16();
					const auto members = r.U16();
					for (std::uint16_t m = 0; m < members; ++m) {
						r.U16();
						r.U16();
						r.U32();
						r.Var();
						r.U8();
						r.U16();
					}
				}
				const auto variables = r.U16();
				for (std::uint16_t v = 0; v < variables; ++v) {
					auto name = r.Str();
					obj.types.emplace_back(std::move(name), r.Str());
					r.U32();
					r.Var();  // its default
					r.U8();
				}
				const auto properties = r.U16();
				for (std::uint16_t p = 0; p < properties; ++p) {
					auto name = r.Str();
					obj.types.emplace_back(name, r.Str());
					r.U16();
					r.U32();
					const auto flags = r.U8();
					if (flags & 4) {
						r.U16();  // its auto variable
					} else {
						if (flags & 1) {
							ReadFunction(r, obj.name, "", name + ".get");
						}
						if (flags & 2) {
							ReadFunction(r, obj.name, "", name + ".set");
						}
					}
				}
				const auto states = r.U16();
				for (std::uint16_t s = 0; s < states; ++s) {
					const auto state = r.Str();
					const auto functions = r.U16();
					for (std::uint16_t k = 0; k < functions; ++k) {
						auto name = r.Str();
						script.functions.push_back(ReadFunction(r, obj.name, state, std::move(name)));
					}
				}
				script.objects.push_back(std::move(obj));
			}
			return script;
		} catch (const Short& e) {
			if (a_error) {
				*a_error = e.what();
			}
			return std::nullopt;
		}
	}
}
