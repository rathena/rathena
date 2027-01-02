// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "platinumalter.hpp"

#include "map/clif.hpp"
#include "map/status.hpp"

SkillPlatinumAlter::SkillPlatinumAlter() : SkillImpl(RL_P_ALTER) {
}

void SkillPlatinumAlter::castendNoDamageId(block_list *src, block_list *target, uint16 skill_lv, t_tick tick, int32& flag) const {
	t_tick duration = skill_get_time(getSkillId(), skill_lv);
	bool success = sc_start(src, target, SC_P_ALTER, 100, skill_lv, duration);

	if (success) {
		// The barrier is a Kyrie Eleison with its own values and replaces an active one
		status_change_end(target, SC_KYRIE);
		sc_start4(src, target, SC_KYRIE, 100, skill_lv, status_get_max_hp(target) * 5 * skill_lv / 100, 3 + skill_lv, 0, duration);
	}

	clif_skill_nodamage(src, *target, getSkillId(), skill_lv, success);
}
