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
#include "game_message_terms.h"
#include "player.h"
#include "retrom_text_hook.h"
#include "utils.h"
#include "algo.h"
#include "game_actor.h"
#include "game_battler.h"
#include <lcf/rpg/state.h>
#include <lcf/data.h>
#include <lcf/reader_util.h>
#include "feature.h"

namespace {
	std::string DisplayBattlerName(const Game_Battler& battler) {
		return RetromTextHook::TranslateDisplayName(battler.GetName());
	}
} // namespace

namespace ActorMessage {

std::string GetLevelUpMessage(const Game_Actor& actor, int new_level) {
	const std::string actor_name = DisplayBattlerName(actor);
	std::stringstream ss;
	if (Player::IsRPG2k3E()) {
		if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_level_up_a.empty()) {
			ss << lcf::Data::terms.maniac_level_up_a << " ";
		}
		ss << actor_name;
		ss << " " << lcf::Data::terms.level_up << " ";
		ss << " " << lcf::Data::terms.level;

		if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_level_up_b.empty()) {
			ss << " " << lcf::Data::terms.maniac_level_up_b;
		}
		ss << " " << new_level;
		if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_level_up_c.empty()) {
			ss << lcf::Data::terms.maniac_level_up_c;
		}
		return ss.str();
	} else if (Player::IsRPG2kE()) {
		ss << new_level;
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.level_up,
			Utils::MakeArray('S', 'V', 'U'),
			Utils::MakeSvArray(actor_name, ss.str(), lcf::Data::terms.level)
		);
	} else {
		std::string particle, space = "";
		if (Player::IsCP932()) {
			particle = "は";
			space += " ";
		} else {
			particle = " ";
		}
		ss << actor_name;
		ss << particle << lcf::Data::terms.level << " ";
		ss << new_level << space << lcf::Data::terms.level_up;
		return ss.str();
	}
}

std::string GetLearningMessage(const Game_Actor& actor, const lcf::rpg::Skill& skill) {
	if (Player::IsRPG2kE()) {
		const std::string actor_name = DisplayBattlerName(actor);
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.skill_learned,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(actor_name, skill.name)
		);
	}
	std::stringstream ss;
	if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_skill_learned_a.empty()) {
		ss << lcf::Data::terms.maniac_skill_learned_a << " ";
	}
	ss << ToString(skill.name) + (Player::IsRPG2k3E() ? " " : "");
	ss << ToString(lcf::Data::terms.skill_learned);
	return ss.str();
}

} // namespace ActorMessage

namespace BattleMessage {

static std::string GetStateMessage(std::string_view target_name, std::string_view message) {
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S'),
			Utils::MakeSvArray(target_name)
		);
	}
	else {
		return ToString(target_name) + ToString(message);
	}
}

std::string GetStateInflictMessage(const Game_Battler& target, const lcf::rpg::State& state) {
	const std::string target_name = DisplayBattlerName(target);
	if (target.GetType() == Game_Battler::Type_Ally) {
		return GetStateMessage(target_name, state.message_actor);
	}
	if (target.GetType() == Game_Battler::Type_Enemy) {
		return GetStateMessage(target_name, state.message_enemy);
	}
	return "";
}

std::string GetStateRecoveryMessage(const Game_Battler& target, const lcf::rpg::State& state) {
	const std::string target_name = DisplayBattlerName(target);
	return GetStateMessage(target_name, state.message_recovery);
}

std::string GetStateAffectedMessage(const Game_Battler& target, const lcf::rpg::State& state) {
	const std::string target_name = DisplayBattlerName(target);
	return GetStateMessage(target_name, state.message_affected);
}

std::string GetStateAlreadyMessage(const Game_Battler& target, const lcf::rpg::State& state) {
	const std::string target_name = DisplayBattlerName(target);
	return GetStateMessage(target_name, state.message_already);
}

std::string GetDeathMessage(const Game_Battler& target) {
	const auto* state = lcf::ReaderUtil::GetElement(lcf::Data::states, 1);
	if (state) {
		return GetStateInflictMessage(target, *state);
	}
	return "";
}

static std::string GetActionFailureMessage(std::string_view source, std::string_view target, std::string_view message) {
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source, target)
		);
	}
	else {
		return ToString(target) + ToString(message);
	}
}

std::string GetPhysicalFailureMessage(const Game_Battler& source, const Game_Battler& target) {
	const std::string source_name = DisplayBattlerName(source);
	const std::string target_name = DisplayBattlerName(target);
	return GetActionFailureMessage(source_name, target_name, lcf::Data::terms.dodge);
}

std::string GetSkillFailureMessage(const Game_Battler& source, const Game_Battler& target, const lcf::rpg::Skill& skill) {
	std::string_view msg;
	switch (skill.failure_message) {
		case 0:
			msg = lcf::Data::terms.skill_failure_a;
			break;
		case 1:
			msg = lcf::Data::terms.skill_failure_b;
			break;
		case 2:
			msg = lcf::Data::terms.skill_failure_c;
			break;
		case 3:
			msg = lcf::Data::terms.dodge;
			break;
		default:
			break;
	}
	const std::string source_name = DisplayBattlerName(source);
	const std::string target_name = DisplayBattlerName(target);
	return GetActionFailureMessage(source_name, target_name, msg);
}

std::string GetUndamagedMessage(const Game_Battler& target) {
	const std::string name = DisplayBattlerName(target);
	std::string_view message = (target.GetType() == Game_Battler::Type_Ally)
		? std::string_view(lcf::Data::terms.actor_undamaged)
		: std::string_view(lcf::Data::terms.enemy_undamaged);

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S'),
			Utils::MakeSvArray(name)
		);
	}
	else {
		return name + ToString(message);
	}
}

std::string GetCriticalHitMessage(const Game_Battler& source, const Game_Battler& target) {
	std::string_view message = (target.GetType() == Game_Battler::Type_Ally)
		? std::string_view(lcf::Data::terms.actor_critical)
		: std::string_view(lcf::Data::terms.enemy_critical);

	if (Feature::HasPlaceholders()) {
		const std::string source_name = DisplayBattlerName(source);
		const std::string target_name = DisplayBattlerName(target);
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source_name, target_name)
		);
	}
	else {
		return ToString(message);
	}
}

static std::string GetHpSpRecoveredMessage(const Game_Battler& target, int value, std::string_view points) {
	const std::string target_name = DisplayBattlerName(target);
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.hp_recovery,
			Utils::MakeArray('S', 'V', 'U'),
			Utils::MakeSvArray(target_name, std::to_string(value), points)
		);
	}
	std::stringstream ss;
	std::string particle, particle2, space = "";

	ss << target_name;
	if (Player::IsCP932()) {
		particle = "の";
		particle2 = "が ";
		space += " ";
	}
	else {
		particle = particle2 = " ";
	}
	ss << particle << points << particle2;
	ss << value << space << lcf::Data::terms.hp_recovery;
	return ss.str();
}

std::string GetHpRecoveredMessage(const Game_Battler& target, int value) {
	return GetHpSpRecoveredMessage(target, value, lcf::Data::terms.health_points);
}

std::string GetSpRecoveredMessage(const Game_Battler& target, int value) {
	return GetHpSpRecoveredMessage(target, value, lcf::Data::terms.spirit_points);
}

std::string GetParameterAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value, std::string_view points) {
	const auto target_is_ally = (target.GetType() == Game_Battler::Type_Ally);
	std::string_view message = target_is_ally
		? std::string_view(lcf::Data::terms.actor_hp_absorbed)
		: std::string_view(lcf::Data::terms.enemy_hp_absorbed);
	const std::string target_name = DisplayBattlerName(target);

	if (Feature::HasPlaceholders()) {
		const std::string source_name = DisplayBattlerName(source);
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'O', 'V', 'U'),
			Utils::MakeSvArray(source_name, target_name, std::to_string(value), points)
		);
	}
	std::stringstream ss;
	std::string particle, particle2, space = "";

	ss << target_name;

	if (Player::IsCP932()) {
		particle = (target_is_ally ? "は" : "の");
		particle2 = "を ";
		space += " ";
	} else {
		particle = particle2 = " ";
	}
	ss << particle << points << particle2;
	ss << value << space << message;

	return ss.str();
}

std::string GetHpAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.health_points);
}

std::string GetSpAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.spirit_points);
}

std::string GetAtkAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.attack);
}

std::string GetDefAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.defense);
}

std::string GetSpiAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.spirit);
}

std::string GetAgiAbsorbedMessage(const Game_Battler& source, const Game_Battler& target, int value) {
	return GetParameterAbsorbedMessage(source, target, value, lcf::Data::terms.agility);
}

std::string GetDamagedMessage(const Game_Battler& target, int value) {
	bool target_is_ally = (target.GetType() == Game_Battler::Type_Ally);
	std::string_view message = target_is_ally
		? std::string_view(lcf::Data::terms.actor_damaged)
		: std::string_view(lcf::Data::terms.enemy_damaged);
	const std::string target_name = DisplayBattlerName(target);

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'V', 'U'),
			Utils::MakeSvArray(target_name, std::to_string(value), lcf::Data::terms.health_points)
		);
	}
	std::stringstream ss;
	std::string particle, space = "";
	ss << target_name;

	if (Player::IsCP932()) {
		particle = (target_is_ally ? "は " : "に ");
		space += " ";
	} else {
		particle = " ";
	}
	ss << particle << value << space << message;
	return ss.str();
}

std::string GetParameterChangeMessage(const Game_Battler& target, int value, std::string_view points) {
	const bool is_positive = (value >= 0);
	value = std::abs(value);
	if (value == 0) {
		return "";
	}

	std::string_view message = is_positive
		? std::string_view(lcf::Data::terms.parameter_increase)
	   	: std::string_view(lcf::Data::terms.parameter_decrease);
	const std::string target_name = DisplayBattlerName(target);

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'V', 'U'),
			Utils::MakeSvArray(target_name, std::to_string(value), points)
		);
	}
	std::stringstream ss;
	std::string particle, particle2, space = "";
	ss << target_name;

	if (Player::IsCP932()) {
		particle = "の";
		particle2 = "が ";
		space += " ";
	}
	else {
		particle = particle2 = " ";
	}
	ss << particle << points << particle2 << value << space;
	ss << message;

	return ss.str();
}

std::string GetSpReduceMessage(const Game_Battler& target, int value) {
	return GetParameterChangeMessage(target, -value, lcf::Data::terms.spirit_points);
}

std::string GetAtkChangeMessage(const Game_Battler& target, int value) {
	return GetParameterChangeMessage(target, value, lcf::Data::terms.attack);
}

std::string GetDefChangeMessage(const Game_Battler& target, int value) {
	return GetParameterChangeMessage(target, value, lcf::Data::terms.defense);
}

std::string GetSpiChangeMessage(const Game_Battler& target, int value) {
	return GetParameterChangeMessage(target, value, lcf::Data::terms.spirit);
}

std::string GetAgiChangeMessage(const Game_Battler& target, int value) {
	return GetParameterChangeMessage(target, value, lcf::Data::terms.agility);
}

std::string GetAttributeShiftMessage(const Game_Battler& target, int value, const lcf::rpg::Attribute& attribute) {
	const bool is_positive = (value >= 0);
	value = std::abs(value);
	if (value == 0) {
		return "";
	}
	std::string_view message = is_positive
		? std::string_view(lcf::Data::terms.resistance_increase)
		: std::string_view(lcf::Data::terms.resistance_decrease);
	std::stringstream ss;
	const std::string target_name = DisplayBattlerName(target);

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			message,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(target_name, attribute.name)
		);
	}
	std::string particle, space = "";
	ss << target_name;

	if (Player::IsCP932()) {
		particle = "は";
		space += " ";
	}
	else {
		particle = " ";
	}
	ss << particle << attribute.name << space;
	ss << message;

	return ss.str();
}

static std::string GetBasicStartMessage2k(const Game_Battler& source, std::string_view term) {
	const std::string source_name = DisplayBattlerName(source);
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			term,
			Utils::MakeArray('S'),
			Utils::MakeSvArray(source_name)
		);
	}
	return source_name + ToString(term);
}

std::string GetNormalAttackStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.attacking);
}

std::string GetDefendStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.defending);
}

std::string GetObserveStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.observing);
}

std::string GetChargeUpStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.focus);
}

std::string GetSelfDestructStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.autodestruction);
}

std::string GetEscapeStartMessage2k(const Game_Battler& source) {
	return GetBasicStartMessage2k(source, lcf::Data::terms.enemy_escape);
}

std::string GetTransformStartMessage(const Game_Battler& source, const lcf::rpg::Enemy& new_enemy) {
	const std::string source_name = DisplayBattlerName(source);
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.enemy_transform,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source_name, new_enemy.name)
		);
	}
	return source_name + ToString(lcf::Data::terms.enemy_transform);
}

static std::string GetSkillStartMessageGeneric(const Game_Battler& source, const Game_Battler* target, const lcf::rpg::Skill& skill, std::string_view usage, bool second_message = false) {
	const std::string source_name = DisplayBattlerName(source);
	std::string target_name = "???";
	if (target && Algo::IsNormalOrSubskill(skill) && Algo::SkillTargetsOne(skill)) {
		target_name = DisplayBattlerName(*target);
	}
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
				usage,
				Utils::MakeArray('S', 'O', 'U'),
				Utils::MakeSvArray(source_name, target_name, skill.name)
				);
	}
	if (second_message) {
		return ToString(usage);
	} else {
		return source_name + ToString(usage);
	}
}

std::string GetSkillFirstStartMessage2k(const Game_Battler& source, const Game_Battler* target, const lcf::rpg::Skill& skill) {
	return GetSkillStartMessageGeneric(source, target, skill, skill.using_message1);
}

std::string GetSkillSecondStartMessage2k(const Game_Battler& source, const Game_Battler* target, const lcf::rpg::Skill& skill) {
	return GetSkillStartMessageGeneric(source, target, skill, skill.using_message2, true);
}

std::string GetItemStartMessage2k(const Game_Battler& source, const lcf::rpg::Item& item) {
	const std::string source_name = DisplayBattlerName(source);
	if (item.easyrpg_using_message != lcf::rpg::Item::kDefaultMessage) {
		return Utils::ReplacePlaceholders(
			item.easyrpg_using_message,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source_name, item.name)
		);
	}

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.use_item,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source_name, item.name)
		);
	}
	std::string particle;
	if (Player::IsCP932())
		particle = "は";
	else
		particle = " ";
	return source_name + particle + ToString(item.name) + ToString(lcf::Data::terms.use_item);
}

std::string GetDoubleAttackStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_double_attack == lcf::Data::terms.kDefaultTerm) {
		return "Double Attack";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_double_attack,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

std::string GetSkillStartMessage2k3(const Game_Battler& source, const Game_Battler* target, const lcf::rpg::Skill& skill) {
	const std::string source_name = DisplayBattlerName(source);
	std::string target_name = "???";
	if (target && Algo::IsNormalOrSubskill(skill) && Algo::SkillTargetsOne(skill)) {
		target_name = DisplayBattlerName(*target);
	}
	if (skill.easyrpg_battle2k3_message == lcf::rpg::Skill::kDefaultMessage) {
		if (lcf::Data::terms.easyrpg_battle2k3_skill == lcf::Data::terms.kDefaultTerm) {
			return ToString(skill.name);
		}
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.easyrpg_battle2k3_skill,
			Utils::MakeArray('S', 'O', 'U'),
			Utils::MakeSvArray(source_name, target_name, skill.name)
		);
	}
	return Utils::ReplacePlaceholders(
		skill.easyrpg_battle2k3_message,
		Utils::MakeArray('S', 'O', 'U'),
		Utils::MakeSvArray(source_name, target_name, skill.name)
	);
}

std::string GetItemStartMessage2k3(const Game_Battler& source, const lcf::rpg::Item& item) {
	const std::string source_name = DisplayBattlerName(source);
	if (item.easyrpg_using_message == lcf::rpg::Item::kDefaultMessage) {
		if (lcf::Data::terms.easyrpg_battle2k3_item == lcf::Data::terms.kDefaultTerm) {
			return ToString(item.name);
		}
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.easyrpg_battle2k3_item,
			Utils::MakeArray('S', 'O'),
			Utils::MakeSvArray(source_name, item.name)
		);
	}
	return Utils::ReplacePlaceholders(
		item.easyrpg_using_message,
		Utils::MakeArray('S', 'O'),
		Utils::MakeSvArray(source_name, item.name)
	);
}

std::string GetObserveStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_observe == lcf::Data::terms.kDefaultTerm) {
		return "Observe";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_observe,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

std::string GetDefendStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_defend == lcf::Data::terms.kDefaultTerm) {
		return "Defend";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_defend,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

std::string GetChargeUpStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_charge == lcf::Data::terms.kDefaultTerm) {
		return "Charge Up";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_charge,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

std::string GetSelfDestructStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_selfdestruct == lcf::Data::terms.kDefaultTerm) {
		return "Self-Destruct";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_selfdestruct,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

std::string GetEscapeStartMessage2k3(const Game_Battler& source) {
	if (lcf::Data::terms.easyrpg_battle2k3_escape == lcf::Data::terms.kDefaultTerm) {
		return "Escape";
	}
	const std::string source_name = DisplayBattlerName(source);
	return Utils::ReplacePlaceholders(
		lcf::Data::terms.easyrpg_battle2k3_escape,
		Utils::MakeArray('S'),
		Utils::MakeSvArray(source_name)
	);
}

} // namespace BattleMessage

namespace PartyMessage {

std::string GetExperienceGainedMessage(int exp) {
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.exp_received,
			Utils::MakeArray('V', 'U'),
			Utils::MakeSvArray(std::to_string(exp), lcf::Data::terms.exp_short)
		);
	}
	std::string space = Player::IsRPG2k3E() ? " " : "";
	std::stringstream ss;
	if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_exp_received_a.empty()) {
		ss << lcf::Data::terms.maniac_exp_received_a << " ";
	}
	ss << exp << space << lcf::Data::terms.exp_received;
	return ss.str();
}

std::string GetGoldReceivedMessage(int money) {
	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.gold_recieved_a,
			Utils::MakeArray('V', 'U'),
			Utils::MakeSvArray(std::to_string(money), lcf::Data::terms.gold)
		);
	}
	std::stringstream ss;
	ss << lcf::Data::terms.gold_recieved_a << " " << money << lcf::Data::terms.gold << lcf::Data::terms.gold_recieved_b;
	return ss.str();
}

std::string GetItemReceivedMessage(const lcf::rpg::Item* item) {
	// No Output::Warning needed here, reported later when the item is added
	std::string_view item_name = item ? std::string_view(item->name) : std::string_view("??? BAD ITEM ???");

	if (Feature::HasPlaceholders()) {
		return Utils::ReplacePlaceholders(
			lcf::Data::terms.item_recieved,
			Utils::MakeArray('S'),
			Utils::MakeSvArray(item_name)
		);
	}
	std::string space = Player::IsRPG2k3E() ? " " : "";
	std::stringstream ss;
	if (Player::IsPatchManiac() && !lcf::Data::terms.maniac_item_received_a.empty()) {
		ss << lcf::Data::terms.maniac_item_received_a << " ";
	}
	ss << item_name << space << lcf::Data::terms.item_recieved;
	return ss.str();
}

} // namespace PartyMessage
