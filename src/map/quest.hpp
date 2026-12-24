// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef QUEST_HPP
#define QUEST_HPP

#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include <common/cbasetypes.hpp>
#include <common/database.hpp>
#include <common/strlib.hpp>

#include "map.hpp"

class map_session_data;
enum e_size : uint8;

struct s_quest_dropitem {
	t_itemid nameid;
	uint16 count;
	uint16 rate;
	uint16 mob_id;
	//uint8 bound;
	//bool isAnnounced;
	//bool isGUID;
};

struct s_quest_objective {
	uint16 index;
	uint16 mob_id;
	uint16 count;
	uint16 min_level, max_level;
	e_race race;
	e_size size;
	e_element element;
	int16 mapid;
	std::string map_name;
	std::vector<uint16> mobs_allowed;
};

struct s_quest_db {
	int32 id;
	time_t time;
	bool time_at;
	int32 time_week;
	std::vector<std::shared_ptr<s_quest_objective>> objectives;
	std::vector<std::shared_ptr<s_quest_dropitem>> dropitem;
	std::string name;
};

// Questlog check types
enum e_quest_check_type : uint8 {
	HAVEQUEST, ///< Query the state of the given quest
	PLAYTIME,  ///< Check if the given quest has been completed or has yet to expire
	HUNTING,   ///< Check if the given hunting quest's requirements have been met
};

class QuestDatabase : public TypesafeYamlDatabase<uint32, s_quest_db> {
public:
	QuestDatabase() : TypesafeYamlDatabase("QUEST_DB", 3, 1) {

	}

	const std::string getDefaultLocation() override;
	uint64 parseBodyNode(const ryml::NodeRef& node) override;

	// Additional
	bool reload();
};

extern QuestDatabase quest_db;

enum e_kafra_membership_detail : uint8 {
	KMD_NONE = 0,
	KMD_HUNT_ID = 2,
	KMD_HUNT_PROPERTY = 3,
	KMD_HUNT_LEVEL = 4,
	KMD_HUNT_SCALE = 5,
	KMD_HUNT_RACE = 6,
	KMD_HUNT_MAP = 7,
	KMD_REFINED_ITEMID = 8,
	KMD_REFINED_ISSUCCESS = 13,
	KMD_PERFECT_ENCHANT_ID = 16,
	KMD_PICKUPITEM_ID = 18,
	KMD_QUESTITEM_ID = 19,
	KMD_MEET_NPC = 20,
	KMD_TAMING_ID = 21,
	KMD_TAMING_ISSUCCESS = 22,
	KMD_QUESTCLEAR_ID = 23,
	KMD_CONSUME_ITEMID = 25,
	KMD_MAX = 27,
};

struct s_kafra_membership_detail {
	uint8 type = KMD_NONE;
	uint8 op = 1;
	int64 value = 0;
	std::string text;
};

struct s_kafra_membership_condition {
	uint32 id = 0;
	uint32 goal = 0;
	bool party = false;
	bool any = true;
	std::vector<s_kafra_membership_detail> details;
};

struct s_kafra_membership_mission {
	uint32 id = 0;
	std::string name;
	uint32 kexp = 0;
	uint32 complete_count = 0;
	bool progress_sum = false;
	std::vector<s_kafra_membership_condition> conditions;
};

class KafraMembershipMissionDatabase : public TypesafeYamlDatabase<uint32, s_kafra_membership_mission> {
public:
	KafraMembershipMissionDatabase() : TypesafeYamlDatabase("KAFRA_MEMBERSHIP_MISSION_DB", 1) {}
	const std::string getDefaultLocation() override;
	uint64 parseBodyNode(const ryml::NodeRef& node) override;
};

struct s_kafra_membership_item {
	t_itemid item = 0;
	uint32 amount = 0;
	t_itemid cost_item = 0;
	uint32 cost_amount = 0;
};

struct s_kafra_membership_group {
	uint16 count = 0;
	bool auto_accept = false;
	std::vector<uint32> missions;
};

struct s_kafra_membership {
	uint32 id = 0;
	std::string name;
	uint16 unlock_level = 1;
	uint32 weekly_limit = 0;
	time_t begin = 0;
	time_t reward_period = 0;
	time_t expire = 0;
	uint8 reset_hour = 10;
	uint8 reset_weekday = 3;
	s_kafra_membership_group groups[3];
	std::vector<uint32> reroll_cost;
	std::vector<uint32> levels;
	s_kafra_membership_item grade_item[2];
	std::map<uint16, s_kafra_membership_item> rewards[3];
};

class KafraMembershipDatabase : public TypesafeYamlDatabase<uint32, s_kafra_membership> {
public:
	KafraMembershipDatabase() : TypesafeYamlDatabase("KAFRA_MEMBERSHIP_DB", 1) {}
	const std::string getDefaultLocation() override;
	uint64 parseBodyNode(const ryml::NodeRef& node) override;
};

struct s_kafra_membership_shop {
	uint32 id = 0;
	std::string name;
	time_t expire = 0;
	std::map<uint32, s_kafra_membership_item> items;
};

class KafraMembershipShopDatabase : public TypesafeYamlDatabase<uint32, s_kafra_membership_shop> {
public:
	KafraMembershipShopDatabase() : TypesafeYamlDatabase("KAFRA_MEMBERSHIP_SHOP_DB", 1) {}
	const std::string getDefaultLocation() override;
	uint64 parseBodyNode(const ryml::NodeRef& node) override;
};

struct s_kafra_membership_fact {
	uint8 type;
	int64 value;
	const char* text;
};

extern KafraMembershipMissionDatabase kafra_membership_mission_db;
extern KafraMembershipDatabase kafra_membership_db;
extern KafraMembershipShopDatabase kafra_membership_shop_db;
void kafra_membership_event(map_session_data* sd, std::initializer_list<s_kafra_membership_fact> facts, uint32 amount = 1, bool owner = true);
void kafra_membership_update_event(map_session_data* sd, uint8 type, uint32 target, uint32 amount = 1);
void kafra_membership_update_hunt(map_session_data* sd, mob_data* md, bool killer = true);
void kafra_membership_update_npc(map_session_data* sd, const char* map_name, const char* npc_name);
void kafra_membership_open(map_session_data* sd, uint32 membership_id);
void kafra_membership_send_missions(map_session_data* sd, uint32 membership_id);
void kafra_membership_buy_grade(map_session_data* sd, uint32 membership_id, uint32 grade);
void kafra_membership_claim_reward(map_session_data* sd, uint32 membership_id, uint32 track, bool all);
void kafra_membership_mission_action(map_session_data* sd, uint32 membership_id, uint32 mission_id, uint32 group, uint32 slot, uint16 action);
void kafra_membership_shop_buy(map_session_data* sd, uint32 tab_id, uint32 shop_id, uint32 index, t_itemid nameid);

int32 quest_pc_login(map_session_data *sd);

int32 quest_add(map_session_data *sd, int32 quest_id);
int32 quest_delete(map_session_data *sd, int32 quest_id);
int32 quest_change(map_session_data *sd, int32 qid1, int32 qid2);
int32 quest_update_objective_sub(block_list *bl, va_list ap);
void quest_update_objective(map_session_data *sd, mob_data* md);
int32 quest_update_status(map_session_data *sd, int32 quest_id, e_quest_state status);
int32 quest_check( const map_session_data* sd, int32 quest_id, e_quest_check_type type );

std::shared_ptr<s_quest_db> quest_search(int32 quest_id);

void do_init_quest(void);
void do_final_quest(void);

#endif /* QUEST_HPP */
