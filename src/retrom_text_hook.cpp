/*
 * This file is part of EasyRPG Player.
 *
 * EasyRPG Player is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * EasyRPG Player is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with EasyRPG Player. If not, see <http://www.gnu.org/licenses/>.
 */

#include "retrom_text_hook.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <utility>

#include <lcf/data.h>
#include <lcf/rpg/eventcommand.h>
#include <lcf/rpg/map.h>
#include <lcf/rpg/mapinfo.h>
#include <lcf/rpg/terms.h>

#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
#include "output.h"
#include "player.h"
#endif

namespace RetromTextHook {

namespace {

constexpr char kMagic[8] = {'R', 'T', 'X', 'T', 'T', 'H', 'K', '1'};
constexpr size_t kHeaderMinBytes = 28u;
constexpr uint32_t kMaxSectionEntries = 2000000u;
constexpr uint32_t kMaxStringBytes = 1048576u;

constexpr std::string_view kYenUtf8 = "\xC2\xA5";           // U+00A5 ¥
constexpr std::string_view kFullwidthSpace = "\xE3\x80\x80"; // U+3000 　
constexpr std::string_view kBracketOpen = "\xE3\x80\x90";    // U+3010 【
constexpr std::string_view kBracketClose = "\xE3\x80\x91";   // U+3011 】

inline uint32_t ReadU32LE(const uint8_t* ptr) {
	return static_cast<uint32_t>(ptr[0]) |
		(static_cast<uint32_t>(ptr[1]) << 8) |
		(static_cast<uint32_t>(ptr[2]) << 16) |
		(static_cast<uint32_t>(ptr[3]) << 24);
}

bool IsValidUtf8(const uint8_t* data, size_t len) {
	size_t i = 0;
	while (i < len) {
		const uint8_t c1 = data[i];
		if (c1 < 0x80u) {
			++i;
			continue;
		}
		if (c1 >= 0xC2u && c1 <= 0xDFu) {
			if (i + 1u >= len) {
				return false;
			}
			const uint8_t c2 = data[i + 1u];
			if ((c2 & 0xC0u) != 0x80u) {
				return false;
			}
			i += 2u;
			continue;
		}
		if (c1 >= 0xE0u && c1 <= 0xEFu) {
			if (i + 2u >= len) {
				return false;
			}
			const uint8_t c2 = data[i + 1u];
			const uint8_t c3 = data[i + 2u];
			if (c1 == 0xE0u) {
				if (c2 < 0xA0u || c2 > 0xBFu) {
					return false;
				}
			} else if (c1 == 0xEDu) {
				if (c2 < 0x80u || c2 > 0x9Fu) {
					return false;
				}
			} else {
				if ((c2 & 0xC0u) != 0x80u) {
					return false;
				}
			}
			if ((c3 & 0xC0u) != 0x80u) {
				return false;
			}
			i += 3u;
			continue;
		}
		if (c1 >= 0xF0u && c1 <= 0xF4u) {
			if (i + 3u >= len) {
				return false;
			}
			const uint8_t c2 = data[i + 1u];
			const uint8_t c3 = data[i + 2u];
			const uint8_t c4 = data[i + 3u];
			if (c1 == 0xF0u) {
				if (c2 < 0x90u || c2 > 0xBFu) {
					return false;
				}
			} else if (c1 == 0xF4u) {
				if (c2 < 0x80u || c2 > 0x8Fu) {
					return false;
				}
			} else {
				if ((c2 & 0xC0u) != 0x80u) {
					return false;
				}
			}
			if ((c3 & 0xC0u) != 0x80u || (c4 & 0xC0u) != 0x80u) {
				return false;
			}
			i += 4u;
			continue;
		}
		return false;
	}
	return true;
}

bool ReadString(const uint8_t* data, size_t size, size_t& pos, std::string& out) {
	if (size - pos < 4u) {
		return false;
	}
	const uint32_t len = ReadU32LE(data + pos);
	pos += 4u;
	if (len > kMaxStringBytes || size - pos < len) {
		return false;
	}
	if (!IsValidUtf8(data + pos, len)) {
		return false;
	}
	out.assign(reinterpret_cast<const char*>(data + pos), len);
	pos += len;
	return true;
}

bool ReadSection(
	const uint8_t* data,
	size_t size,
	size_t& pos,
	std::unordered_map<std::string, std::string>& out,
	bool skip_identity)
{
	if (size - pos < 4u) {
		return false;
	}
	const uint32_t count = ReadU32LE(data + pos);
	pos += 4u;
	if (count > kMaxSectionEntries || count > (size - pos) / 8u) {
		return false;
	}
	out.clear();
	out.reserve(count);

	std::string key;
	std::string val;
	for (uint32_t i = 0; i < count; ++i) {
		if (!ReadString(data, size, pos, key) || !ReadString(data, size, pos, val)) {
			return false;
		}
		if (key.empty() || val.empty()) {
			continue;
		}
		if (skip_identity && key == val) {
			continue;
		}
		out[key] = val;
	}
	return true;
}

std::string ToLowerAscii(std::string_view input) {
	std::string out(input);
	for (char& ch : out) {
		if (ch >= 'A' && ch <= 'Z') {
			ch = static_cast<char>(ch - 'A' + 'a');
		}
	}
	return out;
}

bool EndsWithSv(std::string_view value, std::string_view suffix) {
	return value.size() >= suffix.size() &&
		value.substr(value.size() - suffix.size()) == suffix;
}

std::string_view TrimAsciiWhitespace(std::string_view s) {
	size_t start = 0;
	while (start < s.size()) {
		const unsigned char c = static_cast<unsigned char>(s[start]);
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			++start;
		} else {
			break;
		}
	}
	size_t end = s.size();
	while (end > start) {
		const unsigned char c = static_cast<unsigned char>(s[end - 1u]);
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			--end;
		} else {
			break;
		}
	}
	return s.substr(start, end - start);
}

std::string NormalizeScriptPath(std::string_view raw) {
	std::string out(TrimAsciiWhitespace(raw));
	for (char& ch : out) {
		if (ch == '\\') {
			ch = '/';
		}
	}
	size_t start = 0;
	while (start < out.size()) {
		if (out[start] == '/') {
			++start;
		} else if (start + 1u < out.size() && out[start] == '.' && out[start + 1u] == '/') {
			start += 2u;
		} else {
			break;
		}
	}
	if (start > 0u) {
		out.erase(0, start);
	}
	return ToLowerAscii(out);
}

bool IsDisallowedScriptPath(std::string_view norm_path) {
	return norm_path.empty() || EndsWithSv(norm_path, ".json");
}

std::string ScriptBasename(std::string_view norm_path) {
	if (IsDisallowedScriptPath(norm_path)) {
		return {};
	}
	const size_t slash = norm_path.rfind('/');
	std::string_view base = (slash == std::string_view::npos) ? norm_path : norm_path.substr(slash + 1u);
	if (IsDisallowedScriptPath(base)) {
		return {};
	}
	return std::string(base);
}

struct WhitespaceSplit {
	std::string_view leading;
	std::string_view core;
	std::string_view trailing;
};

bool IsAsciiSpace(char ch) {
	return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

WhitespaceSplit SplitWhitespace(std::string_view text) {
	size_t start = 0;
	while (start < text.size()) {
		if (IsAsciiSpace(text[start])) {
			++start;
		} else if (start + kFullwidthSpace.size() <= text.size() &&
			text.substr(start, kFullwidthSpace.size()) == kFullwidthSpace) {
			start += kFullwidthSpace.size();
		} else {
			break;
		}
	}

	size_t end = text.size();
	while (end > start) {
		if (IsAsciiSpace(text[end - 1u])) {
			--end;
		} else if (end >= start + kFullwidthSpace.size() &&
			text.substr(end - kFullwidthSpace.size(), kFullwidthSpace.size()) == kFullwidthSpace) {
			end -= kFullwidthSpace.size();
		} else {
			break;
		}
	}

	return {
		text.substr(0, start),
		text.substr(start, end - start),
		text.substr(end)
	};
}

std::string ReplaceAllStr(std::string_view input, std::string_view from, std::string_view to) {
	if (from.empty()) {
		return std::string(input);
	}
	std::string out;
	out.reserve(input.size());
	size_t pos = 0;
	while (pos < input.size()) {
		const size_t found = input.find(from, pos);
		if (found == std::string_view::npos) {
			out.append(input.substr(pos));
			break;
		}
		out.append(input.substr(pos, found - pos));
		out.append(to);
		pos = found + from.size();
	}
	return out;
}

std::string NormalizeLineEndings(std::string_view input) {
	std::string out;
	out.reserve(input.size());
	for (size_t i = 0; i < input.size(); ++i) {
		if (input[i] == '\r') {
			if (i + 1u < input.size() && input[i + 1u] == '\n') {
				++i;
			}
			out.push_back('\n');
		} else {
			out.push_back(input[i]);
		}
	}
	return out;
}

std::vector<std::string> SplitLines(std::string_view input) {
	std::vector<std::string> lines;
	size_t start = 0;
	while (true) {
		const size_t nl = input.find('\n', start);
		if (nl == std::string_view::npos) {
			std::string_view tail = input.substr(start);
			if (!tail.empty() && tail.back() == '\r') {
				tail.remove_suffix(1u);
			}
			lines.emplace_back(tail);
			break;
		}
		std::string_view seg = input.substr(start, nl - start);
		if (!seg.empty() && seg.back() == '\r') {
			seg.remove_suffix(1u);
		}
		lines.emplace_back(seg);
		start = nl + 1u;
	}
	return lines;
}

inline size_t MatchEscapePrefix(std::string_view s, size_t pos) {
	if (pos >= s.size()) {
		return 0u;
	}
	if (s[pos] == '\\') {
		return 1u;
	}
	if (pos + 1u < s.size() &&
		static_cast<uint8_t>(s[pos]) == 0xC2u &&
		static_cast<uint8_t>(s[pos + 1u]) == 0xA5u) {
		return 2u;
	}
	return 0u;
}

inline bool IsRpg2kParamCodeChar(char c) {
	switch (c) {
		case 'C': case 'c':
		case 'S': case 's':
		case 'N': case 'n':
		case 'V': case 'v':
		case 'T': case 't':
		case 'P': case 'p':
		case 'I': case 'i':
		case 'F': case 'f':
			return true;
		default:
			return false;
	}
}

inline bool IsRpg2kSingleCodeChar(char c) {
	switch (c) {
		case '$':
		case '!':
		case '.':
		case '|':
		case '>':
		case '<':
		case '^':
		case '_':
		case '{':
		case '}':
			return true;
		default:
			return false;
	}
}

size_t ScanBracketedPayload(std::string_view s, size_t open_bracket_pos, size_t max_len) {
	if (open_bracket_pos >= s.size() || s[open_bracket_pos] != '[') {
		return 0u;
	}
	int depth = 1;
	size_t i = open_bracket_pos + 1u;
	const size_t limit = std::min(s.size(), open_bracket_pos + max_len);
	while (i < limit) {
		const char c = s[i];
		if (c == '\n' || c == '\r') {
			return 0u;
		}
		if (c == '[') {
			++depth;
			if (depth > 4) {
				return 0u;
			}
		} else if (c == ']') {
			--depth;
			if (depth == 0) {
				return (i + 1u) - open_bracket_pos;
			}
		}
		++i;
	}
	return 0u;
}

// Match an RPG Maker 2000/2003 (or common RM) control code starting at pos.
size_t MatchControlCode(std::string_view s, size_t pos) {
	if (pos >= s.size()) {
		return 0u;
	}

	const size_t esc_len = MatchEscapePrefix(s, pos);
	if (esc_len > 0u) {
		const size_t after = pos + esc_len;
		if (after >= s.size()) {
			return 0u;
		}

		// Double escape: "\\" or "¥¥"
		const size_t next_esc = MatchEscapePrefix(s, after);
		if (next_esc == esc_len) {
			return esc_len * 2u;
		}

		const char ch = s[after];
		if (IsRpg2kSingleCodeChar(ch)) {
			return esc_len + 1u;
		}

		// Single-letter bracketed codes: \C[1], \N[1], \V[2], \S[5], \T[1], etc.
		if (IsRpg2kParamCodeChar(ch) && after + 1u < s.size() && s[after + 1u] == '[') {
			const size_t bracket_len = ScanBracketedPayload(s, after + 1u, 64u);
			if (bracket_len > 0u) {
				return esc_len + 1u + bracket_len;
			}
		}

		// Two-letter bracketed codes (FS/PX/PY)
		if (after + 2u < s.size() && s[after + 2u] == '[') {
			const char c0 = (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 'a' + 'A') : ch;
			const char c1_raw = s[after + 1u];
			const char c1 = (c1_raw >= 'a' && c1_raw <= 'z') ? static_cast<char>(c1_raw - 'a' + 'A') : c1_raw;
			if ((c0 == 'F' && c1 == 'S') || (c0 == 'P' && (c1 == 'X' || c1 == 'Y'))) {
				const size_t bracket_len = ScanBracketedPayload(s, after + 2u, 64u);
				if (bracket_len > 0u) {
					return esc_len + 2u + bracket_len;
				}
			}
		}
		return 0u;
	}

	// ExFont icons: $A-$Z, $a-$z, or Maniac $[...]
	if (s[pos] == '$' && pos + 1u < s.size()) {
		const char next = s[pos + 1u];
		if ((next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z')) {
			return 2u;
		}
		if (next == '[') {
			const size_t bracket_len = ScanBracketedPayload(s, pos + 1u, 32u);
			if (bracket_len > 0u) {
				return 1u + bracket_len;
			}
		}
	}

	return 0u;
}

std::string FormatPad4(int value) {
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%04d", value);
	return std::string(buf);
}

std::vector<std::string> MakeMapFileCandidates(int map_id) {
	const std::string padded = FormatPad4(map_id);
	return {
		"map" + padded + ".lmu",
		"map" + padded + ".po",
		"map" + padded
	};
}

std::vector<std::string> MakeDatabaseFileCandidates() {
	return {
		"rpg_rt.ldb",
		"rpg_rt.ldb.po"
	};
}

std::vector<std::string> MakeTreemapFileCandidates() {
	return {
		"rpg_rt.lmt",
		"rpg_rt.lmt.po"
	};
}

std::vector<std::string> MakeCommonEventFileCandidates() {
	return {
		"rpg_rt.ldb.common.po",
		"rpg_rt.ldb",
		"commonevents"
	};
}

std::vector<std::string> MakeBattleEventFileCandidates() {
	return {
		"rpg_rt.ldb.battle.po",
		"rpg_rt.ldb",
		"troops"
	};
}

std::vector<std::string> MakeCommandIdCandidates(std::string_view prefix, size_t cmd_index) {
	const std::string idx = std::to_string(cmd_index);
	std::vector<std::string> out;
	if (!prefix.empty()) {
		out.push_back(std::string(prefix) + ".cmd" + idx);
		out.push_back(std::string(prefix) + "." + idx);
	} else {
		out.push_back("cmd" + idx);
	}
	return out;
}

bool HasSingleLineSpeakerHeader(std::string_view line, const Table& table) {
	const auto split = SplitWhitespace(line);
	if (split.core.empty()) {
		return false;
	}
	// Strip outer control codes if present (e.g. ¥C[1]【勇者】¥C[0])
	std::string_view candidate = split.core;
	while (true) {
		const size_t code_len = MatchControlCode(candidate, 0);
		if (code_len == 0u || code_len >= candidate.size()) {
			break;
		}
		candidate.remove_prefix(code_len);
	}
	// Strip trailing control codes
	while (!candidate.empty()) {
		size_t last_code_start = std::string_view::npos;
		for (size_t i = 0; i < candidate.size();) {
			const size_t code_len = MatchControlCode(candidate, i);
			if (code_len > 0u) {
				if (i + code_len == candidate.size()) {
					last_code_start = i;
				}
				i += code_len;
			} else {
				++i;
			}
		}
		if (last_code_start == std::string_view::npos) {
			break;
		}
		candidate = candidate.substr(0, last_code_start);
	}
	candidate = SplitWhitespace(candidate).core;
	if (candidate.empty()) {
		return false;
	}
	if (candidate.size() > kBracketOpen.size() + kBracketClose.size() &&
		candidate.substr(0, kBracketOpen.size()) == kBracketOpen &&
		candidate.substr(candidate.size() - kBracketClose.size()) == kBracketClose) {
		return true;
	}
	return table.TranslateSpeaker(candidate).has_value();
}

void TranslateDbField(
	const Table& table,
	const std::vector<std::string>& files,
	const std::string& scoped_id,
	lcf::DBString& field,
	bool prefer_speaker,
	bool normalize_escapes,
	std::string_view target_escape)
{
	if (field.empty()) {
		return;
	}
	std::vector<std::string> ids;
	if (!scoped_id.empty()) {
		ids.push_back(scoped_id);
	}
	auto translated = table.TranslateWithScope(files, ids, std::string_view(field), prefer_speaker);
	if (!translated) {
		return;
	}
	if (normalize_escapes && !target_escape.empty()) {
		*translated = Table::NormalizeOutputEscapes(*translated, target_escape);
	}
	field = lcf::DBString(*translated);
}

} // anonymous namespace

void Table::Reset() {
	active = false;
	font_priority = false;
	speakers.clear();
	by_id_exact.clear();
	by_id_scoped.clear();
	by_id_basename.clear();
	by_text.clear();
	translated_values.clear();
}

void Table::RecordTranslatedValue(std::string_view value) {
	if (value.empty()) {
		return;
	}
	translated_values.emplace(value);
	if (value.find('\r') != std::string_view::npos) {
		translated_values.insert(NormalizeLineEndings(value));
	}
	if (value.find('\\') != std::string_view::npos) {
		translated_values.insert(NormalizeOutputEscapes(value, kYenUtf8));
	}
	if (value.find(kYenUtf8) != std::string_view::npos) {
		translated_values.insert(NormalizeOutputEscapes(value, "\\"));
	}
}

void Table::IndexScopedById(const std::unordered_map<std::string, std::string>& raw_by_id) {
	std::vector<std::string> sorted_keys;
	sorted_keys.reserve(raw_by_id.size());
	for (const auto& kv : raw_by_id) {
		sorted_keys.push_back(kv.first);
	}
	std::sort(sorted_keys.begin(), sorted_keys.end());

	std::unordered_map<std::string, std::string> basename_owner;
	for (const std::string& key : sorted_keys) {
		const size_t nul = key.find('\0');
		if (nul == std::string::npos) {
			continue;
		}
		const std::string_view raw_file(key.data(), nul);
		const std::string_view raw_id(key.data() + nul + 1u, key.size() - nul - 1u);

		const std::string norm_file = NormalizeScriptPath(raw_file);
		if (IsDisallowedScriptPath(norm_file)) {
			continue;
		}
		const std::string norm_id = ToLowerAscii(TrimAsciiWhitespace(raw_id));
		if (norm_id.empty()) {
			continue;
		}

		const auto val_it = raw_by_id.find(key);
		if (val_it == raw_by_id.end() || val_it->second.empty()) {
			continue;
		}
		const std::string& val = val_it->second;

		by_id_exact.emplace(key, val);

		std::string scoped_key;
		scoped_key.reserve(norm_file.size() + 1u + norm_id.size());
		scoped_key.append(norm_file);
		scoped_key.push_back('\0');
		scoped_key.append(norm_id);
		by_id_scoped.emplace(std::move(scoped_key), val);

		const std::string base = ScriptBasename(norm_file);
		if (!base.empty()) {
			std::string base_key;
			base_key.reserve(base.size() + 1u + norm_id.size());
			base_key.append(base);
			base_key.push_back('\0');
			base_key.append(norm_id);

			auto owner_it = basename_owner.find(base_key);
			if (owner_it == basename_owner.end()) {
				basename_owner.emplace(base_key, norm_file);
				by_id_basename.emplace(std::move(base_key), val);
			} else if (owner_it->second != norm_file) {
				by_id_basename[base_key] = std::nullopt;
			}
		}
	}
}

bool Table::LoadFromBytes(const uint8_t* data, size_t size) {
	Reset();

	if (data == nullptr || size < kHeaderMinBytes || size > kMaxFileBytes) {
		return false;
	}
	if (std::memcmp(data, kMagic, sizeof(kMagic)) != 0) {
		return false;
	}
	const uint32_t version = ReadU32LE(data + 8u);
	if (version != kFormatVersion) {
		return false;
	}
	const uint32_t flags = ReadU32LE(data + 12u);
	const bool parsed_font_priority = (flags & kFlagFontPriority) != 0u;

	size_t pos = 16u;
	std::unordered_map<std::string, std::string> parsed_speakers;
	std::unordered_map<std::string, std::string> parsed_by_id;
	std::unordered_map<std::string, std::string> parsed_by_text;

	if (!ReadSection(data, size, pos, parsed_speakers, true) ||
		!ReadSection(data, size, pos, parsed_by_id, false) ||
		!ReadSection(data, size, pos, parsed_by_text, true)) {
		Reset();
		return false;
	}
	if (pos != size) {
		Reset();
		return false;
	}

	speakers = std::move(parsed_speakers);
	by_text = std::move(parsed_by_text);
	IndexScopedById(parsed_by_id);

	for (const auto& kv : speakers) {
		RecordTranslatedValue(kv.second);
	}
	for (const auto& kv : by_id_scoped) {
		RecordTranslatedValue(kv.second);
	}
	for (const auto& kv : by_text) {
		RecordTranslatedValue(kv.second);
	}

	active = !speakers.empty() || !by_id_scoped.empty() || !by_text.empty();
	font_priority = active && parsed_font_priority;
	return true;
}

bool Table::LoadFromFile(std::string_view path) {
	Reset();

	std::ifstream file(std::string(path), std::ios::binary | std::ios::ate);
	if (!file.is_open()) {
		return false;
	}

	const std::streampos end_pos = file.tellg();
	if (end_pos < 0) {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
		Output::Warning("RetromTextHook: unable to determine size of '{}'", path);
#endif
		return false;
	}

	const size_t file_size = static_cast<size_t>(end_pos);
	if (file_size < kHeaderMinBytes || file_size > kMaxFileBytes) {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
		Output::Warning("RetromTextHook: ignoring '{}' (invalid size {} bytes)", path, file_size);
#endif
		return false;
	}

	file.seekg(0, std::ios::beg);
	std::vector<uint8_t> bytes(file_size);
	if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(file_size)) ||
		static_cast<size_t>(file.gcount()) != file_size) {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
		Output::Warning("RetromTextHook: failed reading '{}'", path);
#endif
		return false;
	}

	if (!LoadFromBytes(bytes.data(), bytes.size())) {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
		Output::Warning("RetromTextHook: ignoring malformed RTXTTHK1 file '{}'", path);
#endif
		return false;
	}

#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
	Output::Debug(
		"RetromTextHook: loaded '{}' (active={}, font_priority={}, speakers={}, by_id={}, by_text={})",
		path,
		active,
		font_priority,
		speakers.size(),
		by_id_scoped.size(),
		by_text.size());
#endif
	return active;
}

bool Table::IsAlreadyTranslated(std::string_view text) const {
	if (translated_values.empty() || text.empty()) {
		return false;
	}
	return translated_values.find(std::string(text)) != translated_values.end();
}

std::optional<std::string> Table::ResolveScopedById(
	const std::vector<std::string>& file_candidates,
	const std::vector<std::string>& id_candidates) const
{
	if (!active || by_id_scoped.empty() || file_candidates.empty() || id_candidates.empty()) {
		return std::nullopt;
	}

	for (const std::string& raw_file : file_candidates) {
		const std::string norm_file = NormalizeScriptPath(raw_file);
		if (IsDisallowedScriptPath(norm_file)) {
			continue;
		}
		for (const std::string& raw_id : id_candidates) {
			const std::string norm_id = ToLowerAscii(TrimAsciiWhitespace(raw_id));
			if (norm_id.empty()) {
				continue;
			}

			std::string exact_key;
			exact_key.reserve(raw_file.size() + 1u + raw_id.size());
			exact_key.append(raw_file);
			exact_key.push_back('\0');
			exact_key.append(raw_id);
			auto exact_it = by_id_exact.find(exact_key);
			if (exact_it != by_id_exact.end()) {
				return exact_it->second;
			}

			std::string scoped_key;
			scoped_key.reserve(norm_file.size() + 1u + norm_id.size());
			scoped_key.append(norm_file);
			scoped_key.push_back('\0');
			scoped_key.append(norm_id);
			auto scoped_it = by_id_scoped.find(scoped_key);
			if (scoped_it != by_id_scoped.end()) {
				return scoped_it->second;
			}
		}
	}

	// Unambiguous basename fallback
	for (const std::string& raw_file : file_candidates) {
		const std::string norm_file = NormalizeScriptPath(raw_file);
		const std::string base = ScriptBasename(norm_file);
		if (base.empty()) {
			continue;
		}
		for (const std::string& raw_id : id_candidates) {
			const std::string norm_id = ToLowerAscii(TrimAsciiWhitespace(raw_id));
			if (norm_id.empty()) {
				continue;
			}
			std::string base_key;
			base_key.reserve(base.size() + 1u + norm_id.size());
			base_key.append(base);
			base_key.push_back('\0');
			base_key.append(norm_id);
			auto base_it = by_id_basename.find(base_key);
			if (base_it != by_id_basename.end() && base_it->second.has_value()) {
				return *base_it->second;
			}
		}
	}

	return std::nullopt;
}

std::optional<std::string> Table::LookupExactMaps(std::string_view text, bool prefer_speaker) const {
	if (text.empty()) {
		return std::nullopt;
	}
	const std::string key(text);
	if (prefer_speaker) {
		auto sp = speakers.find(key);
		if (sp != speakers.end()) {
			return sp->second;
		}
		auto bt = by_text.find(key);
		if (bt != by_text.end()) {
			return bt->second;
		}
	} else {
		auto bt = by_text.find(key);
		if (bt != by_text.end()) {
			return bt->second;
		}
		auto sp = speakers.find(key);
		if (sp != speakers.end()) {
			return sp->second;
		}
	}
	return std::nullopt;
}

std::optional<std::string> Table::LookupDirect(std::string_view text, bool prefer_speaker) const {
	if (text.empty()) {
		return std::nullopt;
	}

	// 1. Exact lookup
	if (auto hit = LookupExactMaps(text, prefer_speaker)) {
		return hit;
	}

	// 2. CRLF -> LF normalization
	std::string lf;
	std::string_view base = text;
	if (text.find('\r') != std::string_view::npos) {
		lf = NormalizeLineEndings(text);
		if (auto hit = LookupExactMaps(lf, prefer_speaker)) {
			return hit;
		}
		base = lf;
	}

	// 3. Shift-JIS yen ('¥', U+00A5) <-> ASCII backslash ('\') normalization
	if (base.find(kYenUtf8) != std::string_view::npos) {
		const std::string all_bs = ReplaceAllStr(base, kYenUtf8, "\\");
		if (auto hit = LookupExactMaps(all_bs, prefer_speaker)) {
			return hit;
		}
		const std::string esc_bs = NormalizeOutputEscapes(base, "\\");
		if (esc_bs != all_bs && esc_bs != base) {
			if (auto hit = LookupExactMaps(esc_bs, prefer_speaker)) {
				return hit;
			}
		}
	}
	if (base.find('\\') != std::string_view::npos) {
		const std::string all_yen = ReplaceAllStr(base, "\\", kYenUtf8);
		if (auto hit = LookupExactMaps(all_yen, prefer_speaker)) {
			return hit;
		}
		const std::string esc_yen = NormalizeOutputEscapes(base, kYenUtf8);
		if (esc_yen != all_yen && esc_yen != base) {
			if (auto hit = LookupExactMaps(esc_yen, prefer_speaker)) {
				return hit;
			}
		}
	}

	return std::nullopt;
}

std::optional<std::string> Table::TranslateSpeaker(std::string_view name) const {
	if (!active || name.empty() || IsAlreadyTranslated(name)) {
		return std::nullopt;
	}
	if (auto hit = LookupDirect(name, true)) {
		return hit;
	}
	const auto split = SplitWhitespace(name);
	if (split.core.empty()) {
		return std::nullopt;
	}
	if (split.core != name && IsAlreadyTranslated(split.core)) {
		return std::nullopt;
	}
	if (split.core.size() > kBracketOpen.size() + kBracketClose.size() &&
		split.core.substr(0, kBracketOpen.size()) == kBracketOpen &&
		split.core.substr(split.core.size() - kBracketClose.size()) == kBracketClose) {
		const std::string_view inner = split.core.substr(
			kBracketOpen.size(),
			split.core.size() - kBracketOpen.size() - kBracketClose.size());
		if (inner.find(kBracketOpen) == std::string_view::npos &&
			inner.find(kBracketClose) == std::string_view::npos &&
			!IsAlreadyTranslated(inner)) {
			if (auto hit = LookupDirect(inner, true)) {
				return std::string(split.leading) + std::string(kBracketOpen) + *hit +
					std::string(kBracketClose) + std::string(split.trailing);
			}
		}
	}
	if (split.core != name) {
		if (auto hit = LookupDirect(split.core, true)) {
			return std::string(split.leading) + *hit + std::string(split.trailing);
		}
	}
	return std::nullopt;
}

std::optional<std::string> Table::TranslateControlCodeSegmented(
	std::string_view text,
	bool prefer_speaker,
	int depth) const
{
	if (depth >= 2 || text.empty()) {
		return std::nullopt;
	}

	struct Token {
		bool is_code;
		std::string_view slice;
	};
	std::vector<Token> tokens;

	size_t i = 0;
	size_t text_start = 0;
	bool has_code = false;
	while (i < text.size()) {
		const size_t code_len = MatchControlCode(text, i);
		if (code_len > 0u) {
			if (i > text_start) {
				tokens.push_back({false, text.substr(text_start, i - text_start)});
			}
			tokens.push_back({true, text.substr(i, code_len)});
			has_code = true;
			i += code_len;
			text_start = i;
		} else {
			++i;
		}
	}
	if (!has_code) {
		return std::nullopt;
	}
	if (text_start < text.size()) {
		tokens.push_back({false, text.substr(text_start)});
	}

	size_t first_text = tokens.size();
	size_t last_text = 0;
	size_t text_token_count = 0;
	for (size_t idx = 0; idx < tokens.size(); ++idx) {
		if (!tokens[idx].is_code) {
			if (first_text == tokens.size()) {
				first_text = idx;
			}
			last_text = idx;
			++text_token_count;
		}
	}
	if (text_token_count == 0u) {
		return std::nullopt;
	}

	// Sub-step A: peel leading/trailing control codes and translate the inner span as a whole.
	if (first_text > 0u || last_text + 1u < tokens.size()) {
		const size_t core_start = static_cast<size_t>(tokens[first_text].slice.data() - text.data());
		const size_t core_end = static_cast<size_t>(
			(tokens[last_text].slice.data() + tokens[last_text].slice.size()) - text.data());
		const std::string_view prefix = text.substr(0, core_start);
		const std::string_view core = text.substr(core_start, core_end - core_start);
		const std::string_view suffix = text.substr(core_end);

		if (!core.empty() && !IsAlreadyTranslated(core)) {
			if (auto hit = TranslateSegment(core, prefer_speaker, depth + 1)) {
				std::string result;
				result.reserve(prefix.size() + hit->size() + suffix.size());
				result.append(prefix);
				result.append(*hit);
				result.append(suffix);
				return result;
			}
		}
	}

	// Sub-step B: translate individual text segments between inline control codes.
	if (text_token_count < 2u) {
		return std::nullopt;
	}

	bool any_changed = false;
	std::string assembled;
	assembled.reserve(text.size());
	for (const Token& tok : tokens) {
		if (tok.is_code) {
			assembled.append(tok.slice);
			continue;
		}
		if (!tok.slice.empty() && !IsAlreadyTranslated(tok.slice)) {
			if (auto hit = TranslateSegment(tok.slice, prefer_speaker, depth + 1)) {
				assembled.append(*hit);
				any_changed = true;
				continue;
			}
		}
		assembled.append(tok.slice);
	}

	if (any_changed) {
		return assembled;
	}
	return std::nullopt;
}

std::optional<std::string> Table::TranslateSegment(
	std::string_view text,
	bool prefer_speaker,
	int depth,
	bool allow_control_segment) const
{
	if (!active || text.empty() || IsAlreadyTranslated(text)) {
		return std::nullopt;
	}

	// 1. Exact -> CRLF -> ¥/\ normalized lookup
	if (auto hit = LookupDirect(text, prefer_speaker)) {
		return hit;
	}

	// 2. Whitespace-preserving trimmed lookup
	const auto split = SplitWhitespace(text);
	if (split.core.empty()) {
		return std::nullopt;
	}
	if (split.core != text) {
		if (IsAlreadyTranslated(split.core)) {
			return std::nullopt;
		}
		if (auto hit = LookupDirect(split.core, prefer_speaker)) {
			return std::string(split.leading) + *hit + std::string(split.trailing);
		}
	}

	// 3. Speaker bracket handling: whole 【speaker】 or prefix 【speaker】body
	if (split.core.size() > kBracketOpen.size() + kBracketClose.size() &&
		split.core.substr(0, kBracketOpen.size()) == kBracketOpen) {
		const size_t close_pos = split.core.find(kBracketClose, kBracketOpen.size());
		if (close_pos != std::string_view::npos) {
			const std::string_view inner = split.core.substr(kBracketOpen.size(), close_pos - kBracketOpen.size());
			if (!inner.empty() && inner.find(kBracketOpen) == std::string_view::npos) {
				const size_t after_close = close_pos + kBracketClose.size();
				if (after_close == split.core.size()) {
					// Whole 【speaker】
					if (auto sp_hit = TranslateSpeaker(inner)) {
						return std::string(split.leading) + std::string(kBracketOpen) + *sp_hit +
							std::string(kBracketClose) + std::string(split.trailing);
					}
				} else if (depth < 2) {
					// Speaker prefix 【speaker】 + body
					const std::string_view rest = split.core.substr(after_close);
					const auto sp_hit = TranslateSpeaker(inner);
					const auto body_hit = TranslateText(rest);
					if (sp_hit || body_hit) {
						std::string out;
						out.append(split.leading);
						out.append(kBracketOpen);
						out.append(sp_hit ? std::string_view(*sp_hit) : inner);
						out.append(kBracketClose);
						out.append(body_hit ? std::string_view(*body_hit) : rest);
						out.append(split.trailing);
						return out;
					}
				}
			}
		}
	}

	// 4. Control-code segmented fallback
	if (allow_control_segment) {
		if (auto code_hit = TranslateControlCodeSegmented(split.core, prefer_speaker, depth)) {
			return std::string(split.leading) + *code_hit + std::string(split.trailing);
		}
	}

	return std::nullopt;
}

std::optional<std::string> Table::TranslateSingleBlock(std::string_view text, bool prefer_speaker) const {
	const bool has_newline =
		text.find('\n') != std::string_view::npos ||
		text.find('\r') != std::string_view::npos;
	return TranslateSegment(text, prefer_speaker, 0, !has_newline);
}

std::optional<std::string> Table::TranslateMultiline(std::string_view text, bool prefer_speaker) const {
	if (text.find('\n') == std::string_view::npos && text.find('\r') == std::string_view::npos) {
		return std::nullopt;
	}
	const std::string normalized = NormalizeLineEndings(text);
	const std::vector<std::string> lines = SplitLines(normalized);
	if (lines.size() < 2u) {
		return std::nullopt;
	}

	size_t non_empty_count = 0;
	for (const std::string& line : lines) {
		if (!SplitWhitespace(line).core.empty()) {
			++non_empty_count;
		}
	}
	if (non_empty_count < 2u) {
		return std::nullopt;
	}

	// Common RPG Maker pattern: line 0 is speaker header (e.g. 【勇者】), lines 1..N are one body block.
	if (lines.size() >= 3u && HasSingleLineSpeakerHeader(lines[0], *this)) {
		std::string body;
		for (size_t i = 1u; i < lines.size(); ++i) {
			if (i > 1u) {
				body.push_back('\n');
			}
			body.append(lines[i]);
		}
		if (auto body_hit = TranslateSegment(body, false, 0, false)) {
			const auto head_hit = TranslateSegment(lines[0], true, 0, true);
			return (head_hit ? *head_hit : lines[0]) + "\n" + *body_hit;
		}
	}

	// Per-line fallback (each single line gets full exact + control-code lookup)
	bool any_changed = false;
	std::string joined;
	joined.reserve(normalized.size());
	for (size_t i = 0; i < lines.size(); ++i) {
		if (i > 0u) {
			joined.push_back('\n');
		}
		const std::string& line = lines[i];
		if (!line.empty() && !IsAlreadyTranslated(line)) {
			if (auto hit = TranslateSegment(line, prefer_speaker, 0, true)) {
				joined.append(*hit);
				any_changed = true;
				continue;
			}
		}
		joined.append(line);
	}

	if (any_changed) {
		return joined;
	}
	return std::nullopt;
}

std::optional<std::string> Table::TranslateTextInternal(std::string_view text, bool prefer_speaker) const {
	if (!active || text.empty() || IsAlreadyTranslated(text)) {
		return std::nullopt;
	}
	const bool has_newline =
		text.find('\n') != std::string_view::npos ||
		text.find('\r') != std::string_view::npos;
	if (!has_newline) {
		return TranslateSegment(text, prefer_speaker, 0, true);
	}
	// Multi-line inputs: try exact/trimmed/speaker-prefix first without cross-line
	// control-code splitting, then TranslateMultiline so per-line entries containing
	// inline escapes match whole before falling back to cross-line control segmentation.
	if (auto hit = TranslateSegment(text, prefer_speaker, 0, false)) {
		return hit;
	}
	if (auto multi = TranslateMultiline(text, prefer_speaker)) {
		return multi;
	}
	const auto split = SplitWhitespace(text);
	if (!split.core.empty() && !IsAlreadyTranslated(split.core)) {
		if (auto code_hit = TranslateControlCodeSegmented(split.core, prefer_speaker, 0)) {
			return std::string(split.leading) + *code_hit + std::string(split.trailing);
		}
	}
	return std::nullopt;
}

std::optional<std::string> Table::TranslateText(std::string_view text) const {
	return TranslateTextInternal(text, false);
}

std::optional<std::string> Table::TranslateSpeakerOrText(std::string_view text) const {
	return TranslateTextInternal(text, true);
}

std::optional<std::string> Table::TranslateWithScope(
	const std::vector<std::string>& file_candidates,
	const std::vector<std::string>& id_candidates,
	std::string_view text,
	bool prefer_speaker) const
{
	if (!active || text.empty() || IsAlreadyTranslated(text)) {
		return std::nullopt;
	}
	if (auto by_id_hit = ResolveScopedById(file_candidates, id_candidates)) {
		return by_id_hit;
	}
	return prefer_speaker ? TranslateSpeakerOrText(text) : TranslateText(text);
}

std::string Table::TranslateDisplayName(std::string_view raw) const {
	if (!active || raw.empty() || IsAlreadyTranslated(raw)) {
		return std::string(raw);
	}
	if (auto hit = TranslateSpeakerOrText(raw)) {
		return *hit;
	}
	return std::string(raw);
}

std::string Table::TranslateDisplayText(std::string_view raw) const {
	if (!active || raw.empty() || IsAlreadyTranslated(raw)) {
		return std::string(raw);
	}
	if (auto hit = TranslateText(raw)) {
		return *hit;
	}
	return std::string(raw);
}

std::string Table::NormalizeOutputEscapes(
	std::string_view text,
	std::string_view target_escape)
{
	if (text.empty() || (target_escape != "\\" && target_escape != kYenUtf8)) {
		return std::string(text);
	}

	std::string out;
	out.reserve(text.size() + 8u);

	size_t i = 0;
	while (i < text.size()) {
		const size_t esc_len = MatchEscapePrefix(text, i);
		if (esc_len == 0u) {
			out.push_back(text[i]);
			++i;
			continue;
		}

		const size_t after = i + esc_len;
		if (after >= text.size()) {
			out.append(text.substr(i, esc_len));
			break;
		}

		// Double escape: "\\" or "¥¥"
		const size_t next_esc = MatchEscapePrefix(text, after);
		if (next_esc == esc_len) {
			out.append(target_escape);
			out.append(target_escape);
			i += esc_len * 2u;
			continue;
		}

		const char ch = text[after];
		// Single-char no-arg RPG2k/2k3 escape code
		if (IsRpg2kSingleCodeChar(ch)) {
			out.append(target_escape);
			out.push_back(ch);
			i = after + 1u;
			continue;
		}

		// Single-letter parameterized bracket code: \C[1], \N[1], \V[2], \S[5], \T[1], etc.
		if (IsRpg2kParamCodeChar(ch) && after + 1u < text.size() && text[after + 1u] == '[') {
			const size_t bracket_len = ScanBracketedPayload(text, after + 1u, 64u);
			if (bracket_len >= 2u) {
				out.append(target_escape);
				out.push_back(ch);
				out.push_back('[');
				const std::string_view inner = text.substr(after + 2u, bracket_len - 2u);
				out.append(NormalizeOutputEscapes(inner, target_escape));
				out.push_back(']');
				i = after + 1u + bracket_len;
				continue;
			}
		}

		// Two-letter parameterized bracket code: FS/PX/PY
		if (after + 2u < text.size() && text[after + 2u] == '[') {
			const char c0 = (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 'a' + 'A') : ch;
			const char c1_raw = text[after + 1u];
			const char c1 = (c1_raw >= 'a' && c1_raw <= 'z') ? static_cast<char>(c1_raw - 'a' + 'A') : c1_raw;
			if ((c0 == 'F' && c1 == 'S') || (c0 == 'P' && (c1 == 'X' || c1 == 'Y'))) {
				const size_t bracket_len = ScanBracketedPayload(text, after + 2u, 64u);
				if (bracket_len >= 2u) {
					out.append(target_escape);
					out.push_back(ch);
					out.push_back(c1_raw);
					out.push_back('[');
					const std::string_view inner = text.substr(after + 3u, bracket_len - 2u);
					out.append(NormalizeOutputEscapes(inner, target_escape));
					out.push_back(']');
					i = after + 2u + bracket_len;
					continue;
				}
			}
		}

		// Not an RPG Maker escape code (e.g. literal currency "500¥"): leave untouched.
		out.append(text.substr(i, esc_len));
		i += esc_len;
	}

	return out;
}

std::vector<std::vector<std::string>> Table::SplitMessagePages(std::string_view translated_text) {
	const std::string normalized = NormalizeLineEndings(translated_text);
	std::vector<std::string> lines = SplitLines(normalized);
	if (lines.empty()) {
		lines.emplace_back();
	}

	std::vector<std::vector<std::string>> pages;
	for (size_t offset = 0; offset < lines.size(); offset += kMaxMessageLinesPerPage) {
		const size_t count = std::min(kMaxMessageLinesPerPage, lines.size() - offset);
		std::vector<std::string> page;
		page.reserve(count);
		for (size_t j = 0; j < count; ++j) {
			page.push_back(std::move(lines[offset + j]));
		}
		pages.push_back(std::move(page));
	}
	return pages;
}

void Table::RewriteEventCommands(
	std::vector<lcf::rpg::EventCommand>& commands,
	const std::vector<std::string>& file_candidates,
	std::string_view id_prefix,
	std::string_view target_escape) const
{
	if (!active || commands.empty()) {
		return;
	}

	using Code = lcf::rpg::EventCommand::Code;

	// Pass 1: In-place rewrites that preserve vector indices (ShowChoice,
	// ChangeHeroName, ChangeHeroTitle, ConditionActorName, Maniac_ShowStringPicture).
	for (size_t i = 0; i < commands.size(); ++i) {
		auto& cmd = commands[i];
		const auto code = static_cast<Code>(cmd.code);

		if (code == Code::ShowChoice) {
			if (i + 1u >= commands.size()) {
				continue;
			}
			const int choice_indent = commands[i + 1u].indent;
			std::vector<size_t> option_indices;
			for (size_t j = i + 1u; j < commands.size(); ++j) {
				if (commands[j].indent != choice_indent) {
					continue;
				}
				const auto opt_code = static_cast<Code>(commands[j].code);
				if (opt_code == Code::ShowChoiceOption &&
					!commands[j].parameters.empty() &&
					commands[j].parameters[0] >= 0 &&
					commands[j].parameters[0] < 4) {
					option_indices.push_back(j);
				}
				if (opt_code == Code::ShowChoiceEnd) {
					break;
				}
			}
			if (option_indices.empty()) {
				continue;
			}

			std::vector<std::string> orig_choices;
			orig_choices.reserve(option_indices.size());
			std::string joined;
			for (size_t c = 0; c < option_indices.size(); ++c) {
				std::string label(std::string_view(commands[option_indices[c]].string));
				if (c > 0u) {
					joined.push_back('\n');
				}
				joined.append(label);
				orig_choices.push_back(std::move(label));
			}

			std::vector<std::string> resolved_choices = orig_choices;
			bool any_choice_changed = false;

			// Try scoped by_id first, then full \n-joined block match.
			std::optional<std::string> block_hit;
			if (!by_id_scoped.empty()) {
				block_hit = ResolveScopedById(file_candidates, MakeCommandIdCandidates(id_prefix, i));
			}
			if (!block_hit && !IsAlreadyTranslated(joined)) {
				block_hit = TranslateSingleBlock(joined, false);
			}

			bool applied_block = false;
			if (block_hit) {
				const auto block_lines = SplitLines(NormalizeLineEndings(*block_hit));
				if (block_lines.size() == option_indices.size()) {
					for (size_t c = 0; c < option_indices.size(); ++c) {
						if (!block_lines[c].empty()) {
							resolved_choices[c] = block_lines[c];
							any_choice_changed = true;
						}
					}
					applied_block = true;
				}
			}

			// Fallback: translate each choice label individually (critical for MTool flat-kv dicts).
			if (!applied_block) {
				for (size_t c = 0; c < option_indices.size(); ++c) {
					std::optional<std::string> opt_hit;
					if (!by_id_scoped.empty()) {
						opt_hit = ResolveScopedById(
							file_candidates,
							MakeCommandIdCandidates(id_prefix, option_indices[c]));
					}
					if (!opt_hit) {
						opt_hit = TranslateText(orig_choices[c]);
					}
					if (opt_hit) {
						std::string single_line = ReplaceAllStr(NormalizeLineEndings(*opt_hit), "\n", " ");
						if (!single_line.empty()) {
							resolved_choices[c] = std::move(single_line);
							any_choice_changed = true;
						}
					}
				}
			}

			if (any_choice_changed) {
				std::string header_joined;
				for (size_t c = 0; c < option_indices.size(); ++c) {
					std::string final_label = target_escape.empty()
						? resolved_choices[c]
						: NormalizeOutputEscapes(resolved_choices[c], target_escape);
					commands[option_indices[c]].string = lcf::DBString(final_label);
					if (c > 0u) {
						header_joined.push_back('/');
					}
					header_joined.append(final_label);
				}
				commands[i].string = lcf::DBString(header_joined);
			}
		} else if (code == Code::ChangeHeroName) {
			if (!cmd.string.empty()) {
				const auto ids = MakeCommandIdCandidates(id_prefix, i);
				if (auto hit = TranslateWithScope(file_candidates, ids, std::string_view(cmd.string), true)) {
					cmd.string = lcf::DBString(*hit);
				}
			}
		} else if (code == Code::ChangeHeroTitle) {
			if (!cmd.string.empty()) {
				const auto ids = MakeCommandIdCandidates(id_prefix, i);
				if (auto hit = TranslateWithScope(file_candidates, ids, std::string_view(cmd.string), false)) {
					cmd.string = lcf::DBString(*hit);
				}
			}
		} else if (code == Code::ConditionalBranch &&
			cmd.parameters.size() >= 3u &&
			cmd.parameters[0] == 5 &&
			cmd.parameters[2] == 1) {
			if (!cmd.string.empty()) {
				const auto ids = MakeCommandIdCandidates(id_prefix, i);
				if (auto hit = TranslateWithScope(file_candidates, ids, std::string_view(cmd.string), true)) {
					cmd.string = lcf::DBString(*hit);
				}
			}
		} else if (code == Code::Maniac_ShowStringPicture) {
			const std::string_view cmdstr = std::string_view(cmd.string);
			if (!cmdstr.empty() && cmdstr[0] == '\x01') {
				size_t escape_idx = 1u;
				for (; escape_idx < cmdstr.size(); ++escape_idx) {
					const char c = cmdstr[escape_idx];
					if (c == '\x01' || c == '\x02' || c == '\x03') {
						break;
					}
				}
				const std::string term = NormalizeLineEndings(cmdstr.substr(1u, escape_idx - 1u));
				const auto ids = MakeCommandIdCandidates(id_prefix, i);
				if (auto hit = TranslateWithScope(file_candidates, ids, term, false)) {
					std::string final_text = target_escape.empty()
						? *hit
						: NormalizeOutputEscapes(*hit, target_escape);
					std::string rebuilt;
					rebuilt.reserve(1u + final_text.size() + (cmdstr.size() - escape_idx));
					rebuilt.push_back('\x01');
					rebuilt.append(final_text);
					rebuilt.append(cmdstr.substr(escape_idx));
					cmd.string = lcf::DBString(rebuilt);
				}
			}
		}
	}

	// Pass 2: Linear rebuild expanding ShowMessage (10110) + contiguous ShowMessage_2 (20110),
	// auto-paginating translations exceeding 4 lines into sequential ShowMessage pages.
	bool has_any_message = false;
	for (const auto& cmd : commands) {
		if (static_cast<Code>(cmd.code) == Code::ShowMessage) {
			has_any_message = true;
			break;
		}
	}
	if (!has_any_message) {
		return;
	}

	std::vector<lcf::rpg::EventCommand> rebuilt;
	rebuilt.reserve(commands.size());

	size_t i = 0;
	while (i < commands.size()) {
		if (static_cast<Code>(commands[i].code) != Code::ShowMessage) {
			rebuilt.push_back(std::move(commands[i]));
			++i;
			continue;
		}

		const size_t group_start = i;
		const int orig_indent = commands[i].indent;
		std::string orig_block(std::string_view(commands[i].string));
		size_t group_end = i + 1u;
		while (group_end < commands.size() &&
			static_cast<Code>(commands[group_end].code) == Code::ShowMessage_2) {
			orig_block.push_back('\n');
			orig_block.append(std::string_view(commands[group_end].string));
			++group_end;
		}

		const auto ids = MakeCommandIdCandidates(id_prefix, group_start);
		auto translated = TranslateWithScope(file_candidates, ids, orig_block, false);
		if (!translated) {
			for (size_t k = group_start; k < group_end; ++k) {
				rebuilt.push_back(std::move(commands[k]));
			}
			i = group_end;
			continue;
		}

		std::string final_text = target_escape.empty()
			? std::move(*translated)
			: NormalizeOutputEscapes(*translated, target_escape);
		auto pages = SplitMessagePages(final_text);

		for (auto& page : pages) {
			for (size_t line_idx = 0; line_idx < page.size(); ++line_idx) {
				lcf::rpg::EventCommand out_cmd;
				out_cmd.code = static_cast<int32_t>(
					line_idx == 0u ? Code::ShowMessage : Code::ShowMessage_2);
				out_cmd.indent = orig_indent;
				out_cmd.string = lcf::DBString(page[line_idx]);
				rebuilt.push_back(std::move(out_cmd));
			}
		}

		i = group_end;
	}

	commands = std::move(rebuilt);
}

void Table::RewriteMapEvents(
	int map_id,
	lcf::rpg::Map& map,
	std::string_view target_escape) const
{
	if (!active) {
		return;
	}
	const auto files = MakeMapFileCandidates(map_id);
	for (lcf::rpg::Event& ev : map.events) {
		const std::string ev_prefix = "ev" + FormatPad4(ev.ID);
		for (size_t page_idx = 0; page_idx < ev.pages.size(); ++page_idx) {
			const std::string prefix = ev_prefix + ".p" + std::to_string(page_idx + 1u);
			RewriteEventCommands(ev.pages[page_idx].event_commands, files, prefix, target_escape);
		}
	}
}

void Table::RewriteDatabase(std::string_view target_escape) const {
	if (!active) {
		return;
	}

	const auto ldb_files = MakeDatabaseFileCandidates();
	const auto lmt_files = MakeTreemapFileCandidates();

	// Actors: ONLY safe display fields (NEVER character_name / face_name)
	for (size_t idx = 0; idx < lcf::Data::actors.size(); ++idx) {
		auto& actor = lcf::Data::actors[idx];
		const int id = actor.ID > 0 ? actor.ID : static_cast<int>(idx + 1u);
		const std::string base = "actors." + std::to_string(id);
		TranslateDbField(*this, ldb_files, base + ".name", actor.name, true, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".title", actor.title, false, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".skill_name", actor.skill_name, false, false, target_escape);
	}

	// Classes: name
	for (size_t idx = 0; idx < lcf::Data::classes.size(); ++idx) {
		auto& cls = lcf::Data::classes[idx];
		const int id = cls.ID > 0 ? cls.ID : static_cast<int>(idx + 1u);
		TranslateDbField(*this, ldb_files, "classes." + std::to_string(id) + ".name", cls.name, false, false, target_escape);
	}

	// Skills: name, description, using_message1, using_message2, easyrpg_battle2k3_message
	for (size_t idx = 0; idx < lcf::Data::skills.size(); ++idx) {
		auto& skill = lcf::Data::skills[idx];
		const int id = skill.ID > 0 ? skill.ID : static_cast<int>(idx + 1u);
		const std::string base = "skills." + std::to_string(id);
		TranslateDbField(*this, ldb_files, base + ".name", skill.name, false, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".description", skill.description, false, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".using_message1", skill.using_message1, false, true, target_escape);
		TranslateDbField(*this, ldb_files, base + ".using_message2", skill.using_message2, false, true, target_escape);
		if (skill.easyrpg_battle2k3_message != lcf::rpg::Skill::kDefaultMessage) {
			TranslateDbField(
				*this,
				ldb_files,
				base + ".easyrpg_battle2k3_message",
				skill.easyrpg_battle2k3_message,
				false,
				true,
				target_escape);
		}
	}

	// Items (includes weapons & armors in RPG2k/2k3): name, description, easyrpg_using_message
	for (size_t idx = 0; idx < lcf::Data::items.size(); ++idx) {
		auto& item = lcf::Data::items[idx];
		const int id = item.ID > 0 ? item.ID : static_cast<int>(idx + 1u);
		const std::string base = "items." + std::to_string(id);
		TranslateDbField(*this, ldb_files, base + ".name", item.name, false, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".description", item.description, false, false, target_escape);
		if (item.easyrpg_using_message != lcf::rpg::Item::kDefaultMessage) {
			TranslateDbField(
				*this,
				ldb_files,
				base + ".easyrpg_using_message",
				item.easyrpg_using_message,
				false,
				true,
				target_escape);
		}
	}

	// Enemies: ONLY name (NEVER battler_name)
	for (size_t idx = 0; idx < lcf::Data::enemies.size(); ++idx) {
		auto& enemy = lcf::Data::enemies[idx];
		const int id = enemy.ID > 0 ? enemy.ID : static_cast<int>(idx + 1u);
		TranslateDbField(*this, ldb_files, "enemies." + std::to_string(id) + ".name", enemy.name, false, false, target_escape);
	}

	// Troops: name (+ battle event commands below)
	for (size_t idx = 0; idx < lcf::Data::troops.size(); ++idx) {
		auto& troop = lcf::Data::troops[idx];
		const int id = troop.ID > 0 ? troop.ID : static_cast<int>(idx + 1u);
		TranslateDbField(*this, ldb_files, "troops." + std::to_string(id) + ".name", troop.name, false, false, target_escape);
	}

	// States: name and 5 status messages
	for (size_t idx = 0; idx < lcf::Data::states.size(); ++idx) {
		auto& state = lcf::Data::states[idx];
		const int id = state.ID > 0 ? state.ID : static_cast<int>(idx + 1u);
		const std::string base = "states." + std::to_string(id);
		TranslateDbField(*this, ldb_files, base + ".name", state.name, false, false, target_escape);
		TranslateDbField(*this, ldb_files, base + ".message_actor", state.message_actor, false, true, target_escape);
		TranslateDbField(*this, ldb_files, base + ".message_enemy", state.message_enemy, false, true, target_escape);
		TranslateDbField(*this, ldb_files, base + ".message_already", state.message_already, false, true, target_escape);
		TranslateDbField(*this, ldb_files, base + ".message_affected", state.message_affected, false, true, target_escape);
		TranslateDbField(*this, ldb_files, base + ".message_recovery", state.message_recovery, false, true, target_escape);
	}

	// Terms: all display terms in lcf::Data::terms (skipping kDefaultTerm sentinel)
	lcf::rpg::ForEachString(lcf::Data::data, [&](lcf::DBString& value, const auto& ctxt) {
		if (ctxt.parent == nullptr || ctxt.parent->parent != nullptr) {
			return;
		}
		if (std::string_view(ctxt.parent->name) != "terms") {
			return;
		}
		if (value.empty() || value == lcf::Data::terms.kDefaultTerm) {
			return;
		}
		std::string term_id = "terms.";
		term_id.append(std::string_view(ctxt.name));
		TranslateDbField(*this, ldb_files, term_id, value, false, true, target_escape);
	});

	// Attributes: name
	for (size_t idx = 0; idx < lcf::Data::attributes.size(); ++idx) {
		auto& attr = lcf::Data::attributes[idx];
		const int id = attr.ID > 0 ? attr.ID : static_cast<int>(idx + 1u);
		TranslateDbField(*this, ldb_files, "attributes." + std::to_string(id) + ".name", attr.name, false, false, target_escape);
	}

	// BattleCommands: commands[].name
	for (size_t idx = 0; idx < lcf::Data::battlecommands.commands.size(); ++idx) {
		auto& cmd = lcf::Data::battlecommands.commands[idx];
		const int id = cmd.ID > 0 ? cmd.ID : static_cast<int>(idx + 1u);
		TranslateDbField(
			*this,
			ldb_files,
			"battlecommands.commands." + std::to_string(id) + ".name",
			cmd.name,
			false,
			false,
			target_escape);
	}

	// TreeMap: ONLY map names (NEVER background/music filenames)
	for (size_t idx = 0; idx < lcf::Data::treemap.maps.size(); ++idx) {
		auto& map_info = lcf::Data::treemap.maps[idx];
		const int id = map_info.ID > 0 ? map_info.ID : static_cast<int>(idx + 1u);
		TranslateDbField(
			*this,
			lmt_files,
			"treemap.maps." + std::to_string(id) + ".name",
			map_info.name,
			false,
			false,
			target_escape);
	}

	// Battle Events
	const auto battle_files = MakeBattleEventFileCandidates();
	for (size_t idx = 0; idx < lcf::Data::troops.size(); ++idx) {
		auto& troop = lcf::Data::troops[idx];
		const int id = troop.ID > 0 ? troop.ID : static_cast<int>(idx + 1u);
		const std::string troop_prefix = "troop" + FormatPad4(id);
		for (size_t page_idx = 0; page_idx < troop.pages.size(); ++page_idx) {
			const std::string prefix = troop_prefix + ".p" + std::to_string(page_idx + 1u);
			RewriteEventCommands(troop.pages[page_idx].event_commands, battle_files, prefix, target_escape);
		}
	}

	// Common Events
	const auto common_files = MakeCommonEventFileCandidates();
	for (size_t idx = 0; idx < lcf::Data::commonevents.size(); ++idx) {
		auto& ev = lcf::Data::commonevents[idx];
		const int id = ev.ID > 0 ? ev.ID : static_cast<int>(idx + 1u);
		const std::string prefix = "ce" + FormatPad4(id);
		RewriteEventCommands(ev.event_commands, common_files, prefix, target_escape);
	}
}

Table& Global() {
	static Table instance;
	return instance;
}

bool Init(std::string_view path) {
	return Global().LoadFromFile(path);
}

void Reset() {
	Global().Reset();
}

bool IsActive() {
	return Global().IsActive();
}

bool FontPriority() {
	return Global().FontPriority();
}

void RewriteDatabaseAndEvents() {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
	Global().RewriteDatabase(Player::escape_symbol);
#else
	Global().RewriteDatabase("\\");
#endif
}

void RewriteMapEvents(int map_id, lcf::rpg::Map& map) {
#ifndef RETROM_TEXT_HOOK_STANDALONE_TEST
	Global().RewriteMapEvents(map_id, map, Player::escape_symbol);
#else
	Global().RewriteMapEvents(map_id, map, "\\");
#endif
}

std::optional<std::string> TranslateTitle(std::string_view title) {
	return Global().TranslateText(title);
}

std::string TranslateDisplayName(std::string_view name) {
	return Global().TranslateDisplayName(name);
}

std::string TranslateDisplayText(std::string_view text) {
	return Global().TranslateDisplayText(text);
}

} // namespace RetromTextHook
