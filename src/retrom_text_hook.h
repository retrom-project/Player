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

#ifndef EP_RETROM_TEXT_HOOK_H
#define EP_RETROM_TEXT_HOOK_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lcf {
namespace rpg {
	class EventCommand;
	class Map;
}
}

namespace RetromTextHook {

constexpr std::string_view kDefaultPath = "/retrom-text-hook.rthk";
constexpr std::string_view kFallbackFontPath = "/retrom-font.ttf";
constexpr size_t kMaxFileBytes = 64u * 1024u * 1024u;
constexpr uint32_t kFormatVersion = 1u;
constexpr uint32_t kFlagFontPriority = 1u << 0;
constexpr size_t kMaxMessageLinesPerPage = 4u;

/**
 * In-memory RTXTTHK1 translation dictionary and event/database rewriter.
 *
 * Independent of EasyRPG's native Language/ (.po) translation subsystem:
 * loads directly from MEMFS / filesystem without JS eval or XHR fetches.
 */
class Table {
public:
	void Reset();

	bool LoadFromBytes(const uint8_t* data, size_t size);
	bool LoadFromFile(std::string_view path = kDefaultPath);

	bool IsActive() const { return active; }
	bool FontPriority() const { return active && font_priority; }

	size_t SpeakersCount() const { return speakers.size(); }
	size_t ByIdCount() const { return by_id_scoped.size(); }
	size_t ByTextCount() const { return by_text.size(); }

	bool IsAlreadyTranslated(std::string_view text) const;

	std::optional<std::string> ResolveScopedById(
		const std::vector<std::string>& file_candidates,
		const std::vector<std::string>& id_candidates) const;

	std::optional<std::string> TranslateSpeaker(std::string_view name) const;
	std::optional<std::string> TranslateSingleBlock(std::string_view text, bool prefer_speaker = false) const;
	std::optional<std::string> TranslateText(std::string_view text) const;
	std::optional<std::string> TranslateSpeakerOrText(std::string_view text) const;

	std::optional<std::string> TranslateWithScope(
		const std::vector<std::string>& file_candidates,
		const std::vector<std::string>& id_candidates,
		std::string_view text,
		bool prefer_speaker = false) const;

	std::string TranslateDisplayName(std::string_view raw) const;
	std::string TranslateDisplayText(std::string_view raw) const;

	/**
	 * Normalize RPG Maker 2000/2003 escape prefixes ('\' <-> '¥') on recognized
	 * message control codes so translated text matches Player::escape_symbol.
	 */
	static std::string NormalizeOutputEscapes(
		std::string_view text,
		std::string_view target_escape);

	/**
	 * Split a translated ShowMessage string into sequential pages of at most
	 * kMaxMessageLinesPerPage (4) lines each, preventing silent truncation.
	 */
	static std::vector<std::vector<std::string>> SplitMessagePages(
		std::string_view translated_text);

	void RewriteEventCommands(
		std::vector<lcf::rpg::EventCommand>& commands,
		const std::vector<std::string>& file_candidates,
		std::string_view id_prefix,
		std::string_view target_escape) const;

	void RewriteMapEvents(
		int map_id,
		lcf::rpg::Map& map,
		std::string_view target_escape) const;

	void RewriteDatabase(std::string_view target_escape) const;

private:
	std::optional<std::string> LookupExactMaps(std::string_view text, bool prefer_speaker) const;
	std::optional<std::string> LookupDirect(std::string_view text, bool prefer_speaker) const;
	std::optional<std::string> TranslateSegment(
		std::string_view text,
		bool prefer_speaker,
		int depth,
		bool allow_control_segment = true) const;
	std::optional<std::string> TranslateControlCodeSegmented(std::string_view text, bool prefer_speaker, int depth) const;
	std::optional<std::string> TranslateMultiline(std::string_view text, bool prefer_speaker) const;
	std::optional<std::string> TranslateTextInternal(std::string_view text, bool prefer_speaker) const;
	void IndexScopedById(const std::unordered_map<std::string, std::string>& raw_by_id);
	void RecordTranslatedValue(std::string_view value);

	bool active = false;
	bool font_priority = false;
	std::unordered_map<std::string, std::string> speakers;
	std::unordered_map<std::string, std::string> by_id_exact;
	std::unordered_map<std::string, std::string> by_id_scoped;
	std::unordered_map<std::string, std::optional<std::string>> by_id_basename;
	std::unordered_map<std::string, std::string> by_text;
	std::unordered_set<std::string> translated_values;
};

Table& Global();

/**
 * Reset and attempt to load the global RTXTTHK1 hook from MEMFS/filesystem.
 * Returns true if an active translation table was loaded.
 */
bool Init(std::string_view path = kDefaultPath);
void Reset();
bool IsActive();
bool FontPriority();

/**
 * Rewrite safe lcf::Data display fields, treemap names, battle events, and
 * common events using the active global translation table.
 */
void RewriteDatabaseAndEvents();

/**
 * Rewrite event commands for a loaded map using the active global table.
 */
void RewriteMapEvents(int map_id, lcf::rpg::Map& map);

std::optional<std::string> TranslateTitle(std::string_view title);
std::string TranslateDisplayName(std::string_view name);
std::string TranslateDisplayText(std::string_view text);

} // namespace RetromTextHook

#endif // EP_RETROM_TEXT_HOOK_H
