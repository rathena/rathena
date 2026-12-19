// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "quest.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <ctime>
#include <string>
#include <unordered_map>

#include <common/cbasetypes.hpp>
#include <common/malloc.hpp>
#include <common/nullpo.hpp>
#include <common/random.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/strlib.hpp>
#include <common/utilities.hpp>
#include <common/utils.hpp>

#include "battle.hpp"
#include "chrif.hpp"
#include "clif.hpp"
#include "intif.hpp"
#include "itemdb.hpp"
#include "log.hpp"
#include "map.hpp"
#include "mob.hpp"
#include "party.hpp"
#include "pc.hpp"

using namespace rathena;

static int32 split_exact_quest_time(char* modif_p, int32* week, int32* day, int32* hour, int32* minute, int32 *second);

static const std::unordered_map<std::string, uint8> kafra_membership_detail_types = {
	{ "Hunt_ID", KMD_HUNT_ID },
	{ "Hunt_Property", KMD_HUNT_PROPERTY },
	{ "Hunt_Level", KMD_HUNT_LEVEL },
	{ "Hunt_Scale", KMD_HUNT_SCALE },
	{ "Hunt_Race", KMD_HUNT_RACE },
	{ "Hunt_Map", KMD_HUNT_MAP },
	{ "Refined_ItemID", KMD_REFINED_ITEMID },
	{ "Refined_IsSuccess", KMD_REFINED_ISSUCCESS },
	{ "Perfect_Enchant_ID", KMD_PERFECT_ENCHANT_ID },
	{ "PickupItem_ID", KMD_PICKUPITEM_ID },
	{ "QuestItem_ID", KMD_QUESTITEM_ID },
	{ "Meet_NPC", KMD_MEET_NPC },
	{ "Taming_ID", KMD_TAMING_ID },
	{ "Taming_IsSuccess", KMD_TAMING_ISSUCCESS },
	{ "QuestClear_ID", KMD_QUESTCLEAR_ID },
	{ "Consume_ItemID", KMD_CONSUME_ITEMID },
};

static const std::unordered_map<std::string, uint8> kafra_membership_operators = {
	{ "Equal", 1 },
	{ "Over", 2 },
	{ "Under", 3 },
	{ "OverEqual", 4 },
	{ "UnderEqual", 5 },
};

const std::string KafraMembershipMissionDatabase::getDefaultLocation() {
	return std::string(db_path) + "/kafra_membership_mission_db.yml";
}

uint64 KafraMembershipMissionDatabase::parseBodyNode(const ryml::NodeRef& node) {
	uint32 id;

	if (!this->asUInt32(node, "Id", id))
		return 0;

	auto mission = std::make_shared<s_kafra_membership_mission>();

	mission->id = id;

	if (!this->asString(node, "Name", mission->name) || !this->asUInt32(node, "Kexp", mission->kexp))
		return 0;
	if (this->nodeExists(node, "CompleteCount") && !this->asUInt32(node, "CompleteCount", mission->complete_count))
		return 0;
	if (this->nodeExists(node, "ProgressSum") && !this->asBool(node, "ProgressSum", mission->progress_sum))
		return 0;
	if (!this->nodeExists(node, "Conditions")) {
		this->invalidWarning(node, "Kafra Membership mission %u has no Conditions.\n", id);
		return 0;
	}

	for (const ryml::NodeRef& condition_node : node["Conditions"]) {
		s_kafra_membership_condition condition;

		if (!this->asUInt32(condition_node, "Id", condition.id) || !this->asUInt32(condition_node, "Goal", condition.goal))
			return 0;
		if (condition.goal == 0) {
			this->invalidWarning(condition_node["Goal"], "Goal must be at least 1.\n");
			return 0;
		}
		if (this->nodeExists(condition_node, "Party") && !this->asBool(condition_node, "Party", condition.party))
			return 0;
		if (this->nodeExists(condition_node, "AnyDetail") && !this->asBool(condition_node, "AnyDetail", condition.any))
			return 0;
		if (!this->nodeExists(condition_node, "Details")) {
			this->invalidWarning(condition_node, "Condition %u has no Details.\n", condition.id);
			return 0;
		}

		for (const ryml::NodeRef& detail_node : condition_node["Details"]) {
			s_kafra_membership_detail detail;
			std::string type;

			if (!this->asString(detail_node, "Type", type))
				return 0;

			auto type_it = kafra_membership_detail_types.find(type);

			if (type_it == kafra_membership_detail_types.end()) {
				this->invalidWarning(detail_node["Type"], "Unknown detail type %s.\n", type.c_str());
				return 0;
			}
			detail.type = type_it->second;

			if (this->nodeExists(detail_node, "Value") && !this->asInt64(detail_node, "Value", detail.value))
				return 0;
			if (this->nodeExists(detail_node, "String") && !this->asString(detail_node, "String", detail.text))
				return 0;
			if (this->nodeExists(detail_node, "Operator")) {
				std::string op;

				if (!this->asString(detail_node, "Operator", op))
					return 0;

				auto op_it = kafra_membership_operators.find(op);

				if (op_it == kafra_membership_operators.end()) {
					this->invalidWarning(detail_node["Operator"], "Unknown operator %s.\n", op.c_str());
					return 0;
				}
				detail.op = op_it->second;
			}
			condition.details.push_back(detail);
		}
		mission->conditions.push_back(condition);
	}

	if (mission->conditions.empty()) {
		this->invalidWarning(node["Conditions"], "Conditions list cannot be empty.\n");
		return 0;
	}

	this->put(id, mission);
	return 1;
}

static time_t kafra_membership_parse_time(const std::string& value, bool& ok) {
	int32 year, month, day, hour, minute;

	ok = sscanf(value.c_str(), "%d-%d-%d %d:%d", &year, &month, &day, &hour, &minute) == 5 &&
		month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour >= 0 && hour < 24 && minute >= 0 && minute < 60;
	if (!ok)
		return 0;

	year -= month <= 2;
	const int64 era = (year >= 0 ? year : year - 399) / 400;
	const int64 yoe = year - era * 400;
	const int64 doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
	const int64 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	const int64 days = era * 146097 + doe - 719468;

	return static_cast<time_t>(days * 86400 + hour * 3600 + minute * 60 - 9 * 3600);
}

const std::string KafraMembershipDatabase::getDefaultLocation() {
	return std::string(db_path) + "/kafra_membership_db.yml";
}

uint64 KafraMembershipDatabase::parseBodyNode(const ryml::NodeRef& node) {
	uint32 id;

	if (!this->asUInt32(node, "Id", id))
		return 0;

	auto km = std::make_shared<s_kafra_membership>();

	km->id = id;

	if (!this->asString(node, "Name", km->name))
		return 0;
	if (this->nodeExists(node, "UnlockLevel") && !this->asUInt16(node, "UnlockLevel", km->unlock_level))
		return 0;
	if (this->nodeExists(node, "WeeklyKexpLimit") && !this->asUInt32(node, "WeeklyKexpLimit", km->weekly_limit))
		return 0;

	const char* time_keys[] = { "Begin", "RewardPeriod", "Expire" };
	time_t* time_values[] = { &km->begin, &km->reward_period, &km->expire };

	for (size_t i = 0; i < 3; i++) {
		std::string value;
		bool ok;

		if (!this->asString(node, time_keys[i], value))
			return 0;
		*time_values[i] = kafra_membership_parse_time(value, ok);
		if (!ok) {
			this->invalidWarning(node[c4::to_csubstr(time_keys[i])], "Invalid time %s, use YYYY-MM-DD HH:MM.\n", value.c_str());
			return 0;
		}
	}

	if (this->nodeExists(node, "DailyResetHour")) {
		uint16 hour;

		if (!this->asUInt16(node, "DailyResetHour", hour))
			return 0;
		if (hour > 23) {
			this->invalidWarning(node["DailyResetHour"], "DailyResetHour must be 0~23.\n");
			return 0;
		}
		km->reset_hour = static_cast<uint8>(hour);
	}
	if (this->nodeExists(node, "WeeklyResetDay")) {
		uint16 weekday;

		if (!this->asUInt16(node, "WeeklyResetDay", weekday))
			return 0;
		if (weekday > 6) {
			this->invalidWarning(node["WeeklyResetDay"], "WeeklyResetDay must be 0~6.\n");
			return 0;
		}
		km->reset_weekday = static_cast<uint8>(weekday);
	}

	const char* group_keys[] = { "Daily", "Weekly", "Season" };

	for (size_t i = 0; i < 3; i++) {
		if (!this->nodeExists(node, group_keys[i]))
			continue;

		const ryml::NodeRef& group_node = node[c4::to_csubstr(group_keys[i])];
		s_kafra_membership_group& group = km->groups[i];

		if (!this->asUInt16(group_node, "Count", group.count))
			return 0;
		if (this->nodeExists(group_node, "AutoAccept") && !this->asBool(group_node, "AutoAccept", group.auto_accept))
			return 0;
		if (!this->nodeExists(group_node, "Missions"))
			continue;

		for (const ryml::NodeRef& mission_node : group_node["Missions"]) {
			uint32 mission_id = 0;

			c4::from_chars(mission_node.val(), &mission_id);
			if (kafra_membership_mission_db.find(mission_id) == nullptr) {
				this->invalidWarning(mission_node, "Unknown Kafra Membership mission %u.\n", mission_id);
				continue;
			}
			group.missions.push_back(mission_id);
		}
	}

	if (this->nodeExists(node, "RerollCost")) {
		for (const ryml::NodeRef& cost_node : node["RerollCost"]) {
			uint32 cost = 0;

			c4::from_chars(cost_node.val(), &cost);
			km->reroll_cost.push_back(cost);
		}
	}

	if (!this->nodeExists(node, "Levels")) {
		this->invalidWarning(node, "Kafra Membership %u has no Levels.\n", id);
		return 0;
	}
	for (const ryml::NodeRef& level_node : node["Levels"]) {
		uint16 level;
		uint32 kexp;

		if (!this->asUInt16(level_node, "Level", level) || !this->asUInt32(level_node, "Kexp", kexp))
			return 0;
		if (level != km->levels.size() + 1 || (!km->levels.empty() && kexp <= km->levels.back())) {
			this->invalidWarning(level_node, "Levels must be listed in order with increasing Kexp.\n");
			return 0;
		}
		km->levels.push_back(kexp);
	}

	auto parse_item = [this, id](const ryml::NodeRef& item_node, const char* key, const char* section, uint32 entry_id, t_itemid& nameid) -> bool {
		std::string name;

		if (!this->asString(item_node, key, name))
			return false;

		std::shared_ptr<item_data> item = item_db.search_aegisname(name.c_str());

		if (item == nullptr) {
			ShowWarning("Kafra Membership %u: %s %u %s AegisName '%s' does not exist in the item database, skipping.\n", id, section, entry_id, key, name.c_str());
			return false;
		}
		nameid = item->nameid;
		return true;
	};

	const char* grade_keys[][2] = { { "SpecialItem", "SpecialAmount" }, { "PremiumItem", "PremiumAmount" } };

	for (size_t i = 0; i < 2; i++) {
		if (!this->nodeExists(node, grade_keys[i][0]))
			continue;
		if (!parse_item(node, grade_keys[i][0], "Grade", static_cast<uint32>(i + 1), km->grade_item[i].item))
			continue;
		km->grade_item[i].amount = 1;
		if (this->nodeExists(node, grade_keys[i][1]) && !this->asUInt32(node, grade_keys[i][1], km->grade_item[i].amount))
			return 0;
	}

	const char* reward_keys[] = { "BasicRewards", "SpecialRewards", "PremiumRewards" };

	for (size_t i = 0; i < 3; i++) {
		if (!this->nodeExists(node, reward_keys[i]))
			continue;

		for (const ryml::NodeRef& reward_node : node[c4::to_csubstr(reward_keys[i])]) {
			uint16 level;
			s_kafra_membership_item reward;

			if (!this->asUInt16(reward_node, "Level", level))
				return 0;
			if (!parse_item(reward_node, "Item", reward_keys[i], level, reward.item))
				continue;
			reward.amount = 1;
			if (this->nodeExists(reward_node, "Amount") && !this->asUInt32(reward_node, "Amount", reward.amount))
				return 0;
			if (level == 0 || level > km->levels.size()) {
				this->invalidWarning(reward_node["Level"], "Reward level %hu is out of range.\n", level);
				return 0;
			}
			km->rewards[i][level] = reward;
		}
	}

	this->put(id, km);
	return 1;
}

const std::string KafraMembershipShopDatabase::getDefaultLocation() {
	return std::string(db_path) + "/kafra_membership_shop_db.yml";
}

uint64 KafraMembershipShopDatabase::parseBodyNode(const ryml::NodeRef& node) {
	uint32 id;

	if (!this->asUInt32(node, "Id", id))
		return 0;

	auto shop = std::make_shared<s_kafra_membership_shop>();

	shop->id = id;

	if (this->nodeExists(node, "Name") && !this->asString(node, "Name", shop->name))
		return 0;
	if (this->nodeExists(node, "Expire")) {
		std::string value;
		bool ok;

		if (!this->asString(node, "Expire", value))
			return 0;
		shop->expire = kafra_membership_parse_time(value, ok);
		if (!ok) {
			this->invalidWarning(node["Expire"], "Invalid time %s, use YYYY-MM-DD HH:MM.\n", value.c_str());
			return 0;
		}
	}
	if (!this->nodeExists(node, "Items")) {
		this->invalidWarning(node, "Kafra Membership shop %u has no Items.\n", id);
		return 0;
	}

	auto parse_item = [this, id](const ryml::NodeRef& item_node, const char* key, uint32 index, t_itemid& nameid) -> bool {
		std::string name;

		if (!this->asString(item_node, key, name))
			return false;

		std::shared_ptr<item_data> item = item_db.search_aegisname(name.c_str());

		if (item == nullptr) {
			ShowWarning("Kafra Membership shop %u: Index %u %s AegisName '%s' does not exist in the item database, skipping.\n", id, index, key, name.c_str());
			return false;
		}
		nameid = item->nameid;
		return true;
	};

	for (const ryml::NodeRef& item_node : node["Items"]) {
		uint32 index;
		s_kafra_membership_item entry;

		if (!this->asUInt32(item_node, "Index", index) || !this->asUInt32(item_node, "CostAmount", entry.cost_amount))
			return 0;
		if (!parse_item(item_node, "Item", index, entry.item) || !parse_item(item_node, "CostItem", index, entry.cost_item))
			continue;
		entry.amount = 1;
		if (this->nodeExists(item_node, "Amount") && !this->asUInt32(item_node, "Amount", entry.amount))
			return 0;
		shop->items[index] = entry;
	}

	this->put(id, shop);
	return 1;
}

const std::string QuestDatabase::getDefaultLocation() {
	return std::string(db_path) + "/quest_db.yml";
}

/**
 * Reads and parses an entry from the quest_db.
 * @param node: YAML node containing the entry.
 * @return count of successfully parsed rows
 */
uint64 QuestDatabase::parseBodyNode(const ryml::NodeRef& node) {
	uint32 quest_id;

	if (!this->asUInt32(node, "Id", quest_id))
		return 0;

	std::shared_ptr<s_quest_db> quest = this->find(quest_id);
	bool exists = quest != nullptr;

	if (!exists) {
		if (!this->nodesExist(node, { "Title" }))
			return 0;

		quest = std::make_shared<s_quest_db>();
		quest->id = quest_id;
	}

	if (this->nodeExists(node, "Title")) {
		std::string name;

		if (!this->asString(node, "Title", name))
			return 0;

		quest->name = name;
	}

	if (this->nodeExists(node, "TimeLimit")) {
		std::string time;

		if (!this->asString(node, "TimeLimit", time))
			return 0;

		if (time.find("+") != std::string::npos) {
			double timediff = solve_time(const_cast<char *>(time.c_str()));

			if (timediff <= 0) {
				this->invalidWarning(node["TimeLimit"], "Incorrect TimeLimit format %s given, skipping.\n", time.c_str());
				return 0;
			}
			quest->time = static_cast<time_t>(timediff);
		}
		else {// '+' not found, set to specific time
			int32 day, hour, minute, second, week;

			if (split_exact_quest_time(const_cast<char *>(time.c_str()), &week, &day, &hour, &minute, &second) == 0) {
				this->invalidWarning(node["TimeLimit"], "Incorrect TimeLimit format %s given, skipping.\n", time.c_str());
				return 0;
			}
			if (week > 0)
				quest->time = hour * 3600 + minute * 60 + second;
			else
				quest->time = day * 86400 + hour * 3600 + minute * 60 + second;
			quest->time_at = true;
			quest->time_week = week;
		}

	} else {
		if (!exists) {
			quest->time = 0;
			quest->time_at = false;
			quest->time_week = -1;
		}
	}

	if (this->nodeExists(node, "Targets")) {
		const auto& targets = node["Targets"];

		for (const auto& targetNode : targets) {
			if (quest->objectives.size() >= MAX_QUEST_OBJECTIVES) {
				this->invalidWarning(targetNode, "Targets list exceeds the maximum of %d, skipping.\n", MAX_QUEST_OBJECTIVES);
				return 0;
			}

			if (!this->nodeExists(targetNode, "Mob") && !this->nodeExists(targetNode, "Id")) {
				this->invalidWarning(targetNode, "Missing Target 'Mob' or 'Id', skipping.\n");
				return 0;
			}

			std::shared_ptr<s_quest_objective> target;
			std::vector<std::shared_ptr<s_quest_objective>>::iterator it;
			uint16 index = 0, mob_id = 0;

			if (this->nodeExists(targetNode, "Mob")) {

				std::string mob_name;

				if (!this->asString(targetNode, "Mob", mob_name))
					return 0;

				std::shared_ptr<s_mob_db> mob = mobdb_search_aegisname(mob_name.c_str());

				if (!mob) {
					this->invalidWarning(targetNode["Mob"], "Mob %s does not exist, skipping.\n", mob_name.c_str());
					return 0;
				}

				mob_id = mob->id;

				it = std::find_if(quest->objectives.begin(), quest->objectives.end(), [&](std::shared_ptr<s_quest_objective> const &v) {
					return (*v).mob_id == mob_id;
				});
			}
			else {
				if (!this->asUInt16(targetNode, "Id", index)) {
					this->invalidWarning(targetNode, "Missing 'Id', skipping.\n");
					return 0;
				}
				if (index == 0) {
					this->invalidWarning(targetNode["Id"], "'Id' can't be 0, skipping.\n");
					return 0;
				}

				it = std::find_if(quest->objectives.begin(), quest->objectives.end(), [&](std::shared_ptr<s_quest_objective> const &v) {
					return (*v).index == index;
				});
			}

			if (it != quest->objectives.end())
				target = (*it);
			else
				target = nullptr;

			bool targetExists = target != nullptr;

			if (!targetExists) {
				if (!this->nodeExists(targetNode, "Count")) {
					this->invalidWarning(targetNode["Count"], "Targets has no Count value specified, skipping.\n");
					return 0;
				}

				target = std::make_shared<s_quest_objective>();
				target->index = index;
				target->mob_id = mob_id;
				target->min_level = 0;
				target->max_level = 0;
				target->race = RC_ALL;
				target->size = SZ_ALL;
				target->element = ELE_ALL;
				target->mapid = -1;
				target->map_name = "";
			}

			if (!this->nodeExists(targetNode, "Mob")) {
				if (this->nodeExists(targetNode, "MinLevel")) {
					uint16 level;

					if (!this->asUInt16(targetNode, "MinLevel", level))
						return 0;

					target->min_level = level;
				}

				if (this->nodeExists(targetNode, "MaxLevel")) {
					uint16 level;

					if (!this->asUInt16(targetNode, "MaxLevel", level))
						return 0;

					if (target->min_level > level) {
						this->invalidWarning(targetNode["MaxLevel"], "%d's MinLevel is greater than MaxLevel. Defaulting MaxLevel to %d.\n", target->min_level, MAX_LEVEL);
						level = MAX_LEVEL;
					}

					target->max_level = level;
				}

				if (this->nodeExists(targetNode, "Race")) {
					std::string race;

					if (!this->asString(targetNode, "Race", race))
						return 0;

					std::string race_constant = "RC_" + race;
					int64 constant;

					if (!script_get_constant(race_constant.c_str(), &constant)) {
						this->invalidWarning(targetNode["Race"], "Invalid race %s, skipping.\n", race.c_str());
						return 0;
					}

					if (constant < RC_FORMLESS || constant > RC_ALL || constant == RC_PLAYER_HUMAN || constant == RC_PLAYER_DORAM) {
						this->invalidWarning(targetNode["Race"], "Unsupported race %s, skipping.\n", race.c_str());
						return 0;
					}

					target->race = static_cast<e_race>(constant);
				}

				if (this->nodeExists(targetNode, "Size")) {
					std::string size_;

					if (!this->asString(targetNode, "Size", size_))
						return 0;

					std::string size_constant = "Size_" + size_;
					int64 constant;

					if (!script_get_constant(size_constant.c_str(), &constant)) {
						this->invalidWarning(targetNode["Size"], "Invalid size type %s, skipping.\n", size_.c_str());
						return 0;
					}

					if (constant < SZ_SMALL || constant > SZ_ALL) {
						this->invalidWarning(targetNode["Size"], "Unsupported size %s, skipping.\n", size_.c_str());
						return 0;
					}

					target->size = static_cast<e_size>(constant);
				}

				if (this->nodeExists(targetNode, "Element")) {
					std::string element;

					if (!this->asString(targetNode, "Element", element))
						return 0;

					std::string element_constant = "Ele_" + element;
					int64 constant;

					if (!script_get_constant(element_constant.c_str(), &constant)) {
						this->invalidWarning(targetNode["Element"], "Invalid element %s, skipping.\n", element.c_str());
						return 0;
					}

					if (constant < ELE_NEUTRAL || constant > ELE_ALL) {
						this->invalidWarning(targetNode["Element"], "Unsupported element %s, skipping.\n", element.c_str());
						return 0;
					}

					target->element = static_cast<e_element>(constant);
				}

				if (this->nodeExists(targetNode, "Location")) {
					std::string location;

					if (!this->asString(targetNode, "Location", location))
						return 0;

					uint16 mapindex = mapindex_name2idx(location.c_str(), nullptr);

					if (mapindex == 0 && strcmpi(location.c_str(), "All") != 0) {
						this->invalidWarning(targetNode["Location"], "Map \"%s\" not found.\n", location.c_str());
						return 0;
					}

					target->mapid = map_mapindex2mapid(mapindex);
				}

				if (this->nodeExists(targetNode, "MapName")) {
					std::string map_name;

					if (!this->asString(targetNode, "MapName", map_name))
						return 0;

					target->map_name = map_name;
				}

				if (this->nodeExists(targetNode, "MapMobTargets")) {
					const auto& MapMobTargetsNode = targetNode["MapMobTargets"];

					for (const auto& MapMobTargetsIt : MapMobTargetsNode) {
						std::string mob_name;
						c4::from_chars(MapMobTargetsIt.key(), &mob_name);

						std::shared_ptr<s_mob_db> mob = mobdb_search_aegisname(mob_name.c_str());

						if (!mob) {
							this->invalidWarning(MapMobTargetsNode[MapMobTargetsIt.key()], "Mob %s does not exist, skipping.\n", mob_name.c_str());
							continue;
						}

						bool active;

						if (!this->asBool(MapMobTargetsNode, mob_name, active))
							return 0;

						if (!active) {
							util::vector_erase_if_exists(target->mobs_allowed, mob->id);
							continue;
						}

						if (!util::vector_exists( target->mobs_allowed, mob->id ))
							target->mobs_allowed.push_back(mob->id);
					}
				}

				// if max_level is set, min_level is 1
				if (target->min_level == 0 && target->max_level > 0)
					target->min_level = 1;
			}

			if (this->nodeExists(targetNode, "Count")) {
				uint16 count;

				if (!this->asUInt16(targetNode, "Count", count))
					return 0;

				target->count = count;
			}

			quest->objectives.push_back(target);
		}
	}

	if (this->nodeExists(node, "Drops")) {
		const auto& drops = node["Drops"];

		for (const auto& dropNode : drops) {
			uint32 mob_id = 0; // Can be 0 which means all monsters

			if (this->nodeExists(dropNode, "Mob")) {
				std::string mob_name;

				if (!this->asString(dropNode, "Mob", mob_name))
					return 0;

				std::shared_ptr<s_mob_db> mob = mobdb_search_aegisname(mob_name.c_str());

				if (!mob) {
					this->invalidWarning(dropNode["Mob"], "Mob %s does not exist, skipping.\n", mob_name.c_str());
					continue;
				}

				mob_id = mob->id;
			}

			//std::shared_ptr<s_quest_dropitem> target = util::vector_find(quest->dropitem, mob_id);
			std::shared_ptr<s_quest_dropitem> target;
			std::vector<std::shared_ptr<s_quest_dropitem>>::iterator it = std::find_if(quest->dropitem.begin(), quest->dropitem.end(), [&](std::shared_ptr<s_quest_dropitem> const &v) {
				return (*v).mob_id == mob_id;
			});

			if (it != quest->dropitem.end())
				target = (*it);
			else
				target = nullptr;

			bool targetExists = target != nullptr;

			if (!targetExists) {
				if (!this->nodeExists(dropNode, "Item")) {
					this->invalidWarning(dropNode["Item"], "Drops has no Item value specified, skipping.\n");
					continue;
				}

				if (!this->nodeExists(dropNode, "Rate")) {
					this->invalidWarning(dropNode["Rate"], "Drops has no Rate value specified, skipping.\n");
					continue;
				}

				target = std::make_shared<s_quest_dropitem>();
				target->mob_id = mob_id;
			}

			if (this->nodeExists(dropNode, "Item")) {
				std::string item_name;

				if (!this->asString(dropNode, "Item", item_name))
					return 0;

				std::shared_ptr<item_data> item = item_db.search_aegisname( item_name.c_str() );

				if (!item) {
					this->invalidWarning(dropNode["Item"], "Item %s does not exist, skipping.\n", item_name.c_str());
					continue;
				}

				target->nameid = item->nameid;
			}

			if (this->nodeExists(dropNode, "Count")) {
				uint16 count;

				if (!this->asUInt16(dropNode, "Count", count))
					return 0;

				if (!itemdb_isstackable(target->nameid)) {
					this->invalidWarning(dropNode["Count"], "Item %s is not stackable, capping to 1.\n", itemdb_name(target->nameid));
					count = 1;
				}

				target->count = count;
			} else {
				if (!targetExists)
					target->count = 1;
			}

			if (this->nodeExists(dropNode, "Rate")) {
				uint16 rate;

				if (!this->asUInt16(dropNode, "Rate", rate))
					return 0;

				target->rate = rate;
			}

			quest->dropitem.push_back(target);
		}
	}

	if (!exists)
		this->put(quest_id, quest);

	return 1;
}


static int32 split_exact_quest_time(char* modif_p, int32* week, int32* day, int32* hour, int32* minute, int32 *second) {
	int32 w = -1, d = -1, h = -1, mn = -1, s = -1;

	nullpo_retr(0, modif_p);

	while (modif_p[0] != '\0') {
		int32 value = atoi(modif_p);

		if (modif_p[0] == '-' || modif_p[0] == '+')
			modif_p++;
		while (modif_p[0] >= '0' && modif_p[0] <= '9')
			modif_p++;
		if (strncasecmp(modif_p, "SUNDAY", 6) == 0) {
			w = 0;
			modif_p = modif_p + 6;
		} else if (strncasecmp(modif_p, "MONDAY", 6) == 0) {
			w = 1;
			modif_p = modif_p + 6;
		} else if (strncasecmp(modif_p, "TUESDAY", 7) == 0) {
			w = 2;
			modif_p = modif_p + 7;
		} else if (strncasecmp(modif_p, "WEDNESDAY", 9) == 0) {
			w = 3;
			modif_p = modif_p + 9;
		} else if (strncasecmp(modif_p, "THURSDAY", 8) == 0) {
			w = 4;
			modif_p = modif_p + 8;
		} else if (strncasecmp(modif_p, "FRIDAY", 6) == 0) {
			w = 5;
			modif_p = modif_p + 6;
		} else if (strncasecmp(modif_p, "SATURDAY", 8) == 0) {
			w = 6;
			modif_p = modif_p + 8;
		} else if (modif_p[0] == 's') {
			s = value;
			modif_p++;
		} else if (modif_p[0] == 'm' && modif_p[1] == 'n') {
			mn = value;
			modif_p = modif_p + 2;
		} else if (modif_p[0] == 'h') {
			h = value;
			modif_p++;
		} else if (modif_p[0] == 'd' || modif_p[0] == 'j') {
			d = value;
			modif_p++;
		} else if (modif_p[0] != '\0') {
			modif_p++;
		}
	}

	if (h < 0 || h > 23 || mn > 59 || s > 59)	// hour is required
		return 0;

	*week = w;
	*day = max(0,d);
	*hour = h;
	*minute = max(0,mn);
	*second = max(0,s);

	return 1;
}

/**
 * Searches a quest by ID.
 * @param quest_id : ID to lookup
 * @return Quest entry or nullptr on failure
 */
std::shared_ptr<s_quest_db> quest_search(int32 quest_id)
{
	auto quest = quest_db.find(quest_id);

	if (!quest)
		return nullptr;

	return quest;
}

/**
 * Sends quest info to the player on login.
 * @param sd : Player's data
 * @return 0 in case of success, nonzero otherwise (i.e. the player has no quests)
 */
int32 quest_pc_login(map_session_data *sd)
{
	if (!sd->avail_quests)
		return 1;

	clif_quest_send_list(sd);

#if PACKETVER < 20141022
	clif_quest_send_mission(sd);

	//@TODO[Haru]: Is this necessary? Does quest_send_mission not take care of this?
	for (int32 i = 0; i < sd->avail_quests; i++)
		clif_quest_update_objective(sd, &sd->quest_log[i]);
#endif

	return 0;
}

/**
 * Determine a quest's time limit.
 * @param qi: Quest data
 * @return Time limit value
 */
static time_t quest_time(std::shared_ptr<s_quest_db> qi)
{
	if (!qi || qi->time < 0)
		return 0;

	if (!qi->time_at && qi->time > 0)
		return time(nullptr) + qi->time;
	else if (qi->time_at) {
		time_t t = time(nullptr);
		struct tm *lt = localtime(&t);
		uint32 time_today = lt->tm_hour * 3600 + lt->tm_min * 60 + lt->tm_sec;

		int32 day_shift = 0;

		if (time_today >= (qi->time % 86400)) // Carry over to the next day
			day_shift = 1;

		if (qi->time_week > -1) {
			if (qi->time_week < (lt->tm_wday + day_shift))
				day_shift = qi->time_week + 7 - lt->tm_wday;
			else
				day_shift = qi->time_week - lt->tm_wday;
		}
		return static_cast<time_t>(t + (day_shift * 86400) + qi->time - time_today);
	}

	return 0;
}

/**
 * Adds a quest to the player's list.
 * New quest will be added as Q_ACTIVE.
 * @param sd : Player's data
 * @param quest_id : ID of the quest to add.
 * @return 0 in case of success, nonzero otherwise
 */
int32 quest_add(map_session_data *sd, int32 quest_id)
{
	std::shared_ptr<s_quest_db> qi = quest_search(quest_id);

	if (!qi) {
		ShowError("quest_add: quest %d not found in DB.\n", quest_id);
		return -1;
	}

	if (quest_check(sd, quest_id, HAVEQUEST) >= 0) {
		ShowError("quest_add: Character %d already has quest %d.\n", sd->status.char_id, quest_id);
		return -1;
	}

	int32 n = sd->avail_quests; //Insertion point

	sd->num_quests++;
	sd->avail_quests++;
	RECREATE(sd->quest_log, struct quest, sd->num_quests);

	//The character has some completed quests, make room before them so that they will stay at the end of the array
	if (sd->avail_quests != sd->num_quests)
		memmove(&sd->quest_log[n + 1], &sd->quest_log[n], sizeof(struct quest) * (sd->num_quests-sd->avail_quests));

	sd->quest_log[n] = {};
	sd->quest_log[n].quest_id = qi->id;
	sd->quest_log[n].time = (uint32)quest_time(qi);
	sd->quest_log[n].state = Q_ACTIVE;
	sd->save_quest = true;

	clif_quest_add(sd, &sd->quest_log[n]);
	clif_quest_update_objective(sd, &sd->quest_log[n]);

	if( save_settings&CHARSAVE_QUEST )
		chrif_save(sd, CSAVE_NORMAL);

	return 0;
}

/**
 * Replaces a quest in a player's list with another one.
 * @param sd : Player's data
 * @param qid1 : Current quest to replace
 * @param qid2 : New quest to add
 * @return 0 in case of success, nonzero otherwise
 */
int32 quest_change(map_session_data *sd, int32 qid1, int32 qid2)
{
	std::shared_ptr<s_quest_db> qi = quest_search(qid2);

	if (!qi) {
		ShowError("quest_change: quest %d not found in DB.\n", qid2);
		return -1;
	}

	if (quest_check(sd, qid2, HAVEQUEST) >= 0) {
		ShowError("quest_change: Character %d already has quest %d.\n", sd->status.char_id, qid2);
		return -1;
	}

	if (quest_check(sd, qid1, HAVEQUEST) < 0) {
		ShowError("quest_change: Character %d doesn't have quest %d.\n", sd->status.char_id, qid1);
		return -1;
	}

	int32 i;

	ARR_FIND(0, sd->avail_quests, i, sd->quest_log[i].quest_id == qid1);
	if (i == sd->avail_quests) {
		ShowError("quest_change: Character %d has completed quest %d.\n", sd->status.char_id, qid1);
		return -1;
	}

	sd->quest_log[i] = {};
	sd->quest_log[i].quest_id = qi->id;
	sd->quest_log[i].time = (uint32)quest_time(qi);
	sd->quest_log[i].state = Q_ACTIVE;
	sd->save_quest = true;

	clif_quest_delete(sd, qid1);
	clif_quest_add(sd, &sd->quest_log[i]);
	clif_quest_update_objective(sd, &sd->quest_log[i]);

	if( save_settings&CHARSAVE_QUEST )
		chrif_save(sd, CSAVE_NORMAL);

	return 0;
}

/**
 * Removes a quest from a player's list
 * @param sd : Player's data
 * @param quest_id : ID of the quest to remove
 * @return 0 in case of success, nonzero otherwise
 */
int32 quest_delete(map_session_data *sd, int32 quest_id)
{
	int32 i;

	//Search for quest
	ARR_FIND(0, sd->num_quests, i, sd->quest_log[i].quest_id == quest_id);
	if (i == sd->num_quests) {
		ShowError("quest_delete: Character %d doesn't have quest %d.\n", sd->status.char_id, quest_id);
		return -1;
	}

	if (sd->quest_log[i].state != Q_COMPLETE)
		sd->avail_quests--;

	if (i < --sd->num_quests) //Compact the array
		memmove(&sd->quest_log[i], &sd->quest_log[i + 1], sizeof(struct quest) * (sd->num_quests - i));

	if (sd->num_quests == 0) {
		aFree(sd->quest_log);
		sd->quest_log = nullptr;
	} else
		RECREATE(sd->quest_log, struct quest, sd->num_quests);

	sd->save_quest = true;

	clif_quest_delete(sd, quest_id);

	if( save_settings&CHARSAVE_QUEST )
		chrif_save(sd, CSAVE_NORMAL);

	return 0;
}

/**
 * Map iterator subroutine to update quest objectives for a party after killing a monster.
 * @see map_foreachinrange
 * @param ap : Argument list, expecting:
 *   int32 Party ID
 *   int32 Mob ID
 *   int32 Mob Level
 *   int32 Mob Race
 *   int32 Mob Size
 *   int32 Mob Element
 */
int32 quest_update_objective_sub(block_list *bl, va_list ap)
{
	nullpo_ret(bl);

	map_session_data *sd = BL_CAST(BL_PC, bl);

	nullpo_ret(sd);

	const int32 party_id = va_arg(ap, int32);
	mob_data* md = va_arg(ap, mob_data*);
	const int32 killer_id = va_arg(ap, int32);
	if( sd->status.party_id != party_id )
		return 0;
	if( sd->status.char_id != killer_id )
		kafra_membership_update_hunt(sd, md, false);
	if( !sd->avail_quests )
		return 0;

	quest_update_objective(sd, md);

	return 1;
}

/**
 * Updates the quest objectives for a character after killing a monster, including the handling of quest-granted drops.
 * @param sd: Character's data
 * @param mob_id: Monster ID
 * @param mob_level: Monster Level
 * @param mob_race: Monster Race
 * @param mob_size: Monster Size
 * @param mob_element: Monster Element
 */
void quest_update_objective(map_session_data *sd, mob_data* md)
{
	nullpo_retv(sd);

	for (int32 i = 0; i < sd->avail_quests; i++) {
		if (sd->quest_log[i].state == Q_COMPLETE) // Skip complete quests
			continue;

		std::shared_ptr<s_quest_db> qi = quest_search(sd->quest_log[i].quest_id);
		if (!qi)
			continue;

		// Process quest objectives
		uint8 total_check = 7; // Must pass all checks

		for (int32 j = 0; j < qi->objectives.size(); j++) {
			uint8 objective_check = 0;

			if (qi->objectives[j]->mob_id == md->mob_id)
				objective_check = total_check;
			else if (qi->objectives[j]->mob_id == 0) {
				if (qi->objectives[j]->min_level == 0 || qi->objectives[j]->min_level <= md->level)
					objective_check++;
				if (qi->objectives[j]->max_level == 0 || qi->objectives[j]->max_level >= md->level)
					objective_check++;
				if (qi->objectives[j]->race == RC_ALL || qi->objectives[j]->race == md->status.race)
					objective_check++;
				if (qi->objectives[j]->size == SZ_ALL || qi->objectives[j]->size == md->status.size)
					objective_check++;
				if (qi->objectives[j]->element == ELE_ALL || qi->objectives[j]->element == md->status.def_ele)
					objective_check++;
				if (qi->objectives[j]->mapid < 0)
					objective_check++;
				else if (qi->objectives[j]->mapid == sd->m)
					objective_check++;
				else {
					struct map_data *mapdata = map_getmapdata(sd->m);

					if (mapdata->instance_id && mapdata->instance_src_map == qi->objectives[j]->mapid)
						objective_check++;
				}
				if (qi->objectives[j]->mobs_allowed.empty() || util::vector_exists( qi->objectives[j]->mobs_allowed, md->mob_id ))
					objective_check++;
			}

			if (objective_check == total_check && sd->quest_log[i].count[j] < qi->objectives[j]->count)  {
				sd->quest_log[i].count[j]++;
				sd->save_quest = true;
				clif_quest_update_objective(sd, &sd->quest_log[i]);
			}
		}

		// Process quest-granted extra drop bonuses
		for (const auto &it : qi->dropitem) {
			if (it->mob_id != 0 && it->mob_id != md->mob_id)
				continue;
			if (it->rate < 10000 && !rnd_chance<uint16>(it->rate, 10000))
				continue; // TODO: Should this be affected by server rates?
			if (!item_db.exists(it->nameid))
				continue;

			struct item entry = {};

			entry.nameid = it->nameid;
			entry.identify = itemdb_isidentified(it->nameid);
			entry.amount = it->count;
//#ifdef BOUND_ITEMS
//			entry.bound = it->bound;
//#endif
//			if (it.isGUID)
//				item.unique_id = pc_generate_unique_id(sd);
			
			e_additem_result result;

			if ((result = pc_additem(sd, &entry, 1, LOG_TYPE_QUEST)) != ADDITEM_SUCCESS) // Failed to obtain the item
				clif_additem(sd, 0, 0, result);
//			else if (it.isAnnounced || item_db.find(it.nameid)->flag.broadcast)
//				intif_broadcast_obtain_special_item(sd, it.nameid, it.mob_id, ITEMOBTAIN_TYPE_MONSTER_ITEM);
		}
	}
	pc_show_questinfo(sd);
}

/**
 * Updates a quest's state.
 * Only status of active and inactive quests can be updated. Completed quests can't (for now).
 * @param sd : Character's data
 * @param quest_id : Quest ID to update
 * @param qs : New quest state
 * @return 0 in case of success, nonzero otherwise
 * @author [Inkfish]
 */
int32 quest_update_status(map_session_data *sd, int32 quest_id, e_quest_state status)
{
	int32 i;
	nullpo_ret(sd);

	ARR_FIND(0, sd->avail_quests, i, sd->quest_log[i].quest_id == quest_id);
	if (i == sd->avail_quests) {
		ShowError("quest_update_status: Character %d doesn't have quest %d.\n", sd->status.char_id, quest_id);
		return -1;
	}
	if (status >= Q_COMPLETE)
		kafra_membership_update_event(sd, KMD_QUESTCLEAR_ID, static_cast<uint32>(quest_id));

	sd->quest_log[i].state = status;
	sd->save_quest = true;

	if (status < Q_COMPLETE) {
		clif_quest_update_status(sd, quest_id, status == Q_ACTIVE ? true : false);
		return 0;
	}

	// The quest is complete, so it needs to be moved to the completed quests block at the end of the array.
	if (i < (--sd->avail_quests)) {
		struct quest tmp_quest;

		memcpy(&tmp_quest, &sd->quest_log[i], sizeof(struct quest));
		memcpy(&sd->quest_log[i], &sd->quest_log[sd->avail_quests], sizeof(struct quest));
		memcpy(&sd->quest_log[sd->avail_quests], &tmp_quest, sizeof(struct quest));
	}

	clif_quest_delete(sd, quest_id);

	if (save_settings&CHARSAVE_QUEST)
		chrif_save(sd, CSAVE_NORMAL);

	return 0;
}

/**
 * Queries quest information for a character.
 * @param sd : Character's data
 * @param quest_id : Quest ID
 * @param type : Check type
 * @return -1 if the quest was not found, otherwise it depends on the type:
 *   HAVEQUEST: The quest's state
 *   PLAYTIME:  2 if the quest's timeout has expired
 *              1 if the quest was completed
 *              0 otherwise
 *   HUNTING:   2 if the quest has not been marked as completed yet, and its objectives have been fulfilled
 *              1 if the quest's timeout has expired
 *              0 otherwise
 */
int32 quest_check( const map_session_data* sd, int32 quest_id, e_quest_check_type type )
{
	int32 i;

	ARR_FIND(0, sd->num_quests, i, sd->quest_log[i].quest_id == quest_id);
	if (i == sd->num_quests)
		return -1;

	switch (type) {
		case HAVEQUEST:
			if (sd->quest_log[i].state == Q_INACTIVE) // Player has the quest but it's in the inactive state; send it as Q_ACTIVE.
				return 1;
			return sd->quest_log[i].state;
		case PLAYTIME:
			return (sd->quest_log[i].time < (uint32)time(nullptr) ? 2 : sd->quest_log[i].state == Q_COMPLETE ? 1 : 0);
		case HUNTING:
			if (sd->quest_log[i].state == Q_INACTIVE || sd->quest_log[i].state == Q_ACTIVE) {
				int32 j;
				std::shared_ptr<s_quest_db> qi = quest_search(sd->quest_log[i].quest_id);

				ARR_FIND(0, qi->objectives.size(), j, sd->quest_log[i].count[j] < qi->objectives[j]->count);
				if (j == qi->objectives.size())
					return 2;
				if (sd->quest_log[i].time < (uint32)time(nullptr))
					return 1;
			}
			return 0;
		default:
			ShowError("quest_check_quest: Unknown parameter %d",type);
			break;
	}

	return -1;
}

/**
 * Map iterator to ensures a player has no invalid quest log entries.
 * Any entries that are no longer in the db are removed.
 * @see map_foreachpc
 * @param sd : Character's data
 * @param ap : Ignored
 */
static int32 quest_reload_check_sub(map_session_data *sd, va_list ap)
{
	nullpo_ret(sd);

	int32 i, j = 0;

	for (i = 0; i < sd->num_quests; i++) {
		std::shared_ptr<s_quest_db> qi = quest_search(sd->quest_log[i].quest_id);

		if (!qi) { //Remove no longer existing entries
			if (sd->quest_log[i].state != Q_COMPLETE) //And inform the client if necessary
				clif_quest_delete(sd, sd->quest_log[i].quest_id);
			continue;
		}

		if (i != j) {
			//Move entries if there's a gap to fill
			memcpy(&sd->quest_log[j], &sd->quest_log[i], sizeof(struct quest));
		}

		j++;
	}

	sd->num_quests = j;
	ARR_FIND(0, sd->num_quests, i, sd->quest_log[i].state == Q_COMPLETE);
	sd->avail_quests = i;

	return 1;
}

bool QuestDatabase::reload() {
	if (!TypesafeYamlDatabase::reload())
		return false;

	// Update quest data for players, to ensure no entries about removed quests are left over.
	map_foreachpc(&quest_reload_check_sub);
	return true;
}

QuestDatabase quest_db;
KafraMembershipMissionDatabase kafra_membership_mission_db;

KafraMembershipDatabase kafra_membership_db;
KafraMembershipShopDatabase kafra_membership_shop_db;

struct s_kafra_membership_slot {
	uint32 mission_id = 0;
	uint8 state = 0;
	uint32 reroll = 0;
	std::vector<uint32> progress;
};

struct s_kafra_membership_state {
	uint32 char_id = 0;
	uint32 membership_id = 0;
	uint32 kexp = 0;
	uint32 weekly_kexp = 0;
	int64 weekly_key = -1;
	int64 daily_key = -1;
	bool premium = false;
	bool special = false;
	uint16 claimed[3] = {};
	std::vector<s_kafra_membership_slot> slots[3];
	bool dirty = false;
};

enum e_kafra_membership_mission_state : uint8 {
	KMS_WAIT = 0,
	KMS_PROGRESS,
	KMS_COMPLETE,
	KMS_REWARDED,
};

static std::unordered_map<uint64, std::shared_ptr<s_kafra_membership_state>> kafra_membership_cache;

static int64 kafra_membership_day_key(const s_kafra_membership& km, time_t now) {
	const int64 shifted = static_cast<int64>(now) + 9 * 3600 - km.reset_hour * 3600;

	return shifted >= 0 ? shifted / 86400 : (shifted - 86399) / 86400;
}

static int64 kafra_membership_week_key(const s_kafra_membership& km, time_t now) {
	const int64 day = kafra_membership_day_key(km, now);

	return day - (((day + 4 - km.reset_weekday) % 7) + 7) % 7;
}

static uint16 kafra_membership_level(const s_kafra_membership& km, uint32 kexp) {
	return static_cast<uint16>(std::upper_bound(km.levels.begin(), km.levels.end(), kexp) - km.levels.begin());
}

static bool kafra_membership_save(s_kafra_membership_state& st) {
	if (Sql_Query(mmysql_handle,
		"REPLACE INTO `kafra_membership_status` (`char_id`,`membership_id`,`kexp`,`weekly_kexp`,`weekly_key`,`daily_key`,`premium`,`special`,`claimed_basic`,`claimed_premium`,`claimed_special`) VALUES (%u,%u,%u,%u,%" PRId64 ",%" PRId64 ",%d,%d,%u,%u,%u)",
		st.char_id, st.membership_id, st.kexp, st.weekly_kexp, st.weekly_key, st.daily_key, st.premium ? 1 : 0, st.special ? 1 : 0,
		st.claimed[0], st.claimed[2], st.claimed[1]) != SQL_SUCCESS) {
		Sql_ShowDebug(mmysql_handle);
		return false;
	}
	if (Sql_Query(mmysql_handle, "DELETE FROM `kafra_membership_slot` WHERE `char_id`=%u AND `membership_id`=%u", st.char_id, st.membership_id) != SQL_SUCCESS) {
		Sql_ShowDebug(mmysql_handle);
		return false;
	}

	std::string query = "INSERT INTO `kafra_membership_slot` (`char_id`,`membership_id`,`group_id`,`slot`,`mission_id`,`state`,`reroll`,`progress`) VALUES ";
	bool first = true;

	for (uint8 group = 0; group < 3; group++) {
		for (size_t slot = 0; slot < st.slots[group].size(); slot++) {
			const s_kafra_membership_slot& entry = st.slots[group][slot];
			std::string progress;

			for (size_t i = 0; i < entry.progress.size(); i++) {
				if (i > 0)
					progress += ",";
				progress += std::to_string(entry.progress[i]);
			}
			if (!first)
				query += ",";
			first = false;
			query += "(" + std::to_string(st.char_id) + "," + std::to_string(st.membership_id) + "," + std::to_string(group) + "," +
				std::to_string(slot) + "," + std::to_string(entry.mission_id) + "," + std::to_string(entry.state) + "," +
				std::to_string(entry.reroll) + ",'" + progress + "')";
		}
	}
	if (!first && Sql_QueryStr(mmysql_handle, query.c_str()) != SQL_SUCCESS) {
		Sql_ShowDebug(mmysql_handle);
		return false;
	}
	st.dirty = false;
	return true;
}

static std::shared_ptr<s_kafra_membership_state> kafra_membership_load(map_session_data* sd, uint32 membership_id) {
	const uint64 key = (static_cast<uint64>(sd->status.char_id) << 32) | membership_id;
	auto it = kafra_membership_cache.find(key);

	if (it != kafra_membership_cache.end())
		return it->second;

	auto st = std::make_shared<s_kafra_membership_state>();
	char* data;

	st->char_id = sd->status.char_id;
	st->membership_id = membership_id;

	if (Sql_Query(mmysql_handle,
		"SELECT `kexp`,`weekly_kexp`,`weekly_key`,`daily_key`,`premium`,`special`,`claimed_basic`,`claimed_premium`,`claimed_special` FROM `kafra_membership_status` WHERE `char_id`=%u AND `membership_id`=%u",
		st->char_id, membership_id) != SQL_SUCCESS) {
		Sql_ShowDebug(mmysql_handle);
		return nullptr;
	}
	if (Sql_NextRow(mmysql_handle) == SQL_SUCCESS) {
		Sql_GetData(mmysql_handle, 0, &data, nullptr); st->kexp = strtoul(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 1, &data, nullptr); st->weekly_kexp = strtoul(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 2, &data, nullptr); st->weekly_key = strtoll(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 3, &data, nullptr); st->daily_key = strtoll(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 4, &data, nullptr); st->premium = atoi(data) != 0;
		Sql_GetData(mmysql_handle, 5, &data, nullptr); st->special = atoi(data) != 0;
		Sql_GetData(mmysql_handle, 6, &data, nullptr); st->claimed[0] = static_cast<uint16>(atoi(data));
		Sql_GetData(mmysql_handle, 7, &data, nullptr); st->claimed[2] = static_cast<uint16>(atoi(data));
		Sql_GetData(mmysql_handle, 8, &data, nullptr); st->claimed[1] = static_cast<uint16>(atoi(data));
	}
	Sql_FreeResult(mmysql_handle);

	if (Sql_Query(mmysql_handle,
		"SELECT `group_id`,`mission_id`,`state`,`reroll`,`progress` FROM `kafra_membership_slot` WHERE `char_id`=%u AND `membership_id`=%u ORDER BY `group_id`,`slot`",
		st->char_id, membership_id) != SQL_SUCCESS) {
		Sql_ShowDebug(mmysql_handle);
		return nullptr;
	}
	while (Sql_NextRow(mmysql_handle) == SQL_SUCCESS) {
		s_kafra_membership_slot entry;
		uint32 group;

		Sql_GetData(mmysql_handle, 0, &data, nullptr); group = strtoul(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 1, &data, nullptr); entry.mission_id = strtoul(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 2, &data, nullptr); entry.state = static_cast<uint8>(atoi(data));
		Sql_GetData(mmysql_handle, 3, &data, nullptr); entry.reroll = strtoul(data, nullptr, 10);
		Sql_GetData(mmysql_handle, 4, &data, nullptr);
		for (char* p = data; p != nullptr && *p != '\0';) {
			entry.progress.push_back(strtoul(p, &p, 10));
			if (*p == ',')
				p++;
			else
				break;
		}
		if (group > 2)
			continue;

		auto mission = kafra_membership_mission_db.find(entry.mission_id);

		if (mission == nullptr)
			continue;
		entry.progress.resize(mission->conditions.size(), 0);
		st->slots[group].push_back(entry);
	}
	Sql_FreeResult(mmysql_handle);

	kafra_membership_cache[key] = st;
	return st;
}

static void kafra_membership_assign(const s_kafra_membership& km, s_kafra_membership_state& st, uint8 group) {
	const s_kafra_membership_group& info = km.groups[group];
	std::vector<uint32> pool = info.missions;

	st.slots[group].clear();
	for (uint16 i = 0; i < info.count && !pool.empty(); i++) {
		const size_t pick = rnd_value<size_t>(0, pool.size() - 1);
		auto mission = kafra_membership_mission_db.find(pool[pick]);
		s_kafra_membership_slot entry;

		entry.mission_id = pool[pick];
		entry.state = info.auto_accept ? KMS_PROGRESS : KMS_WAIT;
		entry.progress.resize(mission->conditions.size(), 0);
		st.slots[group].push_back(entry);
		pool.erase(pool.begin() + pick);
	}
	st.dirty = true;
}

static std::shared_ptr<s_kafra_membership_state> kafra_membership_get(map_session_data* sd, const s_kafra_membership& km) {
	auto st = kafra_membership_load(sd, km.id);

	if (st == nullptr)
		return nullptr;

	const time_t now = time(nullptr);
	const int64 day = kafra_membership_day_key(km, now);
	const int64 week = kafra_membership_week_key(km, now);

	if (st->daily_key != day) {
		kafra_membership_assign(km, *st, 0);
		st->daily_key = day;
	}
	if (st->weekly_key != week) {
		kafra_membership_assign(km, *st, 1);
		st->weekly_kexp = 0;
		st->weekly_key = week;
	}
	if (st->slots[2].empty() && !km.groups[2].missions.empty())
		kafra_membership_assign(km, *st, 2);
	return st;
}

static TIMER_FUNC(kafra_membership_flush_timer) {
	for (auto it = kafra_membership_cache.begin(); it != kafra_membership_cache.end();) {
		if (it->second->dirty)
			kafra_membership_save(*it->second);
		if (!it->second->dirty && map_charid2sd(it->second->char_id) == nullptr)
			it = kafra_membership_cache.erase(it);
		else
			++it;
	}
	return 0;
}

static bool kafra_membership_slot_complete(const s_kafra_membership_mission& mission, const s_kafra_membership_slot& entry) {
	size_t done = 0;

	for (size_t i = 0; i < mission.conditions.size(); i++) {
		if (entry.progress[i] >= mission.conditions[i].goal)
			done++;
	}
	return done >= (mission.complete_count > 0 ? std::min<size_t>(mission.complete_count, mission.conditions.size()) : mission.conditions.size());
}

static bool kafra_membership_is_id_type(uint8 type) {
	switch (type) {
		case KMD_HUNT_ID:
		case KMD_REFINED_ITEMID:
		case KMD_PERFECT_ENCHANT_ID:
		case KMD_PICKUPITEM_ID:
		case KMD_QUESTITEM_ID:
		case KMD_TAMING_ID:
		case KMD_QUESTCLEAR_ID:
		case KMD_CONSUME_ITEMID:
			return true;
	}
	return false;
}

static bool kafra_membership_match(const s_kafra_membership_detail& detail, std::initializer_list<s_kafra_membership_fact> facts) {
	for (const s_kafra_membership_fact& fact : facts) {
		if (fact.type != detail.type)
			continue;
		if (detail.type == KMD_MEET_NPC || detail.type == KMD_HUNT_MAP) {
			if (fact.text != nullptr && strcmpi(fact.text, detail.text.c_str()) == 0)
				return true;
			continue;
		}
		if (kafra_membership_is_id_type(detail.type) && detail.value == 0)
			return true;
		switch (detail.op) {
			case 1: if (fact.value == detail.value) return true; break;
			case 2: if (fact.value > detail.value) return true; break;
			case 3: if (fact.value < detail.value) return true; break;
			case 4: if (fact.value >= detail.value) return true; break;
			case 5: if (fact.value <= detail.value) return true; break;
		}
	}
	return false;
}

void kafra_membership_event(map_session_data* sd, std::initializer_list<s_kafra_membership_fact> facts, uint32 amount, bool owner) {
	if (sd == nullptr || amount == 0)
		return;

	const time_t now = time(nullptr);

	for (const auto& pair : kafra_membership_db) {
		const s_kafra_membership& km = *pair.second;

		if (now < km.begin || now >= km.reward_period || sd->status.base_level < km.unlock_level)
			continue;

		auto st = kafra_membership_get(sd, km);

		if (st == nullptr)
			continue;

		for (uint8 group = 0; group < 3; group++) {
			for (s_kafra_membership_slot& entry : st->slots[group]) {
				if (entry.state != KMS_PROGRESS)
					continue;

				auto mission = kafra_membership_mission_db.find(entry.mission_id);

				if (mission == nullptr)
					continue;

				bool changed = false;

				for (size_t i = 0; i < mission->conditions.size(); i++) {
					const s_kafra_membership_condition& condition = mission->conditions[i];

					if ((!owner && !condition.party) || entry.progress[i] >= condition.goal)
						continue;

					bool matched = !condition.any;

					for (const s_kafra_membership_detail& detail : condition.details) {
						const bool hit = kafra_membership_match(detail, facts);

						if (condition.any && hit) {
							matched = true;
							break;
						}
						if (!condition.any && !hit) {
							matched = false;
							break;
						}
					}
					if (!matched)
						continue;
					entry.progress[i] = static_cast<uint32>(std::min<uint64>(condition.goal, static_cast<uint64>(entry.progress[i]) + amount));
					changed = true;
				}
				if (!changed)
					continue;
				st->dirty = true;
				if (kafra_membership_slot_complete(*mission, entry)) {
					entry.state = KMS_COMPLETE;
					kafra_membership_save(*st);
				}
			}
		}
	}
}

void kafra_membership_update_event(map_session_data* sd, uint8 type, uint32 target, uint32 amount) {
	kafra_membership_event(sd, { { type, static_cast<int64>(target), nullptr } }, amount);
}

void kafra_membership_update_hunt(map_session_data* sd, mob_data* md, bool killer) {
	if (sd == nullptr || md == nullptr)
		return;

	map_data* mapdata = map_getmapdata(md->m);

	kafra_membership_event(sd, {
		{ KMD_HUNT_ID, md->mob_id, nullptr },
		{ KMD_HUNT_PROPERTY, md->status.def_ele, nullptr },
		{ KMD_HUNT_LEVEL, md->level, nullptr },
		{ KMD_HUNT_SCALE, md->status.size, nullptr },
		{ KMD_HUNT_RACE, md->status.race, nullptr },
		{ KMD_HUNT_MAP, 0, mapdata != nullptr ? mapdata->name : nullptr },
	}, 1, killer);
}

void kafra_membership_update_npc(map_session_data* sd, const char* map_name, const char* npc_name) {
	if (sd == nullptr || map_name == nullptr || npc_name == nullptr)
		return;

	std::string text = std::string(map_name) + "," + npc_name;

	kafra_membership_event(sd, { { KMD_MEET_NPC, 0, text.c_str() } });
}

static void kafra_membership_send_status(map_session_data* sd, const s_kafra_membership& km, const s_kafra_membership_state& st, bool update) {
	const int32 fd = sd->fd;

	if (!session_isActive(fd))
		return;

	const uint16 level = kafra_membership_level(km, st.kexp);
	const uint32 base = level > 0 ? km.levels[level - 1] : 0;

	WFIFOHEAD(fd, 48);
	memset(WFIFOP(fd, 0), 0, 48);
	WFIFOW(fd, 0) = 0x0c89;
	WFIFOL(fd, 2) = km.id;
	WFIFOL(fd, 6) = st.kexp - base;
	WFIFOL(fd, 10) = level;
	WFIFOB(fd, 14) = st.special ? 1 : 0;
	WFIFOB(fd, 15) = st.premium ? 1 : 0;
	WFIFOL(fd, 16) = st.claimed[0];
	WFIFOL(fd, 20) = st.claimed[1];
	WFIFOL(fd, 24) = st.claimed[2];
	WFIFOL(fd, 28) = st.weekly_kexp;
	WFIFOL(fd, 40) = update ? 1 : 0;
	WFIFOSET(fd, 48);
}

static void kafra_membership_send_missions(map_session_data* sd, const s_kafra_membership& km, const s_kafra_membership_state& st) {
	const int32 fd = sd->fd;

	if (!session_isActive(fd))
		return;

	uint32 missions = 0, conditions = 0;

	for (uint8 group = 0; group < 3; group++) {
		for (const s_kafra_membership_slot& entry : st.slots[group]) {
			missions++;
			conditions += static_cast<uint32>(entry.progress.size());
		}
	}

	const int32 len = 20 + missions * 28 + conditions * 16;
	int32 pos = 20;

	WFIFOHEAD(fd, len);
	memset(WFIFOP(fd, 0), 0, len);
	WFIFOW(fd, 0) = 0x0c90;
	WFIFOW(fd, 2) = len;
	WFIFOL(fd, 8) = km.id;
	WFIFOL(fd, 12) = missions;
	WFIFOL(fd, 16) = conditions;
	for (uint8 group = 0; group < 3; group++) {
		for (size_t slot = 0; slot < st.slots[group].size(); slot++) {
			const s_kafra_membership_slot& entry = st.slots[group][slot];

			WFIFOL(fd, pos) = entry.mission_id;
			WFIFOL(fd, pos + 4) = group;
			WFIFOL(fd, pos + 8) = entry.state;
			WFIFOL(fd, pos + 12) = static_cast<uint32>(slot);
			WFIFOL(fd, pos + 16) = entry.reroll;
			pos += 28;
		}
	}
	for (uint8 group = 0; group < 3; group++) {
		for (const s_kafra_membership_slot& entry : st.slots[group]) {
			auto mission = kafra_membership_mission_db.find(entry.mission_id);

			for (size_t i = 0; i < entry.progress.size(); i++) {
				const bool done = mission != nullptr && entry.progress[i] >= mission->conditions[i].goal;

				WFIFOL(fd, pos) = entry.mission_id;
				WFIFOL(fd, pos + 4) = mission != nullptr ? mission->conditions[i].id : 0;
				WFIFOL(fd, pos + 8) = done ? 1 : 0;
				WFIFOL(fd, pos + 12) = entry.progress[i];
				pos += 16;
			}
		}
	}
	WFIFOSET(fd, len);
}

static void kafra_membership_send_levelup(map_session_data* sd, uint32 membership_id, uint16 level) {
	const int32 fd = sd->fd;

	if (!session_isActive(fd))
		return;

	WFIFOHEAD(fd, 10);
	WFIFOW(fd, 0) = 0x0c8e;
	WFIFOL(fd, 2) = membership_id;
	WFIFOL(fd, 6) = level;
	WFIFOSET(fd, 10);
}

static void kafra_membership_send_action(map_session_data* sd, uint32 membership_id, uint32 mission_id, uint32 group, uint32 slot, uint16 action, bool success) {
	const int32 fd = sd->fd;

	if (!session_isActive(fd))
		return;

	WFIFOHEAD(fd, 30);
	memset(WFIFOP(fd, 0), 0, 30);
	WFIFOW(fd, 0) = 0x0c92;
	WFIFOL(fd, 6) = membership_id;
	WFIFOL(fd, 10) = mission_id;
	WFIFOL(fd, 14) = group;
	WFIFOL(fd, 18) = slot;
	WFIFOW(fd, 22) = action;
	WFIFOW(fd, 24) = success ? 1 : 0;
	WFIFOSET(fd, 30);
}

static void kafra_membership_send_result(map_session_data* sd, uint16 cmd, int32 len, std::initializer_list<uint32> values) {
	const int32 fd = sd->fd;

	if (!session_isActive(fd))
		return;

	int32 pos = 2;

	WFIFOHEAD(fd, len);
	memset(WFIFOP(fd, 0), 0, len);
	WFIFOW(fd, 0) = cmd;
	for (uint32 value : values) {
		WFIFOL(fd, pos) = value;
		pos += 4;
	}
	WFIFOSET(fd, len);
}

static uint32 kafra_membership_count_item(map_session_data* sd, t_itemid nameid) {
	uint32 count = 0;

	for (int16 i = 0; i < MAX_INVENTORY; i++) {
		if (sd->inventory.u.items_inventory[i].nameid == nameid)
			count += sd->inventory.u.items_inventory[i].amount;
	}
	return count;
}

static void kafra_membership_delete_item(map_session_data* sd, t_itemid nameid, uint32 amount, e_log_pick_type log_type) {
	for (int16 i = 0; i < MAX_INVENTORY && amount > 0; i++) {
		if (sd->inventory.u.items_inventory[i].nameid != nameid)
			continue;

		const uint32 del = std::min<uint32>(amount, sd->inventory.u.items_inventory[i].amount);

		if (pc_delitem(sd, i, del, 0, 0, log_type) == 0)
			amount -= del;
	}
}

static bool kafra_membership_can_get(map_session_data* sd, t_itemid nameid, uint32 amount) {
	std::shared_ptr<item_data> id = item_db.find(nameid);

	if (id == nullptr || amount == 0 || amount > MAX_AMOUNT)
		return false;
	if (static_cast<uint64>(sd->weight) + static_cast<uint64>(id->weight) * amount > static_cast<uint64>(sd->max_weight))
		return false;
	if (itemdb_isstackable2(id.get()))
		return pc_checkadditem(sd, nameid, amount) != CHKADDITEM_OVERAMOUNT && (pc_search_inventory(sd, nameid) >= 0 || pc_inventoryblank(sd) > 0);
	return pc_inventoryblank(sd) >= amount;
}

static bool kafra_membership_give(map_session_data* sd, t_itemid nameid, uint32 amount, e_log_pick_type log_type) {
	std::shared_ptr<item_data> id = item_db.find(nameid);

	if (id == nullptr)
		return false;

	item it = {};

	it.nameid = nameid;
	it.identify = 1;
	if (itemdb_isstackable2(id.get()))
		return pc_additem(sd, &it, amount, log_type) == ADDITEM_SUCCESS;
	for (uint32 i = 0; i < amount; i++) {
		if (pc_additem(sd, &it, 1, log_type) != ADDITEM_SUCCESS)
			return false;
	}
	return true;
}

void kafra_membership_open(map_session_data* sd, uint32 membership_id) {
	auto km = kafra_membership_db.find(membership_id);

	if (km == nullptr)
		return;

	auto st = kafra_membership_get(sd, *km);

	if (st == nullptr)
		return;
	if (st->dirty)
		kafra_membership_save(*st);
	kafra_membership_send_status(sd, *km, *st, false);
}

void kafra_membership_send_missions(map_session_data* sd, uint32 membership_id) {
	auto km = kafra_membership_db.find(membership_id);

	if (km == nullptr)
		return;

	auto st = kafra_membership_get(sd, *km);

	if (st == nullptr)
		return;
	kafra_membership_send_missions(sd, *km, *st);
}

void kafra_membership_buy_grade(map_session_data* sd, uint32 membership_id, uint32 grade) {
	auto km = kafra_membership_db.find(membership_id);
	bool success = false;

	if (km != nullptr && (grade == 1 || grade == 2) && time(nullptr) < km->expire && sd->status.base_level >= km->unlock_level) {
		auto st = kafra_membership_get(sd, *km);

		if (st == nullptr)
			return;

		const s_kafra_membership_item& cost = km->grade_item[grade - 1];
		bool& flag = grade == 1 ? st->special : st->premium;

		if (!flag && cost.item != 0 && kafra_membership_count_item(sd, cost.item) >= cost.amount) {
			kafra_membership_delete_item(sd, cost.item, cost.amount, LOG_TYPE_OTHER);
			flag = true;
			kafra_membership_save(*st);
			success = true;
		}
		kafra_membership_send_result(sd, 0x0c8b, 14, { membership_id, grade, success ? 1u : 0u });
		if (success)
			kafra_membership_send_status(sd, *km, *st, true);
		return;
	}
	kafra_membership_send_result(sd, 0x0c8b, 14, { membership_id, grade, 0 });
}

void kafra_membership_claim_reward(map_session_data* sd, uint32 membership_id, uint32 track, bool all) {
	auto km = kafra_membership_db.find(membership_id);

	if (km == nullptr || track > 2) {
		kafra_membership_send_result(sd, 0x0c8d, 18, { membership_id, track, 0, 0 });
		return;
	}

	auto st = kafra_membership_get(sd, *km);

	if (st == nullptr)
		return;

	const uint16 level = kafra_membership_level(*km, st->kexp);
	bool success = false;

	if (time(nullptr) < km->expire && (track == 0 || (track == 1 && st->special) || (track == 2 && st->premium))) {
		uint16 claimed = st->claimed[track];

		while (claimed < level) {
			const uint16 next = claimed + 1;
			auto it = km->rewards[track].find(next);

			if (it != km->rewards[track].end()) {
				if (!kafra_membership_can_get(sd, it->second.item, it->second.amount)) {
					clif_msg_color(*sd, MSI_CANT_GET_ITEM_BECAUSE_WEIGHT, color_table[COLOR_RED]);
					break;
				}
				if (!kafra_membership_give(sd, it->second.item, it->second.amount, LOG_TYPE_QUEST))
					break;
				claimed = next;
				success = true;
				if (!all)
					break;
			} else
				claimed = next;
		}
		if (claimed != st->claimed[track]) {
			st->claimed[track] = claimed;
			kafra_membership_save(*st);
			success = true;
		}
	}
	kafra_membership_send_result(sd, 0x0c8d, 18, { membership_id, track, st->claimed[track], success ? 1u : 0u });
}

void kafra_membership_mission_action(map_session_data* sd, uint32 membership_id, uint32 mission_id, uint32 group, uint32 slot, uint16 action) {
	auto km = kafra_membership_db.find(membership_id);
	std::shared_ptr<s_kafra_membership_state> st = nullptr;
	const time_t now = time(nullptr);

	if (km != nullptr && group <= 2 && now >= km->begin && now < km->reward_period && sd->status.base_level >= km->unlock_level)
		st = kafra_membership_get(sd, *km);
	if (st == nullptr || slot >= st->slots[group].size() || st->slots[group][slot].mission_id != mission_id) {
		kafra_membership_send_action(sd, membership_id, mission_id, group, slot, action, false);
		return;
	}

	s_kafra_membership_slot& entry = st->slots[group][slot];
	auto mission = kafra_membership_mission_db.find(entry.mission_id);
	bool success = false;
	uint16 level_before = kafra_membership_level(*km, st->kexp);

	switch (action) {
		case 1:
			if (entry.state == KMS_WAIT) {
				entry.state = KMS_PROGRESS;
				success = true;
			}
			break;
		case 2:
			if (entry.state == KMS_COMPLETE && mission != nullptr) {
				uint32 add = mission->kexp;

				if (km->weekly_limit > 0)
					add = std::min<uint32>(add, km->weekly_limit > st->weekly_kexp ? km->weekly_limit - st->weekly_kexp : 0);
				if (!km->levels.empty())
					add = std::min<uint32>(add, km->levels.back() > st->kexp ? km->levels.back() - st->kexp : 0);
				st->kexp += add;
				st->weekly_kexp += add;
				entry.state = KMS_REWARDED;
				success = true;
			}
			break;
		case 3:
			if (group == 0 && entry.state <= KMS_PROGRESS) {
				std::vector<uint32> pool;

				for (uint32 id : km->groups[group].missions) {
					bool used = false;

					for (const s_kafra_membership_slot& other : st->slots[group]) {
						if (other.mission_id == id) {
							used = true;
							break;
						}
					}
					if (!used)
						pool.push_back(id);
				}

				const uint32 cost = km->reroll_cost.empty() ? 0 : km->reroll_cost[std::min<size_t>(entry.reroll, km->reroll_cost.size() - 1)];

				if (pool.empty() || entry.reroll >= km->reroll_cost.size())
					break;
				if (cost > 0 && pc_payzeny(sd, cost, LOG_TYPE_OTHER) != 0)
					break;

				auto next = kafra_membership_mission_db.find(pool[rnd_value<size_t>(0, pool.size() - 1)]);

				entry.mission_id = next->id;
				entry.progress.assign(next->conditions.size(), 0);
				entry.reroll++;
				mission_id = entry.mission_id;
				success = true;
			}
			break;
	}

	if (success)
		kafra_membership_save(*st);
	kafra_membership_send_action(sd, membership_id, mission_id, group, slot, action, success);
	if (!success)
		return;
	if (action == 2) {
		const uint16 level_after = kafra_membership_level(*km, st->kexp);

		if (level_after > level_before)
			kafra_membership_send_levelup(sd, membership_id, level_after);
		kafra_membership_send_status(sd, *km, *st, true);
	} else if (action == 3)
		kafra_membership_send_missions(sd, *km, *st);
}

void kafra_membership_shop_buy(map_session_data* sd, uint32 tab_id, uint32 shop_id, uint32 index, t_itemid nameid) {
	auto shop = kafra_membership_shop_db.find(shop_id);
	bool success = false;
	const uint32 amount = 1;

	if (shop == nullptr)
		ShowWarning("kafra_membership_shop_buy: Kafra Membership shop %u does not exist (char %d).\n", shop_id, sd->status.char_id);
	else if (shop->expire == 0 || time(nullptr) < shop->expire) {
		auto it = shop->items.find(index);

		if (it == shop->items.end())
			ShowWarning("kafra_membership_shop_buy: Kafra Membership shop %u has no index %u (char %d).\n", shop_id, index, sd->status.char_id);
		else {
			const s_kafra_membership_item& entry = it->second;

			if (entry.item != nameid)
				ShowWarning("kafra_membership_shop_buy: Kafra Membership shop %u index %u is item %u on the server but %u on the client.\n", shop_id, index, entry.item, nameid);

			const uint64 cost = static_cast<uint64>(entry.cost_amount) * amount;
			const uint64 get = static_cast<uint64>(entry.amount) * amount;

			if (get <= MAX_AMOUNT && kafra_membership_count_item(sd, entry.cost_item) >= cost) {
				if (!kafra_membership_can_get(sd, entry.item, static_cast<uint32>(get)))
					clif_msg_color(*sd, MSI_CANT_GET_ITEM_BECAUSE_WEIGHT, color_table[COLOR_RED]);
				else {
					kafra_membership_delete_item(sd, entry.cost_item, static_cast<uint32>(cost), LOG_TYPE_OTHER);
					success = kafra_membership_give(sd, entry.item, static_cast<uint32>(get), LOG_TYPE_OTHER);
				}
			}
		}
	}
	kafra_membership_send_result(sd, 0x0c94, 10, { shop_id, success ? 1u : 0u });
}

/**
 * Initializes the quest interface.
 */
void do_init_quest(void)
{
	quest_db.load();
	kafra_membership_mission_db.load();
	kafra_membership_db.load();
	kafra_membership_shop_db.load();
	add_timer_func_list(kafra_membership_flush_timer, "kafra_membership_flush_timer");
	add_timer_interval(gettick() + 60000, kafra_membership_flush_timer, 0, 0, 60000);
}

/**
 * Finalizes the quest interface before shutdown.
 */
void do_final_quest(void)
{
	for (auto& pair : kafra_membership_cache) {
		if (pair.second->dirty)
			kafra_membership_save(*pair.second);
	}
	kafra_membership_cache.clear();
	quest_db.clear();
	kafra_membership_mission_db.clear();
	kafra_membership_db.clear();
	kafra_membership_shop_db.clear();
}
