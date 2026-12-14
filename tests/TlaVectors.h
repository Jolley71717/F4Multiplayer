#pragma once

// Test vectors from a TLA+ spec's behaviours (tools/tla/vectors.py; specs/tla/README.md, "Model-driven tests of the
// code"): traces of steps, each a line of fields separated by " | ". A test replays each trace against the real code and
// checks after every step that the code agrees with the model.
//
// The committed set is a generated header (tests/<Spec>Vectors.h). F4MP_TLA_VECTORS_<Spec> names a text file of the same
// lines (tools/tla/vectors.py <Spec> --out <file>) to replay instead, for a bigger run than the committed one.

#include <cstdlib>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace TlaVectors
{
	struct Step
	{
		std::string              text;    // the line, for a failure's message
		std::vector<std::string> fields;  // split at " | ", each trimmed
	};

	struct Trace
	{
		std::string       name;  // "trace <k> <model>"
		std::vector<Step> steps;
	};

	inline std::string_view Trim(std::string_view a_text)
	{
		while (!a_text.empty() && (a_text.front() == ' ' || a_text.front() == '\r' || a_text.front() == '\t')) {
			a_text.remove_prefix(1);
		}
		while (!a_text.empty() && (a_text.back() == ' ' || a_text.back() == '\r' || a_text.back() == '\t')) {
			a_text.remove_suffix(1);
		}
		return a_text;
	}

	// a_text cut at every a_sep, each piece trimmed (empty pieces kept: a field may be empty).
	inline std::vector<std::string> Split(std::string_view a_text, std::string_view a_sep)
	{
		std::vector<std::string> out;
		for (;;) {
			const auto at = a_text.find(a_sep);
			out.emplace_back(Trim(a_text.substr(0, at)));
			if (at == std::string_view::npos) {
				return out;
			}
			a_text.remove_prefix(at + a_sep.size());
		}
	}

	// The words of a_text (separated by spaces; none if it is empty).
	inline std::vector<std::string> Words(std::string_view a_text)
	{
		std::vector<std::string> out;
		for (const auto& word : Split(Trim(a_text), " ")) {
			if (!word.empty()) {
				out.push_back(word);
			}
		}
		return out;
	}

	inline std::vector<Trace> Parse(std::span<const std::string> a_lines)
	{
		std::vector<Trace> out;
		for (const auto& raw : a_lines) {
			const auto line = Trim(raw);
			if (line.empty() || line.front() == '#') {
				continue;
			}
			if (line.starts_with("trace ")) {
				out.push_back({ std::string{ line }, {} });
				continue;
			}
			if (out.empty()) {
				out.push_back({ "trace (unnamed)", {} });
			}
			out.back().steps.push_back({ std::string{ line }, Split(line, " | ") });
		}
		return out;
	}

	// a_spec's traces: F4MP_TLA_VECTORS_<a_spec>'s file if it is set (a_source then says so), else a_committed.
	inline std::vector<Trace> Load(std::string_view a_spec, std::span<const std::string_view> a_committed, std::string& a_source)
	{
		std::vector<std::string> lines;
		std::string              file;
		const auto               variable = "F4MP_TLA_VECTORS_" + std::string{ a_spec };
#ifdef _WIN32
		char*       value = nullptr;
		std::size_t size = 0;
		if (_dupenv_s(&value, &size, variable.c_str()) == 0 && value) {
			file = value;
			std::free(value);
		}
#else
		if (const auto* value = std::getenv(variable.c_str())) {
			file = value;
		}
#endif
		if (!file.empty()) {
			std::ifstream in{ file };
			for (std::string line; std::getline(in, line);) {
				lines.push_back(line);
			}
			a_source = variable + " (" + std::to_string(lines.size()) + " lines)";
		} else {
			lines.assign(a_committed.begin(), a_committed.end());
			a_source = "the committed vectors";
		}
		return Parse(lines);
	}
}
