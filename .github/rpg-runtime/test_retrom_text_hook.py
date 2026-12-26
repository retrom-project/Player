#!/usr/bin/env python3
"""Unit and regression tests for EasyRPG RetromTextHook (RTXTTHK1) support."""

from __future__ import annotations

import json
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
MAGIC = b"RTXTTHK1"
VERSION = 1
FLAG_FONT_PRIORITY = 1 << 0


def encode_rthk(
    speakers: dict[str, str],
    by_id: dict[str, str],
    by_text: dict[str, str],
    font_priority: bool = True,
) -> bytes:
    """Encode an RTXTTHK1 binary payload matching retrom-runtime's wire format."""
    parts = [MAGIC, struct.pack("<II", VERSION, FLAG_FONT_PRIORITY if font_priority else 0)]
    for section in (speakers, by_id, by_text):
        items = sorted(section.items(), key=lambda kv: kv[0])
        parts.append(struct.pack("<I", len(items)))
        for key, value in items:
            key_b = key.encode("utf-8")
            val_b = value.encode("utf-8")
            parts.append(struct.pack("<I", len(key_b)))
            parts.append(key_b)
            parts.append(struct.pack("<I", len(val_b)))
            parts.append(val_b)
    return b"".join(parts)


MOCK_LCF_HEADERS: dict[str, str] = {
    "lcf/dbstring.h": r"""
#pragma once
#include <string>
#include <string_view>
namespace lcf {
class DBString {
public:
	DBString() = default;
	DBString(std::string s) : data_(std::move(s)) {}
	DBString(std::string_view sv) : data_(sv) {}
	DBString(const char* s) : data_(s ? s : "") {}
	operator std::string_view() const { return data_; }
	bool empty() const { return data_.empty(); }
	size_t size() const { return data_.size(); }
	const char* c_str() const { return data_.c_str(); }
	bool operator==(std::string_view other) const { return std::string_view(data_) == other; }
	bool operator!=(std::string_view other) const { return std::string_view(data_) != other; }
private:
	std::string data_;
};
}
""",
    "lcf/rpg/eventcommand.h": r"""
#pragma once
#include <cstdint>
#include <vector>
#include <lcf/dbstring.h>
namespace lcf {
template <typename T>
class DBArray {
public:
	DBArray() = default;
	template <typename Iter>
	DBArray(Iter first, Iter last) : data_(first, last) {}
	bool empty() const { return data_.empty(); }
	size_t size() const { return data_.size(); }
	T& operator[](size_t i) { return data_[i]; }
	const T& operator[](size_t i) const { return data_[i]; }
private:
	std::vector<T> data_;
};
}
namespace lcf::rpg {
class EventCommand {
public:
	enum class Code : int32_t {
		ShowMessage = 10110,
		ShowMessage_2 = 20110,
		ShowChoice = 10140,
		ShowChoiceOption = 20140,
		ShowChoiceEnd = 20141,
		ChangeHeroName = 10610,
		ChangeHeroTitle = 10620,
		ConditionalBranch = 12010,
		Maniac_ShowStringPicture = 3001
	};
	int32_t code = 0;
	int32_t indent = 0;
	DBString string;
	lcf::DBArray<int32_t> parameters;
};
}
""",
    "lcf/rpg/terms.h": r"""
#pragma once
#include <string_view>
#include <lcf/dbstring.h>
namespace lcf::rpg {
struct Terms {
	static constexpr std::string_view kDefaultTerm = "\x01";
	DBString new_game;
	DBString load_game;
	DBString exit_game;
	DBString easyrpg_equipment_arrow = DBString(kDefaultTerm);
};
}
""",
    "lcf/rpg/map.h": r"""
#pragma once
#include <cstdint>
#include <vector>
#include <lcf/rpg/eventcommand.h>
namespace lcf::rpg {
struct EventPage {
	std::vector<EventCommand> event_commands;
};
struct Event {
	int32_t ID = 0;
	DBString name;
	std::vector<EventPage> pages;
};
class Map {
public:
	std::vector<Event> events;
};
}
""",
    "lcf/rpg/mapinfo.h": r"""
#pragma once
#include <cstdint>
#include <lcf/dbstring.h>
namespace lcf::rpg {
struct Music { DBString name; };
struct Sound { DBString name; };
struct MapInfo {
	int32_t ID = 0;
	DBString name;
	Music music;
};
}
""",
    "lcf/data.h": r"""
#pragma once
#include <cstdint>
#include <string_view>
#include <vector>
#include <lcf/dbstring.h>
#include <lcf/rpg/eventcommand.h>
#include <lcf/rpg/mapinfo.h>
#include <lcf/rpg/terms.h>

namespace lcf::rpg {
struct Actor {
	int32_t ID = 0;
	DBString name;
	DBString title;
	DBString skill_name;
	DBString character_name;
	DBString face_name;
};
struct Class { int32_t ID = 0; DBString name; };
struct Skill {
	static constexpr std::string_view kDefaultMessage = "\x01";
	int32_t ID = 0;
	DBString name;
	DBString description;
	DBString using_message1;
	DBString using_message2;
	DBString easyrpg_battle2k3_message = DBString(kDefaultMessage);
	Sound sound_effect;
};
struct Item {
	static constexpr std::string_view kDefaultMessage = "\x01";
	int32_t ID = 0;
	DBString name;
	DBString description;
	DBString easyrpg_using_message = DBString(kDefaultMessage);
};
struct Enemy { int32_t ID = 0; DBString name; DBString battler_name; };
struct TroopPage { std::vector<EventCommand> event_commands; };
struct Troop { int32_t ID = 0; DBString name; std::vector<TroopPage> pages; };
struct State {
	int32_t ID = 0;
	DBString name;
	DBString message_actor;
	DBString message_enemy;
	DBString message_already;
	DBString message_affected;
	DBString message_recovery;
};
struct Attribute { int32_t ID = 0; DBString name; };
struct BattleCommand { int32_t ID = 0; DBString name; };
struct BattleCommands { std::vector<BattleCommand> commands; };
struct System {
	DBString title_name;
	DBString gameover_name;
	DBString system_name;
	Music title_music;
	Sound cursor_se;
};
struct CommonEvent { int32_t ID = 0; std::vector<EventCommand> event_commands; };
struct TreeMap { std::vector<MapInfo> maps; };
struct Database {
	std::vector<Actor> actors;
	std::vector<Class> classes;
	std::vector<Skill> skills;
	std::vector<Item> items;
	std::vector<Enemy> enemies;
	std::vector<Troop> troops;
	std::vector<State> states;
	std::vector<Attribute> attributes;
	BattleCommands battlecommands;
	Terms terms;
	System system;
	std::vector<CommonEvent> commonevents;
};

struct FieldContextParent {
	std::string_view name;
	const FieldContextParent* parent = nullptr;
	int index = -1;
};
struct FieldContext {
	std::string_view name;
	const FieldContextParent* parent = nullptr;
	int index = -1;
};

template <typename Fn>
void ForEachString(Database& db, Fn&& fn) {
	FieldContextParent terms_parent{"terms", nullptr, -1};
	FieldContext f_new{"new_game", &terms_parent, -1};
	fn(db.terms.new_game, f_new);
	FieldContext f_load{"load_game", &terms_parent, -1};
	fn(db.terms.load_game, f_load);
	FieldContext f_exit{"exit_game", &terms_parent, -1};
	fn(db.terms.exit_game, f_exit);
	FieldContext f_arrow{"easyrpg_equipment_arrow", &terms_parent, -1};
	fn(db.terms.easyrpg_equipment_arrow, f_arrow);
	// Also visit system.title_name to prove our filter ignores non-terms!
	FieldContextParent sys_parent{"system", nullptr, -1};
	FieldContext f_title{"title_name", &sys_parent, -1};
	fn(db.system.title_name, f_title);
}
} // namespace lcf::rpg

namespace lcf::Data {
inline rpg::Database data;
inline std::vector<rpg::Actor>& actors = data.actors;
inline std::vector<rpg::Class>& classes = data.classes;
inline std::vector<rpg::Skill>& skills = data.skills;
inline std::vector<rpg::Item>& items = data.items;
inline std::vector<rpg::Enemy>& enemies = data.enemies;
inline std::vector<rpg::Troop>& troops = data.troops;
inline std::vector<rpg::State>& states = data.states;
inline std::vector<rpg::Attribute>& attributes = data.attributes;
inline rpg::BattleCommands& battlecommands = data.battlecommands;
inline rpg::Terms& terms = data.terms;
inline rpg::System& system = data.system;
inline std::vector<rpg::CommonEvent>& commonevents = data.commonevents;
inline rpg::TreeMap treemap;

inline void Clear() {
	data = rpg::Database();
	treemap = rpg::TreeMap();
}
} // namespace lcf::Data
""",
}


class RetromTextHookTests(unittest.TestCase):
    def test_startup_ordering_and_font_priority_in_player_cpp(self) -> None:
        source = (ROOT / "src/player.cpp").read_text(encoding="utf-8")
        detect = source.index("FileFinder::IsMajorUpdatedTree()")
        init_hook = source.index("RetromTextHook::Init()", detect)
        rewrite = source.index("RetromTextHook::RewriteDatabaseAndEvents()", init_hook)
        reset_objs = source.index("ResetGameObjects();", rewrite)
        load_fonts = source.index("LoadFonts();", reset_objs)
        self.assertLess(detect, init_hook)
        self.assertLess(init_hook, rewrite)
        self.assertLess(rewrite, reset_objs)
        self.assertLess(reset_objs, load_fonts)

        # LoadFonts keeps built-in WQY when FontPriority() is true and attaches optional FreeType fallback
        load_fonts_fn = source.split("void Player::LoadFonts() {", 1)[1].split("\n}\n", 1)[0]
        reset_default = load_fonts_fn.index("Font::ResetDefault();")
        font_prio_guard = load_fonts_fn.index("if (RetromTextHook::FontPriority())", reset_default)
        fallback_open = load_fonts_fn.index("RetromTextHook::kFallbackFontPath", font_prio_guard)
        set_bitmap_fb = load_fonts_fn.index("Font::SetBitmapFallbackFont", fallback_open)
        bundled_open = load_fonts_fn.index('FileFinder::OpenFont("Font")', set_bitmap_fb)
        self.assertLess(reset_default, font_prio_guard)
        self.assertLess(font_prio_guard, fallback_open)
        self.assertLess(fallback_open, set_bitmap_fb)
        self.assertLess(set_bitmap_fb, bundled_open)

        # IsCP932 returns false and IsCP936 returns true when FontPriority() is active
        is_cp932 = source.split("bool Player::IsCP932() {", 1)[1].split("\n}\n", 1)[0]
        is_cp936 = source.split("bool Player::IsCP936() {", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("if (RetromTextHook::FontPriority()) {\n\t\treturn false;", is_cp932)
        self.assertIn("if (RetromTextHook::FontPriority()) {\n\t\treturn true;", is_cp936)

    def test_bitmap_font_freetype_fallback_hooks_and_lifecycle(self) -> None:
        font_h = (ROOT / "src/font.h").read_text(encoding="utf-8")
        font_cpp = (ROOT / "src/font.cpp").read_text(encoding="utf-8")
        hook_h = (ROOT / "src/retrom_text_hook.h").read_text(encoding="utf-8")

        self.assertIn('kFallbackFontPath = "/retrom-font.ttf"', hook_h)
        self.assertIn("static void SetBitmapFallbackFont(FontRef fallback);", font_h)
        self.assertIn("virtual bool vHasGlyph(char32_t) const", font_h)

        v_get_size = font_cpp.split("Rect BitmapFont::vGetSize(char32_t glyph) const {", 1)[1].split("\n}\n", 1)[0]
        v_render = font_cpp.split("Font::GlyphRet BitmapFont::vRender(char32_t glyph) const {", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("bm_glyph == &BITMAPFONT_REPLACEMENT_GLYPH && fallback_font && fallback_font->vHasGlyph(glyph)", v_get_size)
        self.assertIn("bm_glyph == &BITMAPFONT_REPLACEMENT_GLYPH && fallback_font && fallback_font->vHasGlyph(glyph)", v_render)

        ft_has_glyph = font_cpp.split("bool FTFont::vHasGlyph(char32_t glyph) const {", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("FT_Get_Char_Index(face, glyph) != 0", ft_has_glyph)

        set_fb = font_cpp.split("void Font::SetBitmapFallbackFont(FontRef fallback) {", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("gothic->SetFallbackFont(", set_fb)
        self.assertIn("mincho->SetFallbackFont(", set_fb)

        reset_def = font_cpp.split("void Font::ResetDefault() {", 1)[1].split("\n}\n", 1)[0]
        dispose = font_cpp.split("void Font::Dispose() {", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("SetBitmapFallbackFont(nullptr);", reset_def)
        self.assertIn("SetBitmapFallbackFont(nullptr);", dispose)
        self.assertLess(dispose.index("SetBitmapFallbackFont(nullptr);"), dispose.index("FT_Done_Library(library);"))

    def test_map_save_and_old_lsd_display_hooks_present(self) -> None:
        game_map = (ROOT / "src/game_map.cpp").read_text(encoding="utf-8")
        setup_common = game_map.split("void Game_Map::SetupCommon() {", 1)[1].split("\n}\n", 1)[0]
        clone_event = game_map.split("bool Game_Map::CloneMapEvent(", 1)[1].split("\n}\n", 1)[0]
        self.assertIn("RetromTextHook::RewriteMapEvents(GetMapId(), *map);", setup_common)
        self.assertIn("RetromTextHook::RewriteMapEvents(src_map_id, *source_map_storage);", clone_event)

        scene_save = (ROOT / "src/scene_save.cpp").read_text(encoding="utf-8")
        self.assertIn("(Tr::HasActiveTranslation() || RetromTextHook::IsActive()) ? 65001 : 0", scene_save)

        pending_msg = (ROOT / "src/pending_message.cpp").read_text(encoding="utf-8")
        self.assertIn("RetromTextHook::TranslateDisplayName(actor->GetName())", pending_msg)

        window_base = (ROOT / "src/window_base.cpp").read_text(encoding="utf-8")
        self.assertIn("RetromTextHook::TranslateDisplayName(actor.GetName())", window_base)
        self.assertIn("RetromTextHook::TranslateDisplayText(actor.GetTitle())", window_base)

        window_savefile = (ROOT / "src/window_savefile.cpp").read_text(encoding="utf-8")
        self.assertIn("RetromTextHook::TranslateDisplayName(data.hero_name)", window_savefile)

        interp = (ROOT / "src/game_interpreter.cpp").read_text(encoding="utf-8")
        self.assertIn("RetromTextHook::TranslateDisplayName(actor->GetName()) == std::string_view(com.string)", interp)

    def test_independent_of_native_language_menu_and_csp_clean(self) -> None:
        translation_src = (ROOT / "src/translation.cpp").read_text(encoding="utf-8")
        self.assertNotIn("RetromTextHook", translation_src)
        cmake_src = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("src/retrom_text_hook.cpp", cmake_src)
        self.assertIn("src/retrom_text_hook.h", cmake_src)

        for js_file in (ROOT / "resources/emscripten").glob("*.js"):
            text = js_file.read_text(encoding="utf-8")
            self.assertIsNone(re.search(r"\b(?:Function|eval)\s*\(", text), f"CSP violation in {js_file}")

    def test_native_cpp_doctest_and_file_roundtrip(self) -> None:
        compiler = shutil.which("g++") or shutil.which("clang++")
        if compiler is None:
            self.skipTest("No native C++17 compiler available")

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            inc_dir = tmp_path / "include"
            for rel, content in MOCK_LCF_HEADERS.items():
                dest = inc_dir / rel
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_text(content, encoding="utf-8")

            rthk_path = tmp_path / "sample.rthk"
            rthk_path.write_bytes(
                encode_rthk(
                    speakers={"アレックス": "亚历克斯"},
                    by_id={"map0001.lmu\0ev0001.p1.cmd0": "文件加载测试"},
                    by_text={"こんにちは": "你好，𠮷鬱齉门复"},
                    font_priority=True,
                )
            )
            bad_rthk_path = tmp_path / "malformed.rthk"
            bad_rthk_path.write_bytes(b"NOT_RTXTTHK1_PAYLOAD")

            main_cpp = tmp_path / "standalone_main.cpp"
            main_cpp.write_text(
                f"""
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#define DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS 1
#include "doctest.h"
#include "retrom_text_hook.h"

TEST_CASE("PythonEncodedRthkFileRoundtrip") {{
	RetromTextHook::Table t;
	REQUIRE(t.LoadFromFile({json.dumps(str(rthk_path))}));
	REQUIRE(t.IsActive());
	REQUIRE(t.FontPriority());
	auto s = t.TranslateText("こんにちは");
	REQUIRE(s.has_value());
	REQUIRE_EQ(*s, "你好，𠮷鬱齉门复");
	auto scoped = t.ResolveScopedById({{"map0001.lmu"}}, {{"ev0001.p1.cmd0"}});
	REQUIRE(scoped.has_value());
	REQUIRE_EQ(*scoped, "文件加载测试");
	REQUIRE_FALSE(t.LoadFromFile({json.dumps(str(bad_rthk_path))}));
	REQUIRE_FALSE(t.IsActive());
}}
""",
                encoding="utf-8",
            )

            binary = tmp_path / "retrom_text_hook_test"
            cmd = [
                compiler,
                "-std=c++17",
                "-fno-exceptions",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-DRETROM_TEXT_HOOK_STANDALONE_TEST=1",
                "-DDOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS=1",
                f"-I{inc_dir}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'tests'}",
                str(ROOT / "src/retrom_text_hook.cpp"),
                str(ROOT / "tests/retrom_text_hook.cpp"),
                str(main_cpp),
                "-o",
                str(binary),
            ]
            compile_res = subprocess.run(cmd, capture_output=True, text=True, check=False)
            self.assertEqual(
                compile_res.returncode,
                0,
                f"C++ compile failed:\nSTDOUT:\n{compile_res.stdout}\nSTDERR:\n{compile_res.stderr}",
            )

            run_res = subprocess.run([str(binary)], capture_output=True, text=True, check=False)
            self.assertEqual(
                run_res.returncode,
                0,
                f"C++ tests failed:\nSTDOUT:\n{run_res.stdout}\nSTDERR:\n{run_res.stderr}",
            )


if __name__ == "__main__":
    unittest.main()
