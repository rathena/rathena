// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "slugshot.hpp"

#include <common/utils.hpp>

#include "map/battle.hpp"
#include "map/path.hpp"
#include "map/status.hpp"

SkillSlugShot::SkillSlugShot() : WeaponSkillImpl(RL_SLUGSHOT) {
}

void SkillSlugShot::calculateSkillRatio(const Damage* wd, const block_list* src, const block_list* target, uint16 skill_lv, int32& skillratio, int32 mflag) const {
	const status_data* tstatus = status_get_status_data(*target);

	if (target->type == BL_MOB) {
		skillratio += -100 + 1200 * skill_lv;
	} else {
		skillratio += -100 + 2000 * skill_lv;
	}
	skillratio *= 2 + tstatus->size;
}

void SkillSlugShot::modifyHitRate(int16& hit_rate, const block_list* src, const block_list* target, uint16 skill_lv) const {
	int32 dist = static_cast<int32>(distance_math_bl(src, target));

	if (dist > 2) {
		// Each cell from the 3rd on lowers the final hit chance. Different each level
		// -10%:-9%:-8%:-7%:-6%
		int32 penalty = (11 - skill_lv) * (dist - 2);

		hit_rate = cap_value(hit_rate, battle_config.min_hitrate, battle_config.max_hitrate);
		hit_rate = static_cast<int16>(hit_rate * (100 - penalty) / 100);
	}
}
