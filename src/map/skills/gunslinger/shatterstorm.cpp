// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "shatterstorm.hpp"

#include "map/status.hpp"

SkillShatterStorm::SkillShatterStorm() : SkillImplRecursiveDamageSplash(RL_S_STORM) {
}

void SkillShatterStorm::applyAdditionalEffects(block_list *src, block_list *target, uint16 skill_lv, t_tick tick, int32 attack_type, enum damage_lv dmg_lv) const {
	status_data* sstatus = status_get_status_data(*src);
	status_data* tstatus = status_get_status_data(*target);

	// Minimum chance of 5%/10%/15%/20%/25% (kRO update 2014-02-12)
	const int32 min_rate = 5 * skill_lv;
	// Only DEX and AGI above 100 count
	const int32 rate = min_rate + max(0, (sstatus->dex - 100) / 4) - max(0, (tstatus->agi - 100) / 4) - status_get_lv(target) / 10;

	skill_break_equip(src, target, EQP_HEAD_TOP, 100 * max(min_rate, rate), BCT_ENEMY);
}

void SkillShatterStorm::calculateSkillRatio(const Damage *wd, const block_list *src, const block_list *target, uint16 skill_lv, int32 &base_skillratio, int32 mflag) const {
	base_skillratio += -100 + 1700 + 200 * skill_lv;
}
