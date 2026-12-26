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
#include "doctest.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <lcf/data.h>
#include <lcf/rpg/eventcommand.h>
#include <lcf/rpg/map.h>
#include <lcf/rpg/mapinfo.h>
#include <lcf/rpg/terms.h>

TEST_SUITE_BEGIN("RetromTextHook");

namespace {

using PairList = std::vector<std::pair<std::string, std::string>>;

void AppendU32LE(std::vector<uint8_t>& out, uint32_t value) {
	out.push_back(static_cast<uint8_t>(value & 0xFFu));
	out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
	out.push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
	out.push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
}

void AppendStr(std::vector<uint8_t>& out, const std::string& value) {
	AppendU32LE(out, static_cast<uint32_t>(value.size()));
	out.insert(out.end(), value.begin(), value.end());
}

void AppendSection(std::vector<uint8_t>& out, const PairList& pairs) {
	AppendU32LE(out, static_cast<uint32_t>(pairs.size()));
	for (const auto& kv : pairs) {
		AppendStr(out, kv.first);
		AppendStr(out, kv.second);
	}
}

std::vector<uint8_t> BuildRthk(
	const PairList& speakers,
	const PairList& by_id,
	const PairList& by_text,
	bool font_priority = true,
	uint32_t version = RetromTextHook::kFormatVersion)
{
	std::vector<uint8_t> out;
	const char magic[8] = {'R', 'T', 'X', 'T', 'T', 'H', 'K', '1'};
	out.insert(out.end(), magic, magic + 8);
	AppendU32LE(out, version);
	AppendU32LE(out, font_priority ? RetromTextHook::kFlagFontPriority : 0u);
	AppendSection(out, speakers);
	AppendSection(out, by_id);
	AppendSection(out, by_text);
	return out;
}

std::string MakeScopedKey(const std::string& file, const std::string& id) {
	std::string out;
	out.reserve(file.size() + 1u + id.size());
	out.append(file);
	out.push_back('\0');
	out.append(id);
	return out;
}

lcf::rpg::EventCommand MakeCmd(
	lcf::rpg::EventCommand::Code code,
	int indent,
	const std::string& text,
	std::vector<int32_t> params = {})
{
	lcf::rpg::EventCommand cmd;
	cmd.code = static_cast<int32_t>(code);
	cmd.indent = indent;
	cmd.string = lcf::DBString(text);
	cmd.parameters = lcf::DBArray<int32_t>(params.begin(), params.end());
	return cmd;
}

} // namespace

TEST_CASE("ParseValidAndMalformedPayloads") {
	RetromTextHook::Table table;

	// Valid table with font_priority enabled
	auto valid = BuildRthk(
		{{"アレックス", "亚历克斯"}},
		{
			{MakeScopedKey("map0001.lmu", "ev0001.p1.cmd0"), "Scoped Line"},
			{MakeScopedKey("dictionary.json", "1"), "ShouldBeIgnoredJson"},
			{"bare_key_1", "ShouldBeIgnoredBare"},
			{"", "EmptyKeyIgnored"},
			{MakeScopedKey("map0002.lmu", "ev0001.p1.cmd0"), ""}
		},
		{
			{"こんにちは", "你好"},
			{"空訳", ""},
			{"同一", "同一"}
		},
		true
	);

	REQUIRE(table.LoadFromBytes(valid.data(), valid.size()));
	REQUIRE(table.IsActive());
	REQUIRE(table.FontPriority());
	REQUIRE_EQ(table.SpeakersCount(), 1u);
	REQUIRE_EQ(table.ByIdCount(), 1u);
	REQUIRE_EQ(table.ByTextCount(), 1u);

	// Empty translation must never erase original text
	REQUIRE_FALSE(table.TranslateText("空訳").has_value());

	// Valid table with font_priority=false
	auto no_font_prio = BuildRthk({}, {}, {{"テスト", "测试"}}, false);
	REQUIRE(table.LoadFromBytes(no_font_prio.data(), no_font_prio.size()));
	REQUIRE(table.IsActive());
	REQUIRE_FALSE(table.FontPriority());

	// Bad magic
	auto bad_magic = valid;
	bad_magic[0] = 'X';
	REQUIRE_FALSE(table.LoadFromBytes(bad_magic.data(), bad_magic.size()));
	REQUIRE_FALSE(table.IsActive());

	// Unsupported version
	auto bad_ver = BuildRthk({}, {}, {{"a", "b"}}, true, 2u);
	REQUIRE_FALSE(table.LoadFromBytes(bad_ver.data(), bad_ver.size()));
	REQUIRE_FALSE(table.IsActive());

	// Truncated header
	REQUIRE_FALSE(table.LoadFromBytes(valid.data(), 12u));
	REQUIRE_FALSE(table.IsActive());

	// Trailing garbage byte
	auto trailing = valid;
	trailing.push_back(0x00);
	REQUIRE_FALSE(table.LoadFromBytes(trailing.data(), trailing.size()));
	REQUIRE_FALSE(table.IsActive());

	// Invalid UTF-8 (UTF-16 surrogate U+D800: ED A0 80)
	auto bad_utf8 = BuildRthk({}, {}, {{"bad", std::string("\xED\xA0\x80", 3)}});
	REQUIRE_FALSE(table.LoadFromBytes(bad_utf8.data(), bad_utf8.size()));
	REQUIRE_FALSE(table.IsActive());

	// Invalid UTF-8 (overlong 2-byte)
	auto bad_overlong = BuildRthk({}, {}, {{"bad", std::string("\xC0\xAF", 2)}});
	REQUIRE_FALSE(table.LoadFromBytes(bad_overlong.data(), bad_overlong.size()));
	REQUIRE_FALSE(table.IsActive());

	// Count overflow attack
	std::vector<uint8_t> overflow(28, 0);
	const char magic[8] = {'R', 'T', 'X', 'T', 'T', 'H', 'K', '1'};
	std::copy(magic, magic + 8, overflow.begin());
	overflow[8] = 1; // version 1
	overflow[16] = 0xFF;
	overflow[17] = 0xFF;
	overflow[18] = 0xFF;
	overflow[19] = 0xFF; // speakers count = 0xFFFFFFFF
	REQUIRE_FALSE(table.LoadFromBytes(overflow.data(), overflow.size()));
	REQUIRE_FALSE(table.IsActive());

	// Non-existent file gracefully stays inactive
	REQUIRE_FALSE(table.LoadFromFile("/nonexistent/retrom-text-hook-missing.rthk"));
	REQUIRE_FALSE(table.IsActive());
}

TEST_CASE("ScopedByIdFilteringAndBasenameAmbiguity") {
	RetromTextHook::Table table;

	auto bytes = BuildRthk(
		{},
		{
			{MakeScopedKey("data/Map0001.lmu", "ev0001.p1.cmd0"), "来自Map0001"},
			{MakeScopedKey("dirA/shared.lmu", "ev0001.p1.cmd0"), "DirA"},
			{MakeScopedKey("dirB/shared.lmu", "ev0001.p1.cmd0"), "DirB"},
			{MakeScopedKey("dictionary.json", "ev0001.p1.cmd0"), "JsonIgnored"},
			{"ev0001.p1.cmd0", "BareIgnored"}
		},
		{}
	);
	REQUIRE(table.LoadFromBytes(bytes.data(), bytes.size()));

	// Unambiguous basename matches
	auto hit1 = table.ResolveScopedById({"map0001.lmu"}, {"ev0001.p1.cmd0"});
	REQUIRE(hit1.has_value());
	REQUIRE_EQ(*hit1, "来自Map0001");

	// Exact scoped path resolves disambiguated dirA/dirB
	auto hitA = table.ResolveScopedById({"dirA/shared.lmu"}, {"ev0001.p1.cmd0"});
	REQUIRE(hitA.has_value());
	REQUIRE_EQ(*hitA, "DirA");

	// Ambiguous basename alone must NOT match
	auto hitAmbiguous = table.ResolveScopedById({"shared.lmu"}, {"ev0001.p1.cmd0"});
	REQUIRE_FALSE(hitAmbiguous.has_value());

	// .json file path must never match
	auto hitJson = table.ResolveScopedById({"dictionary.json"}, {"ev0001.p1.cmd0"});
	REQUIRE_FALSE(hitJson.has_value());
}

TEST_CASE("LookupNormalizationSpeakersControlCodesAndRareCJK") {
	RetromTextHook::Table table;

	auto bytes = BuildRthk(
		{
			{"アレックス", "亚历克斯"},
			{"勇者", "勇者大人"}
		},
		{},
		{
			{"\\C[1]赤い文字\\C[0]", "\\C[1]红色文字\\C[0]"},
			{"¥N[1]が仲間になった！", "¥N[1]加入了队伍！"},
			{"こんにちは", "你好"},
			{"炎の剣", "火焰之剑"},
			{"を手に入れた！", "入手了！"},
			{"希少漢字テスト", "𠮷鬱齉龍々〇ヶ骨直门广复「『【】』」……——"},
			{"HP回復", "HP恢复50% (Potion+1) / Quest目标"},
			{"二行目の文\n三行目の文", "第二行翻译\n第三行翻译"},
			{"一行目", "第一行"},
			{"二行目", "第二行"}
		}
	);
	REQUIRE(table.LoadFromBytes(bytes.data(), bytes.size()));

	// 1. Shift-JIS yen <-> ASCII backslash equivalence in both directions
	auto yen_to_bs = table.TranslateText("¥C[1]赤い文字¥C[0]");
	REQUIRE(yen_to_bs.has_value());
	REQUIRE_EQ(*yen_to_bs, "\\C[1]红色文字\\C[0]");

	auto bs_to_yen = table.TranslateText("\\N[1]が仲間になった！");
	REQUIRE(bs_to_yen.has_value());
	REQUIRE_EQ(*bs_to_yen, "¥N[1]加入了队伍！");

	// 2. Output escape normalization (CP932 '¥' vs ASCII '\'), preserving currency '500¥'
	REQUIRE_EQ(
		RetromTextHook::Table::NormalizeOutputEscapes(
			"\\C[1]你好\\N[1]！价格500¥\\!\\C[\\V[2]]\\\\",
			"¥"),
		"¥C[1]你好¥N[1]！价格500¥¥!¥C[¥V[2]]¥¥"
	);
	REQUIRE_EQ(
		RetromTextHook::Table::NormalizeOutputEscapes("¥C[1]测试¥C[0]", "\\"),
		"\\C[1]测试\\C[0]"
	);

	// 3. Trimmed lookup preserving ASCII and fullwidth U+3000 spaces
	auto trimmed = table.TranslateText("　 こんにちは  ");
	REQUIRE(trimmed.has_value());
	REQUIRE_EQ(*trimmed, "　 你好  ");

	// 4. Whole 【speaker】 and prefix 【speaker】body
	auto sp_whole = table.TranslateText("【アレックス】");
	REQUIRE(sp_whole.has_value());
	REQUIRE_EQ(*sp_whole, "【亚历克斯】");

	auto sp_prefix = table.TranslateText("【アレックス】　こんにちは");
	REQUIRE(sp_prefix.has_value());
	REQUIRE_EQ(*sp_prefix, "【亚历克斯】　你好");

	// 5. Control-code outer peel and inline segmented fallback
	auto peeled = table.TranslateText("¥C[2]こんにちは¥C[0]¥!");
	REQUIRE(peeled.has_value());
	REQUIRE_EQ(*peeled, "¥C[2]你好¥C[0]¥!");

	auto segmented = table.TranslateText("¥N[1]は¥C[1]炎の剣¥C[0]を手に入れた！");
	REQUIRE(segmented.has_value());
	REQUIRE_EQ(*segmented, "¥N[1]は¥C[1]火焰之剑¥C[0]入手了！");

	// Pure control codes stay untranslated
	REQUIRE_FALSE(table.TranslateText("¥C[1]¥!¥.").has_value());

	// 6. Speaker header + multi-line body block
	auto sp_block = table.TranslateText("【アレックス】\n二行目の文\n三行目の文");
	REQUIRE(sp_block.has_value());
	REQUIRE_EQ(*sp_block, "【亚历克斯】\n第二行翻译\n第三行翻译");

	// 7. Per-line fallback
	auto multiline = table.TranslateText("一行目\n二行目");
	REQUIRE(multiline.has_value());
	REQUIRE_EQ(*multiline, "第一行\n第二行");

	// 8. Rare/SMP CJK + mixed CJK/ASCII
	auto rare = table.TranslateText("希少漢字テスト");
	REQUIRE(rare.has_value());
	REQUIRE_EQ(*rare, "𠮷鬱齉龍々〇ヶ骨直门广复「『【】』」……——");

	auto mixed = table.TranslateText("HP回復");
	REQUIRE(mixed.has_value());
	REQUIRE_EQ(*mixed, "HP恢复50% (Potion+1) / Quest目标");

	// 9. Double-translation prevention (idempotency for both raw and ¥-normalized outputs)
	REQUIRE_FALSE(table.TranslateText("你好").has_value());
	REQUIRE_FALSE(table.TranslateText("\\C[1]红色文字\\C[0]").has_value());
	REQUIRE_FALSE(table.TranslateText("¥C[1]红色文字¥C[0]").has_value());
	REQUIRE_EQ(table.TranslateDisplayName("アレックス"), "亚历克斯");
	REQUIRE_EQ(table.TranslateDisplayName("亚历克斯"), "亚历克斯");
}

TEST_CASE("MultilineWithExactInlineEscapeLineAndCrossLineOuterWrap") {
	using Code = lcf::rpg::EventCommand::Code;
	RetromTextHook::Table table;

	auto bytes = BuildRthk(
		{{"アレックス", "亚历克斯"}},
		{},
		{
			{"今日は昇格試験の日だってのに", "今天明明是晋升考试的日子"},
			{"遅れたら、失格になるぞ！", "迟到的话可是会被淘汰的！"},
			{"もう先に行こうぜ、\\C[1]\\N[2]\\C[0]！", "我们先走吧，\\C[1]\\N[2]\\C[0]！"},
			{"外枠付き1\n外枠付き2", "外框翻译1\n外框翻译2"},
			{"はい", "是"},
			{"\\C[1]いいえ\\C[0]", "\\C[1]否\\C[0]"}
		}
	);
	REQUIRE(table.LoadFromBytes(bytes.data(), bytes.size()));

	// Multi-line message where line 3 has an exact inline-escape entry in by_text:
	// per-line lookup MUST run before cross-line control-code segmentation.
	auto multi_inline = table.TranslateText(
		"今日は昇格試験の日だってのに\n遅れたら、失格になるぞ！\nもう先に行こうぜ、¥C[1]¥N[2]¥C[0]！");
	REQUIRE(multi_inline.has_value());
	REQUIRE_EQ(
		*multi_inline,
		"今天明明是晋升考试的日子\n迟到的话可是会被淘汰的！\n我们先走吧，\\C[1]\\N[2]\\C[0]！"
	);

	// Same with leading speaker line + inline-escape line
	auto multi_speaker_inline = table.TranslateText(
		"【アレックス】\n遅れたら、失格になるぞ！\nもう先に行こうぜ、¥C[1]¥N[2]¥C[0]！");
	REQUIRE(multi_speaker_inline.has_value());
	REQUIRE_EQ(
		*multi_speaker_inline,
		"【亚历克斯】\n迟到的话可是会被淘汰的！\n我们先走吧，\\C[1]\\N[2]\\C[0]！"
	);

	// Cross-line fallback still works when a multi-line entry is wrapped in outer control codes
	auto cross_line_wrapped = table.TranslateText("¥C[2]外枠付き1\n外枠付き2¥C[0]");
	REQUIRE(cross_line_wrapped.has_value());
	REQUIRE_EQ(*cross_line_wrapped, "¥C[2]外框翻译1\n外框翻译2¥C[0]");

	// ShowMessage & ShowChoice event rewrite end-to-end with inline escapes
	lcf::rpg::Map map;
	lcf::rpg::Event ev;
	ev.ID = 1;
	lcf::rpg::EventPage page;
	page.event_commands.push_back(MakeCmd(Code::ShowMessage, 0, "今日は昇格試験の日だってのに"));
	page.event_commands.push_back(MakeCmd(Code::ShowMessage_2, 0, "遅れたら、失格になるぞ！"));
	page.event_commands.push_back(MakeCmd(Code::ShowMessage_2, 0, "もう先に行こうぜ、¥C[1]¥N[2]¥C[0]！"));
	page.event_commands.push_back(MakeCmd(Code::ShowChoice, 0, "はい/¥C[1]いいえ¥C[0]", {0}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 0, "はい", {0}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 0, "¥C[1]いいえ¥C[0]", {1}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceEnd, 0, ""));
	ev.pages.push_back(std::move(page));
	map.events.push_back(std::move(ev));

	table.RewriteMapEvents(1, map, "¥");
	const auto& cmds = map.events[0].pages[0].event_commands;
	REQUIRE_EQ(std::string(std::string_view(cmds[0].string)), "今天明明是晋升考试的日子");
	REQUIRE_EQ(std::string(std::string_view(cmds[1].string)), "迟到的话可是会被淘汰的！");
	REQUIRE_EQ(std::string(std::string_view(cmds[2].string)), "我们先走吧，¥C[1]¥N[2]¥C[0]！");
	REQUIRE_EQ(std::string(std::string_view(cmds[3].string)), "是/¥C[1]否¥C[0]");
	REQUIRE_EQ(std::string(std::string_view(cmds[4].string)), "是");
	REQUIRE_EQ(std::string(std::string_view(cmds[5].string)), "¥C[1]否¥C[0]");
}

TEST_CASE("RewriteShowMessagePaginationAndShowChoiceFallback") {
	using Code = lcf::rpg::EventCommand::Code;
	RetromTextHook::Table table;

	auto bytes = BuildRthk(
		{{"アレックス", "亚历克斯"}},
		{
			{MakeScopedKey("map0001.lmu", "ev0001.p1.cmd0"),
			 "第一行\\C[1]高光\\C[0]\n第二行\n第三行\n第四行\n第五行不截断\n第六行继续"}
		},
		{
			{"はい", "是"},
			{"いいえ", "否"},
			{"奥へ進む\n引き返す", "继续前进\n转身离开"},
			{"騎士", "骑士"},
			{"文字列画像テスト", "文字图片测试"}
		}
	);
	REQUIRE(table.LoadFromBytes(bytes.data(), bytes.size()));

	lcf::rpg::Map map;
	lcf::rpg::Event ev;
	ev.ID = 1;
	lcf::rpg::EventPage page;

	// [0..1] 2-line ShowMessage whose scoped translation expands to 6 lines -> must paginate into 4 + 2!
	page.event_commands.push_back(MakeCmd(Code::ShowMessage, 1, "原文1"));
	page.event_commands.push_back(MakeCmd(Code::ShowMessage_2, 1, "原文2"));

	// [2..7] ShowChoice using MTool per-choice fallback (no combined "はい\nいいえ" key)
	page.event_commands.push_back(MakeCmd(Code::ShowChoice, 1, "はい/いいえ", {2}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 1, "はい", {0}));
	// Nested ShowChoice using full \n-joined block match!
	page.event_commands.push_back(MakeCmd(Code::ShowChoice, 2, "奥へ進む/引き返す", {0}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 2, "奥へ進む", {0}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 2, "引き返す", {1}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceEnd, 2, ""));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 1, "いいえ", {1}));
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceOption, 1, "", {4})); // Cancel branch
	page.event_commands.push_back(MakeCmd(Code::ShowChoiceEnd, 1, ""));

	// ChangeHeroName, ChangeHeroTitle, ConditionActorName, non-name Condition, Maniac_ShowStringPicture
	page.event_commands.push_back(MakeCmd(Code::ChangeHeroName, 1, "アレックス", {1}));
	page.event_commands.push_back(MakeCmd(Code::ChangeHeroTitle, 1, "騎士", {1}));
	page.event_commands.push_back(MakeCmd(Code::ConditionalBranch, 1, "アレックス", {5, 1, 1}));
	page.event_commands.push_back(MakeCmd(Code::ConditionalBranch, 1, "アレックス", {5, 1, 2})); // Level check, NOT name
	page.event_commands.push_back(MakeCmd(
		Code::Maniac_ShowStringPicture,
		1,
		std::string("\x01" "文字列画像テスト" "\x01" "SystemAsset" "\x01" "FontAsset")));

	ev.pages.push_back(std::move(page));
	map.events.push_back(std::move(ev));

	table.RewriteMapEvents(1, map, "¥");

	const auto& cmds = map.events[0].pages[0].event_commands;
	// Original had 2 ShowMessage cmds -> expanded to 6 cmds (4 + 2), net +4 cmds.
	REQUIRE_EQ(cmds.size(), 20u);

	// Page 1 (4 lines)
	REQUIRE_EQ(cmds[0].code, static_cast<int32_t>(Code::ShowMessage));
	REQUIRE_EQ(cmds[0].indent, 1);
	REQUIRE_EQ(std::string(std::string_view(cmds[0].string)), "第一行¥C[1]高光¥C[0]");
	REQUIRE_EQ(cmds[1].code, static_cast<int32_t>(Code::ShowMessage_2));
	REQUIRE_EQ(std::string(std::string_view(cmds[1].string)), "第二行");
	REQUIRE_EQ(cmds[2].code, static_cast<int32_t>(Code::ShowMessage_2));
	REQUIRE_EQ(std::string(std::string_view(cmds[2].string)), "第三行");
	REQUIRE_EQ(cmds[3].code, static_cast<int32_t>(Code::ShowMessage_2));
	REQUIRE_EQ(std::string(std::string_view(cmds[3].string)), "第四行");

	// Page 2 (2 lines) - NOT truncated!
	REQUIRE_EQ(cmds[4].code, static_cast<int32_t>(Code::ShowMessage));
	REQUIRE_EQ(cmds[4].indent, 1);
	REQUIRE_EQ(std::string(std::string_view(cmds[4].string)), "第五行不截断");
	REQUIRE_EQ(cmds[5].code, static_cast<int32_t>(Code::ShowMessage_2));
	REQUIRE_EQ(std::string(std::string_view(cmds[5].string)), "第六行继续");

	// Outer ShowChoice (per-choice fallback) + aligned ShowChoiceOption
	REQUIRE_EQ(cmds[6].code, static_cast<int32_t>(Code::ShowChoice));
	REQUIRE_EQ(std::string(std::string_view(cmds[6].string)), "是/否");
	REQUIRE_EQ(std::string(std::string_view(cmds[7].string)), "是");

	// Nested ShowChoice (full block match)
	REQUIRE_EQ(cmds[8].code, static_cast<int32_t>(Code::ShowChoice));
	REQUIRE_EQ(std::string(std::string_view(cmds[8].string)), "继续前进/转身离开");
	REQUIRE_EQ(std::string(std::string_view(cmds[9].string)), "继续前进");
	REQUIRE_EQ(std::string(std::string_view(cmds[10].string)), "转身离开");

	// Outer second option + cancel untouched
	REQUIRE_EQ(std::string(std::string_view(cmds[12].string)), "否");
	REQUIRE_EQ(std::string(std::string_view(cmds[13].string)), "");

	// ChangeHeroName, ChangeHeroTitle, ConditionActorName, non-name Condition, ShowStringPicture
	REQUIRE_EQ(std::string(std::string_view(cmds[15].string)), "亚历克斯");
	REQUIRE_EQ(std::string(std::string_view(cmds[16].string)), "骑士");
	REQUIRE_EQ(std::string(std::string_view(cmds[17].string)), "亚历克斯");
	REQUIRE_EQ(std::string(std::string_view(cmds[18].string)), "アレックス"); // untouched
	REQUIRE_EQ(
		std::string(std::string_view(cmds[19].string)),
		std::string("\x01" "文字图片测试" "\x01" "SystemAsset" "\x01" "FontAsset")
	);
}

TEST_CASE("RewriteDatabaseWhitelistNeverTouchesAssetFilenames") {
	lcf::Data::Clear();

	lcf::rpg::Actor actor;
	actor.ID = 1;
	actor.name = "勇者";
	actor.title = "見習い";
	actor.skill_name = "特技";
	actor.character_name = "HeroSprite";
	actor.face_name = "HeroFace";
	lcf::Data::actors.push_back(actor);

	lcf::rpg::Class cls;
	cls.ID = 1;
	cls.name = "戦士";
	lcf::Data::classes.push_back(cls);

	lcf::rpg::Skill skill;
	skill.ID = 1;
	skill.name = "ファイア";
	skill.description = "炎の魔法";
	skill.using_message1 = "は炎を放った！";
	skill.using_message2 = "燃え盛る！";
	skill.sound_effect.name = "FireSE";
	lcf::Data::skills.push_back(skill);

	lcf::rpg::Item item;
	item.ID = 1;
	item.name = "薬草";
	item.description = "HPを回復";
	lcf::Data::items.push_back(item);

	lcf::rpg::Enemy enemy;
	enemy.ID = 1;
	enemy.name = "スライム";
	enemy.battler_name = "SlimeGraphic";
	lcf::Data::enemies.push_back(enemy);

	lcf::rpg::Troop troop;
	troop.ID = 1;
	troop.name = "スライム群";
	lcf::rpg::TroopPage troop_page;
	troop_page.event_commands.push_back(MakeCmd(lcf::rpg::EventCommand::Code::ShowMessage, 0, "戦闘メッセージ"));
	troop.pages.push_back(std::move(troop_page));
	lcf::Data::troops.push_back(std::move(troop));

	lcf::rpg::State state;
	state.ID = 1;
	state.name = "毒";
	state.message_actor = "は毒を受けた";
	state.message_enemy = "に毒が回った";
	state.message_already = "はすでに毒状態";
	state.message_affected = "は毒で苦しんでいる";
	state.message_recovery = "の毒が治った";
	lcf::Data::states.push_back(state);

	lcf::rpg::Attribute attr;
	attr.ID = 1;
	attr.name = "炎属性";
	lcf::Data::attributes.push_back(attr);

	lcf::rpg::BattleCommand bcmd;
	bcmd.ID = 1;
	bcmd.name = "たたかう";
	lcf::Data::battlecommands.commands.push_back(bcmd);

	lcf::Data::terms.new_game = "ニューゲーム";
	lcf::Data::terms.load_game = "コンティニュー";
	lcf::Data::terms.easyrpg_equipment_arrow = lcf::DBString(lcf::Data::terms.kDefaultTerm);

	lcf::Data::system.title_name = "TitleBG";
	lcf::Data::system.gameover_name = "GameOverBG";
	lcf::Data::system.system_name = "SystemSkin";
	lcf::Data::system.title_music.name = "TitleBGM";
	lcf::Data::system.cursor_se.name = "CursorSE";

	lcf::rpg::MapInfo map_info;
	map_info.ID = 1;
	map_info.name = "始まりの村";
	map_info.music.name = "VillageBGM";
	lcf::Data::treemap.maps.push_back(map_info);

	lcf::rpg::CommonEvent ce;
	ce.ID = 1;
	ce.event_commands.push_back(MakeCmd(lcf::rpg::EventCommand::Code::ShowMessage, 0, "コモンイベント"));
	lcf::Data::commonevents.push_back(std::move(ce));

	RetromTextHook::Table table;
	auto bytes = BuildRthk(
		{{"勇者", "勇者翻译"}},
		{},
		{
			// Display texts
			{"見習い", "见习生"},
			{"特技", "技能"},
			{"戦士", "战士"},
			{"ファイア", "火球术"},
			{"炎の魔法", "火焰魔法"},
			{"は炎を放った！", "释放了火焰！"},
			{"燃え盛る！", "熊熊燃烧！"},
			{"薬草", "药草"},
			{"HPを回復", "恢复HP"},
			{"スライム", "史莱姆"},
			{"スライム群", "史莱姆群"},
			{"戦闘メッセージ", "战斗消息"},
			{"毒", "中毒"},
			{"は毒を受けた", "中毒了"},
			{"に毒が回った", "毒发了"},
			{"はすでに毒状態", "已经中毒"},
			{"は毒で苦しんでいる", "饱受毒痛"},
			{"の毒が治った", "解毒了"},
			{"炎属性", "火属性"},
			{"たたかう", "战斗"},
			{"ニューゲーム", "开始游戏"},
			{"コンティニュー", "读取存档"},
			{"始まりの村", "初始之村"},
			{"コモンイベント", "公共事件"},
			// Adversarial asset filename collisions that MUST NOT be rewritten!
			{"HeroSprite", "BROKEN_CHAR"},
			{"HeroFace", "BROKEN_FACE"},
			{"FireSE", "BROKEN_SE"},
			{"SlimeGraphic", "BROKEN_BATTLER"},
			{"TitleBG", "BROKEN_TITLE"},
			{"GameOverBG", "BROKEN_GAMEOVER"},
			{"SystemSkin", "BROKEN_SYSTEM"},
			{"TitleBGM", "BROKEN_BGM"},
			{"CursorSE", "BROKEN_CURSOR"},
			{"VillageBGM", "BROKEN_MAP_BGM"},
			{std::string(std::string_view(lcf::Data::terms.kDefaultTerm)), "BROKEN_SENTINEL"}
		}
	);
	REQUIRE(table.LoadFromBytes(bytes.data(), bytes.size()));

	table.RewriteDatabase("¥");

	// Display fields translated
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::actors[0].name)), "勇者翻译");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::actors[0].title)), "见习生");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::actors[0].skill_name)), "技能");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::classes[0].name)), "战士");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::skills[0].name)), "火球术");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::skills[0].description)), "火焰魔法");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::skills[0].using_message1)), "释放了火焰！");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::skills[0].using_message2)), "熊熊燃烧！");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::items[0].name)), "药草");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::items[0].description)), "恢复HP");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::enemies[0].name)), "史莱姆");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::troops[0].name)), "史莱姆群");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::troops[0].pages[0].event_commands[0].string)), "战斗消息");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].name)), "中毒");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].message_actor)), "中毒了");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].message_enemy)), "毒发了");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].message_already)), "已经中毒");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].message_affected)), "饱受毒痛");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::states[0].message_recovery)), "解毒了");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::attributes[0].name)), "火属性");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::battlecommands.commands[0].name)), "战斗");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::terms.new_game)), "开始游戏");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::terms.load_game)), "读取存档");
	REQUIRE_EQ(lcf::Data::terms.easyrpg_equipment_arrow, lcf::Data::terms.kDefaultTerm);
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::treemap.maps[0].name)), "初始之村");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::commonevents[0].event_commands[0].string)), "公共事件");

	// Asset filenames MUST remain 100% untouched
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::actors[0].character_name)), "HeroSprite");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::actors[0].face_name)), "HeroFace");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::skills[0].sound_effect.name)), "FireSE");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::enemies[0].battler_name)), "SlimeGraphic");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::system.title_name)), "TitleBG");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::system.gameover_name)), "GameOverBG");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::system.system_name)), "SystemSkin");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::system.title_music.name)), "TitleBGM");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::system.cursor_se.name)), "CursorSE");
	REQUIRE_EQ(std::string(std::string_view(lcf::Data::treemap.maps[0].music.name)), "VillageBGM");

	lcf::Data::Clear();
}

TEST_SUITE_END();
