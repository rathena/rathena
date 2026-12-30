// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "scaroftarou.hpp"

#include "map/pc.hpp"
#include "map/status.hpp"

SkillScarofTarou::SkillScarofTarou() : WeaponSkillImpl(SU_SCAROFTAROU) {
}

void SkillScarofTarou::applyAdditionalEffects(block_list *src, block_list *target, uint16 skill_lv, t_tick tick, int32 attack_type, enum damage_lv dmg_lv) const {
	const map_session_data* sd = BL_CAST(BL_PC, src);

	if (sd == nullptr)
		return;

	// Bite chance: Base DEX / 5 + Job Level
	// The stun starts together with the bite and is not affected by the caster's level
	if (sc_start(src, target, SC_BITESCAR, sd->status.dex / 5 + sd->status.job_level, skill_lv, skill_get_time(getSkillId(), skill_lv)))
		sc_start(target, target, SC_STUN, 100, skill_lv, skill_get_time2(getSkillId(), skill_lv));
}

void SkillScarofTarou::calculateSkillRatio(const Damage *wd, const block_list *src, const block_list *target, uint16 skill_lv, int32 &base_skillratio, int32 mflag) const {
	const map_session_data* sd = BL_CAST(BL_PC, src);
	const status_change* tsc = status_get_sc(target);

	base_skillratio += -100 + 100 * skill_lv;
	if (sd && pc_checkskill(sd, SU_SPIRITOFLIFE))
		base_skillratio += base_skillratio * status_get_hp(src) / status_get_max_hp(src);
	// Double damage against bosses and targets that are already bitten
	if (status_get_class_(target) == CLASS_BOSS)
		base_skillratio *= 2;
	if (tsc != nullptr && tsc->hasSCE(SC_BITESCAR))
		base_skillratio *= 2;
}
