// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "int_party.hpp"

#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <common/cbasetypes.hpp>
#include <common/malloc.hpp>
#include <common/mmo.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/sql.hpp>
#include <common/strlib.hpp>
#include <common/utilities.hpp>

#include "char.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"

using namespace rathena;

struct party_data {
	struct party party;
	uint32 min_lv, max_lv;
	int32 family; //Is this party a family? if so, this holds the child id.
	unsigned char size; //Total size of party.
};

// int32 party_id -> struct party_data*
static std::unordered_map<int32, std::shared_ptr<struct party_data>> party_db;

// Requests of parties that have to wait for a thread
static InterWaitingList party_waiting;

int32 mapif_party_broken(int32 party_id,int32 flag);
int32 party_check_empty( std::shared_ptr<struct party_data> p );
int32 mapif_parse_PartyLeave(int32 fd, int32 party_id, uint32 account_id, uint32 char_id, char *name, enum e_party_member_withdraw type);
int32 party_check_exp_share( std::shared_ptr<struct party_data> p );
int32 mapif_party_optionchanged(int32 fd,struct party *p, uint32 account_id, int32 flag);
int32 party_check_family_share( std::shared_ptr<struct party_data> p );

//Updates party's level range and unsets even share if broken.
static int32 int_party_check_lv( std::shared_ptr<struct party_data> p ){
	int32 i;
	uint32 lv;
	p->min_lv = UINT_MAX;
	p->max_lv = 0;
	for(i=0;i<MAX_PARTY;i++){
		/**
		 * - If not online (doesn't affect exp range)
		 **/
		if (!p->party.member[i].online)
			continue;

		lv=p->party.member[i].lv;
		if (lv < p->min_lv) p->min_lv = lv;
		if (lv > p->max_lv) p->max_lv = lv;
	}

	if (p->party.exp && !party_check_exp_share(p)) {
		p->party.exp = 0;
		mapif_party_optionchanged(0, &p->party, 0, 0);
		return 0;
	}
	return 1;
}
/// Returns the child if all members of the party belong to the same family. It is only possible with 2 or 3 members.
/// Runs in a thread
static int32 int_party_family( Sql* handle, const struct party& party ){
	const struct party_member* member = party.member;
	int32 size = 0;

	for( const struct party_member& m : party.member ){
		if( m.lv ){
			size++;
		}
	}

	if( size == 2 && ( char_child( handle, member[0].char_id, member[1].char_id ) || char_child( handle, member[1].char_id, member[0].char_id ) ) ){
		//Child should be able to share with either of their parents  [RoM]
		if( member[0].class_&0x2000 ) //first slot is the child?
			return member[0].char_id;
		else
			return member[1].char_id;
	}else if( size == 3 ){
		//Check Family State.
		return char_family( handle, member[0].char_id, member[1].char_id, member[2].char_id );
	}

	return 0;
}

//Calculates the state of a party.
/// @param family: Result of int_party_family
void int_party_calc_state( std::shared_ptr<struct party_data> p, int32 family ){
	int32 i;
	p->min_lv = UINT_MAX;
	p->max_lv = 0;
	p->party.count =
	p->size = 0;

	//Check party size
	for(i=0;i<MAX_PARTY;i++){
		if (!p->party.member[i].lv) 
			continue;
		p->size++;
		if(p->party.member[i].online)
			p->party.count++;
	}
	p->family = family;

	//max/min levels.
	for(i=0;i<MAX_PARTY;i++){
		uint32 lv=p->party.member[i].lv;
		if (!lv) 
			continue;
		if (p->party.member[i].online) {
			if( lv < p->min_lv ) p->min_lv=lv;
			if( p->max_lv < lv ) p->max_lv=lv;
		}
	}

	if (p->party.exp && !party_check_exp_share(p)) {
		p->party.exp = 0; //Set off even share.
		mapif_party_optionchanged(0, &p->party, 0, 0);
	}
	return;
}

// Save party to mysql
/// Runs in a thread
static bool party_tosql( Sql* handle, struct party* p, int32 flag, int32 index ){
	// 'party' ('party_id','name','exp','item','leader_id','leader_char')
	char esc_name[NAME_LENGTH*2+1];// escaped party name
	int32 party_id;
	bool success = true;

	party_id = p->party_id;

#ifdef NOISY
	ShowInfo("Save party request (" CL_BOLD "%d" CL_RESET " - %s).\n", party_id, p->name);
#endif
	Sql_EscapeStringLen(handle, esc_name, p->name, strnlen(p->name, NAME_LENGTH));

	if( flag & PS_BREAK )
	{// Break the party
		// we'll skip name-checking and just reset everyone with the same party id [celest]
		if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `party_id`='0' WHERE `party_id`='%d'", schema_config.char_db, party_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
		if( SQL_ERROR == Sql_Query(handle, "DELETE FROM `%s` WHERE `party_id`='%d'", schema_config.party_db, party_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
		return success;
	}

	if( flag & PS_CREATE )
	{// Create party
		if( SQL_ERROR == Sql_Query(handle, "INSERT INTO `%s` "
			"(`name`, `exp`, `item`, `leader_id`, `leader_char`) "
			"VALUES ('%s', '%d', '%d', '%d', '%d')",
			schema_config.party_db, esc_name, p->exp, p->item, p->member[index].account_id, p->member[index].char_id) )
		{
			Sql_ShowDebug(handle);
			return false;
		}
		party_id = p->party_id = (int32)Sql_LastInsertId(handle);
	}

	if( flag & PS_BASIC )
	{// Update party info.
		if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `name`='%s', `exp`='%d', `item`='%d' WHERE `party_id`='%d'",
			schema_config.party_db, esc_name, p->exp, p->item, party_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
	}

	if( flag & PS_LEADER )
	{// Update leader
		if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s`  SET `leader_id`='%d', `leader_char`='%d' WHERE `party_id`='%d'",
			schema_config.party_db, p->member[index].account_id, p->member[index].char_id, party_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
	}

	if( flag & PS_ADDMEMBER )
	{// Add one party member.
		if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `party_id`='%d' WHERE `account_id`='%d' AND `char_id`='%d'",
			schema_config.char_db, party_id, p->member[index].account_id, p->member[index].char_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
	}

	if( flag & PS_DELMEMBER )
	{// Remove one party member.
		if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `party_id`='0' WHERE `party_id`='%d' AND `account_id`='%d' AND `char_id`='%d'",
			schema_config.char_db, party_id, p->member[index].account_id, p->member[index].char_id) ){
			Sql_ShowDebug(handle);
			success = false;
		}
	}

	if( charserv_config.save_log )
		ShowInfo("Party Saved (%d - %s)\n", party_id, p->name);
	return success;
}

/// Saves a party in a thread
static void inter_party_tosql( struct party* p, int32 flag, int32 index ){
	if( p == nullptr || p->party_id == 0 )
		return;

	int32 party_id = p->party_id;

	SqlThreads::save_func save = [party = *p, flag, index]( Sql* handle ){
		struct party copy = party;

		return party_tosql( handle, &copy, flag, index );
	};

	if( flag & PS_BREAK ){
		//Remove from memory
		party_db.erase( party_id );
	}

	if( flag & ( PS_BREAK|PS_ADDMEMBER|PS_DELMEMBER ) ){
		// It changes characters, so it has to keep the order with their saves
		char_save_run_after_all( party_id, std::move( save ) );
	}else{
		char_save_run( party_id, std::move( save ) );
	}
}

// Read party from mysql
/// Runs in a thread
/// @param found: Whether the party exists
/// @return false if there was an error
static bool party_fromsql( Sql* handle, int32 party_id, struct party_data* p, bool& found ){
	int32 leader_id = 0;
	int32 leader_char = 0;
	struct party_member* m;
	char* data;
	size_t len;
	int32 i;

#ifdef NOISY
	ShowInfo("Load party request (" CL_BOLD "%d" CL_RESET ")\n", party_id);
#endif
	*p = {};
	found = false;

	if( SQL_ERROR == Sql_Query(handle, "SELECT `party_id`, `name`,`exp`,`item`, `leader_id`, `leader_char` FROM `%s` WHERE `party_id`='%d'", schema_config.party_db, party_id) )
	{
		Sql_ShowDebug(handle);
		return false;
	}

	if( SQL_SUCCESS != Sql_NextRow(handle) ){
		Sql_FreeResult(handle);
		return true;
	}

	p->party.party_id = party_id;
	Sql_GetData(handle, 1, &data, &len); memcpy(p->party.name, data, zmin(len, NAME_LENGTH));
	Sql_GetData(handle, 2, &data, nullptr); p->party.exp = (atoi(data) ? 1 : 0);
	Sql_GetData(handle, 3, &data, nullptr); p->party.item = atoi(data);
	Sql_GetData(handle, 4, &data, nullptr); leader_id = atoi(data);
	Sql_GetData(handle, 5, &data, nullptr); leader_char = atoi(data);
	Sql_FreeResult(handle);

	// Load members
	if( SQL_ERROR == Sql_Query(handle, "SELECT `account_id`,`char_id`,`name`,`base_level`,`last_map`,`online`,`class` FROM `%s` WHERE `party_id`='%d'", schema_config.char_db, party_id) )
	{
		Sql_ShowDebug(handle);
		return false;
	}
	for( i = 0; i < MAX_PARTY && SQL_SUCCESS == Sql_NextRow(handle); ++i )
	{
		m = &p->party.member[i];
		Sql_GetData(handle, 0, &data, nullptr); m->account_id = atoi(data);
		Sql_GetData(handle, 1, &data, nullptr); m->char_id = atoi(data);
		Sql_GetData(handle, 2, &data, &len); memcpy(m->name, data, zmin(len, NAME_LENGTH));
		Sql_GetData(handle, 3, &data, nullptr); m->lv = atoi(data);
		Sql_GetData(handle, 4, &data, &len); memcpy(m->map, data, zmin(len, sizeof(m->map)));
		Sql_GetData(handle, 5, &data, nullptr); m->online = (atoi(data) ? 1 : 0);
		Sql_GetData(handle, 6, &data, nullptr); m->class_ = atoi(data);
		m->leader = (m->account_id == leader_id && m->char_id == leader_char ? 1 : 0);
	}
	Sql_FreeResult(handle);

	if( charserv_config.save_log )
		ShowInfo("Party loaded (%d - %s).\n", party_id, p->party.name);

	p->family = int_party_family( handle, p->party );
	found = true;

	return true;
}

/// Returns a party that was loaded with inter_party_load or nullptr if it does not exist
static std::shared_ptr<struct party_data> inter_party_find( int32 party_id ){
	return util::umap_find( party_db, party_id );
}

/// Loads a party if it is not in memory yet
/// @param request: Is called at once or after the party was loaded
static void inter_party_load( int32 party_id, std::function<void()> request ){
	if( party_waiting.is_busy( party_id ) ){
		party_waiting.add( party_id, [party_id, request = std::move( request )](){
			inter_party_load( party_id, request );
		} );
		return;
	}

	if( party_id <= 0 || inter_party_find( party_id ) != nullptr ){
		request();
		return;
	}

	std::shared_ptr<struct party_data> p = std::make_shared<struct party_data>();
	std::shared_ptr<bool> found = std::make_shared<bool>( false );

	party_waiting.start( party_id );

	char_save_run( party_id, [p, found, party_id]( Sql* handle ){
		return party_fromsql( handle, party_id, p.get(), *found );
	}, [p, found, party_id, request = std::move( request )]( bool success ){
		if( success && *found ){
			//init state
			int_party_calc_state( p, p->family );

			party_db[party_id] = p;
		}

		party_waiting.finish( party_id, request );
	} );
}

/// Calculates the state of a party. If it could be a family, this is checked in a thread and other requests of the party have to wait.
/// @param done: Is called afterwards
static void int_party_update_state( std::shared_ptr<struct party_data> p, std::function<void()> done ){
	int32 size = 0;

	for( const struct party_member& member : p->party.member ){
		if( member.lv ){
			size++;
		}
	}

	if( size != 2 && size != 3 ){
		int_party_calc_state( p, 0 );
		done();
		return;
	}

	int32 party_id = p->party.party_id;
	std::shared_ptr<int32> family = std::make_shared<int32>( 0 );

	party_waiting.start( party_id );

	char_save_run( party_id, [family, party = p->party]( Sql* handle ){
		*family = int_party_family( handle, party );

		return true;
	}, [family, p, party_id, done = std::move( done )]( bool success ){
		int_party_calc_state( p, *family );
		party_waiting.finish( party_id, done );
	} );
}

int32 inter_party_sql_init(void)
{
	// Remove parties with no members on startup from party_db. [Skotlex]
	if (charserv_config.clear_parties) {
		ShowStatus("Cleaning party table...\n");
		if (SQL_ERROR == Sql_Query(sql_handle, "DELETE FROM `%s` USING `%s` LEFT JOIN `%s` ON `%s`.leader_id =`%s`.account_id AND `%s`.leader_char = `%s`.char_id WHERE `%s`.account_id IS NULL",
								   schema_config.party_db, schema_config.party_db, schema_config.char_db, schema_config.party_db, schema_config.char_db, schema_config.party_db, schema_config.char_db, schema_config.char_db))
			Sql_ShowDebug(sql_handle);
	}

	return 0;
}

void inter_party_sql_final(void)
{
	party_db.clear();
}

/// Returns whether there is a party with this name
/// Runs in a thread
static bool party_name_exists( Sql* handle, const char* str, bool& exists ){
	char esc_name[NAME_LENGTH*2+1];

	Sql_EscapeStringLen(handle, esc_name, str, safestrnlen(str, NAME_LENGTH));
	if( SQL_ERROR == Sql_Query(handle, "SELECT `party_id` FROM `%s` WHERE `name`='%s'", schema_config.party_db, esc_name) ){
		Sql_ShowDebug(handle);
		return false;
	}

	exists = Sql_NumRows( handle ) > 0;
	Sql_FreeResult(handle);

	return true;
}

int32 party_check_family_share( std::shared_ptr<struct party_data> p ){
	int32 i;
	const char* map = nullptr;
	if (!p->family)
		return 0;
	for (i = 0; i < MAX_PARTY; i++) {
		if (p->party.member[i].char_id == p->family) {
			map = p->party.member[i].map;
			break;
		}
	}

	if( map == nullptr ){
		return 0;
	}

	for (i = 0; i < MAX_PARTY; i++) {
		struct party_member * mem = &(p->party.member[i]);
		if (mem->lv == 0)
			continue;
		if (p->family == mem->char_id) {
			continue;
		}
		if (mem->online == 0) {
			//everyone should be online to share
			return 0;
		}
		if( strncmp( mem->map, map, sizeof( mem->map ) ) != 0 ){
			//everyone should be on the same map
			return 0;
		}
		if (mem->lv < 70) {
			//parents must both be above 70
			return 0;
		}
	}
	return 1;
}

// Returns whether this party can keep having exp share or not.
int32 party_check_exp_share( std::shared_ptr<struct party_data> p ){
	return (p->party.count < 2 || p->max_lv - p->min_lv <= party_share_level || party_check_family_share(p));
}

// Is there any member in the party?
int32 party_check_empty( std::shared_ptr<struct party_data> p ){
	int32 i;

	if( p == nullptr || p->party.party_id == 0 ){
		return 1;
	}

	for(i=0;i<MAX_PARTY && !p->party.member[i].account_id;i++);
	if (i < MAX_PARTY) return 0;
	// If there is no member, then break the party
	mapif_party_broken(p->party.party_id,0);
	inter_party_tosql(&p->party, PS_BREAK, 0);
	return 1;
}

//-------------------------------------------------------------------
// Communication to the map server


// Create a party whether or not
int32 mapif_party_created(int32 fd,uint32 account_id,uint32 char_id,struct party *p)
{
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return 0;

	WFIFOHEAD(fd, 39);
	WFIFOW(fd,0)=0x3820;
	WFIFOL(fd,2)=account_id;
	WFIFOL(fd,6)=char_id;
	if(p!=nullptr){
		WFIFOB(fd,10)=0;
		WFIFOL(fd,11)=p->party_id;
		memcpy(WFIFOP(fd,15),p->name,NAME_LENGTH);
		ShowInfo("int_party: Party created (%d - %s)\n",p->party_id,p->name);
	}else{
		WFIFOB(fd,10)=1;
		WFIFOL(fd,11)=0;
		memset(WFIFOP(fd,15),0,NAME_LENGTH);
	}
	WFIFOSET(fd,39);

	return 0;
}

//Party information not found
void mapif_party_noinfo(int32 fd, int32 party_id, uint32 char_id)
{
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd, 12);
	WFIFOW(fd,0) = 0x3821;
	WFIFOW(fd,2) = 12;
	WFIFOL(fd,4) = char_id;
	WFIFOL(fd,8) = party_id;
	WFIFOSET(fd,12);
	ShowWarning("int_party: info not found (party_id=%d char_id=%d)\n", party_id, char_id);
}

//Digest party information
void mapif_party_info(int32 fd, struct party* p, uint32 char_id)
{
	unsigned char buf[8 + sizeof(struct party)];
	WBUFW(buf,0) = 0x3821;
	WBUFW(buf,2) = 8 + sizeof(struct party);
	WBUFL(buf,4) = char_id;
	memcpy(WBUFP(buf,8), p, sizeof(struct party));

	if(fd<0)
		chmapif_sendall(buf,WBUFW(buf,2));
	else
		chmapif_send(fd,buf,WBUFW(buf,2));
}

//Whether or not additional party members
int32 mapif_party_memberadded(int32 fd, int32 party_id, uint32 account_id, uint32 char_id, int32 flag) {
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return 0;

	WFIFOHEAD(fd, 15);
	WFIFOW(fd,0) = 0x3822;
	WFIFOL(fd,2) = party_id;
	WFIFOL(fd,6) = account_id;
	WFIFOL(fd,10) = char_id;
	WFIFOB(fd,14) = flag;
	WFIFOSET(fd,15);

	return 0;
}

// Party setting change notification
int32 mapif_party_optionchanged(int32 fd,struct party *p,uint32 account_id,int32 flag)
{
	unsigned char buf[16];
	WBUFW(buf,0)=0x3823;
	WBUFL(buf,2)=p->party_id;
	WBUFL(buf,6)=account_id;
	WBUFW(buf,10)=p->exp;
	WBUFW(buf,12)=p->item;
	WBUFB(buf,14)=flag;
	if(flag==0)
		chmapif_sendall(buf,15);
	else
		chmapif_send(fd,buf,15);
	return 0;
}

//Withdrawal notification party
int32 mapif_party_withdraw(int32 party_id, uint32 account_id, uint32 char_id, char *name, enum e_party_member_withdraw type) {
	unsigned char buf[15+NAME_LENGTH];

	WBUFW(buf,0) = 0x3824;
	WBUFL(buf,2) = party_id;
	WBUFL(buf,6) = account_id;
	WBUFL(buf,10) = char_id;
	memcpy(WBUFP(buf,14), name, NAME_LENGTH);
	WBUFB(buf,14+NAME_LENGTH) = type;
	chmapif_sendall(buf,15+NAME_LENGTH);
	return 0;
}

//Party map update notification
int32 mapif_party_membermoved(struct party *p,int32 idx)
{
	unsigned char buf[17+MAP_NAME_LENGTH_EXT];

	WBUFW(buf,0) = 0x3825;
	WBUFL(buf,2) = p->party_id;
	WBUFL(buf,6) = p->member[idx].account_id;
	WBUFL(buf,10) = p->member[idx].char_id;
	WBUFB(buf,14) = p->member[idx].online;
	WBUFW(buf,15) = p->member[idx].lv;
	safestrncpy( WBUFCP( buf, 17 ), p->member[idx].map, sizeof( p->member[idx].map ) );

	chmapif_sendall( buf, sizeof( buf ) );

	return 0;
}

//Dissolution party notification
int32 mapif_party_broken(int32 party_id,int32 flag)
{
	unsigned char buf[16];
	WBUFW(buf,0)=0x3826;
	WBUFL(buf,2)=party_id;
	WBUFB(buf,6)=flag;
	chmapif_sendall(buf,7);
	//printf("int_party: broken %d\n",party_id);
	return 0;
}

//Remarks in the party
int32 mapif_party_message(int32 party_id,uint32 account_id,char *mes,int32 len, int32 sfd)
{
	unsigned char buf[512];
	WBUFW(buf,0)=0x3827;
	WBUFW(buf,2)=len+12;
	WBUFL(buf,4)=party_id;
	WBUFL(buf,8)=account_id;
	memcpy(WBUFP(buf,12),mes,len);
	chmapif_sendallwos(sfd, buf,len+12);
	return 0;
}

//-------------------------------------------------------------------
// Communication from the map server


// Create Party
int32 mapif_parse_CreateParty(int32 fd, char *name, int32 item, int32 item2, struct party_member *leader)
{
	// Check Authorised letters/symbols in the name of the character
	if (charserv_config.char_config.char_name_option == 1) { // only letters/symbols in char_name_letters are authorised
		for( int32 i = 0; i < NAME_LENGTH && name[i]; i++ ){
			if (strchr(charserv_config.char_config.char_name_letters, name[i]) == nullptr) {
				if( name[i] == '"' ) { /* client-special-char */
					normalize_name(name,"\"");
					mapif_parse_CreateParty(fd,name,item,item2,leader);
					return 0;
				}
				mapif_party_created(fd,leader->account_id,leader->char_id,nullptr);
				return 0;
			}
		}
	} else if (charserv_config.char_config.char_name_option == 2) { // letters/symbols in char_name_letters are forbidden
		for( int32 i = 0; i < NAME_LENGTH && name[i]; i++ ){
			if (strchr(charserv_config.char_config.char_name_letters, name[i]) != nullptr) {
				mapif_party_created(fd,leader->account_id,leader->char_id,nullptr);
				return 0;
			}
		}
	}

	std::shared_ptr<struct party_data> p = std::make_shared<struct party_data>();

	safestrncpy(p->party.name,name,NAME_LENGTH);
	p->party.exp=0;
	p->party.item=(item?1:0)|(item2?2:0);

	memcpy(&p->party.member[0], leader, sizeof(struct party_member));
	p->party.member[0].leader=1;
	p->party.member[0].online=1;

	std::shared_ptr<bool> exists = std::make_shared<bool>( false );

	// It changes the leader, so it has to keep the order with the saves of the character
	char_save_run_after_all( leader->account_id, [p, exists]( Sql* handle ){
		if( !party_name_exists( handle, p->party.name, *exists ) ){
			return false;
		}

		if( *exists ){
			return true;
		}

		p->party.party_id=-1;//New party.

		return party_tosql( handle, &p->party, PS_CREATE|PS_ADDMEMBER, 0 );
	}, [p, exists, fd]( bool success ){
		const struct party_member& member = p->party.member[0];

		if( success && !*exists ){
			//Add party to db
			int_party_calc_state( p, 0 );
			party_db[p->party.party_id] = p;
			mapif_party_info(fd, &p->party, 0);
			mapif_party_created(fd,member.account_id,member.char_id,&p->party);
		}else{
			// Failed to create party.
			mapif_party_created(fd,member.account_id,member.char_id,nullptr);
		}
	} );

	return 0;
}

// Party information request
void mapif_parse_PartyInfo(int32 fd, int32 party_id, uint32 char_id)
{
	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if( p != nullptr ){
		mapif_party_info(fd, &p->party, char_id);
	}else{
		mapif_party_noinfo(fd, party_id, char_id);
	}
}

// Add a player to party request
int32 mapif_parse_PartyAddMember(int32 fd, int32 party_id, struct party_member *member)
{
	int32 i;

	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if( p == nullptr || p->size == MAX_PARTY ){
		mapif_party_memberadded(fd, party_id, member->account_id, member->char_id, 1);
		return 0;
	}

	ARR_FIND( 0, MAX_PARTY, i, p->party.member[i].account_id == 0 );
	if( i == MAX_PARTY )
	{// Party full
		mapif_party_memberadded(fd, party_id, member->account_id, member->char_id, 1);
		return 0;
	}

	memcpy(&p->party.member[i], member, sizeof(struct party_member));
	p->party.member[i].leader = 0;
	if (p->party.member[i].online) p->party.count++;
	p->size++;

	std::function<void()> done = [p, fd, party_id, account_id = member->account_id, char_id = member->char_id, i](){
		mapif_party_info(-1, &p->party, 0);
		mapif_party_memberadded(fd, party_id, account_id, char_id, 0);
		inter_party_tosql(&p->party, PS_ADDMEMBER, i);
	};

	if (p->size == 2 || p->size == 3){ // Check family state. And also accept either of their Parents. [RoM]
		int_party_update_state( p, done );
		return 0;
	}

	//Check even share range.
	if (member->lv < p->min_lv || member->lv > p->max_lv || p->family) {
		if (p->family) p->family = 0; //Family state broken.
		int_party_check_lv(p);
	}

	done();

	return 0;
}

//Party setting change request
int32 mapif_parse_PartyChangeOption(int32 fd,int32 party_id,uint32 account_id,int32 exp,int32 item)
{
	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if(!p)
		return 0;

	std::function<void()> done = [p, fd, account_id, exp, item](){
		int32 flag = 0;

		p->party.exp=exp;
		if( exp && !party_check_exp_share(p) ){
			flag|=0x01;
			p->party.exp=0;
		}
		p->party.item = item&0x3; //Filter out invalid values.
		mapif_party_optionchanged(fd,&p->party,account_id,flag);
		inter_party_tosql(&p->party, PS_BASIC, 0);
	};

	if (p->size == 2 || p->size == 3) //check family state. Also accept either of their parents.
		int_party_update_state( p, done );
	else
		done();

	return 0;
}

//Request leave party
int32 mapif_parse_PartyLeave(int32 fd, int32 party_id, uint32 account_id, uint32 char_id, char *name, enum e_party_member_withdraw type)
{
	int32 i,j=-1;

	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	// Party does not exists?
	if( p == nullptr ){
		char_save_run_after_all( party_id, [party_id]( Sql* handle ){
			if( SQL_ERROR == Sql_Query( handle, "UPDATE `%s` SET `party_id`='0' WHERE `party_id`='%d'", schema_config.char_db, party_id ) ){
				Sql_ShowDebug( handle );
				return false;
			}

			return true;
		} );
		return 0;
	}

	for (i = 0; i < MAX_PARTY; i++) {
		if(p->party.member[i].account_id == account_id &&
			p->party.member[i].char_id == char_id) {
			break;
		}
	}
	if (i >= MAX_PARTY)
		return 0; //Member not found?

	mapif_party_withdraw(party_id, account_id, char_id, name, type);

	if (p->party.member[i].leader){
		// TODO: Official allow 'leaderless' party
		p->party.member[i].account_id = 0;
		for (j = 0; j < MAX_PARTY; j++) {
			if (!p->party.member[j].account_id)
				continue;
			mapif_party_withdraw(party_id, p->party.member[j].account_id, p->party.member[j].char_id, p->party.member[j].name, type);
			p->party.member[j].account_id = 0;
		}
		//Party gets deleted on the check_empty call below.
	} else {
		inter_party_tosql(&p->party,PS_DELMEMBER,i);
		j = p->party.member[i].lv;
		if(p->party.member[i].online) p->party.count--;
		memset(&p->party.member[i], 0, sizeof(struct party_member));
		p->size--;
		if (j == p->min_lv || j == p->max_lv || p->family)
		{
			if(p->family) p->family = 0; //Family state broken.
			int_party_check_lv(p);
		}
	}

	if (party_check_empty(p) == 0)
		mapif_party_info(-1, &p->party, 0);
	return 0;
}
// When member goes to other map or levels up.
int32 mapif_parse_PartyChangeMap( int32 fd, int32 party_id, uint32 account_id, uint32 char_id, int32 online, uint32 lv, const char* map ){
	int32 i;

	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if( p == nullptr ){
		return 0;
	}

	for(i = 0; i < MAX_PARTY &&
		(p->party.member[i].account_id != account_id ||
		p->party.member[i].char_id != char_id); i++);

	if (i == MAX_PARTY) return 0;

	if (p->party.member[i].online != online)
	{
		p->party.member[i].online = online;
		if (online)
			p->party.count++;
		else
			p->party.count--;
		// Even share check situations: Family state (always breaks)
		// character logging on/off is max/min level (update level range)
		// or character logging on/off has a different level (update level range using new level)
		if (p->family ||
			(p->party.member[i].lv <= p->min_lv || p->party.member[i].lv >= p->max_lv) ||
			(p->party.member[i].lv != lv && (lv <= p->min_lv || lv >= p->max_lv))
			)
		{
			p->party.member[i].lv = lv;
			int_party_check_lv(p);
		}
		//Send online/offline update.
		mapif_party_membermoved(&p->party, i);
	}

	if (p->party.member[i].lv != lv) {
		if(p->party.member[i].lv == p->min_lv ||
			p->party.member[i].lv == p->max_lv)
		{
			p->party.member[i].lv = lv;
			int_party_check_lv(p);
		} else
			p->party.member[i].lv = lv;
		//There is no need to send level update to map servers
		//since they do nothing with it.
	}

	if( strncmp( p->party.member[i].map, map, sizeof( p->party.member[i].map ) ) != 0 ){
		safestrncpy( p->party.member[i].map, map, sizeof( p->party.member[i].map ) );
		mapif_party_membermoved(&p->party, i);
		int_party_check_lv(p);
	}
	return 0;
}

//Request party dissolution
int32 mapif_parse_BreakParty(int32 fd,int32 party_id)
{
	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if(!p)
		return 0;
	inter_party_tosql(&p->party,PS_BREAK,0);
	mapif_party_broken(fd,party_id);
	return 0;
}

//Party sending the message
int32 mapif_parse_PartyMessage(int32 fd,int32 party_id,uint32 account_id,char *mes,int32 len)
{
	return mapif_party_message(party_id,account_id,mes,len, fd);
}

int32 mapif_parse_PartyLeaderChange(int32 fd,int32 party_id,uint32 account_id,uint32 char_id)
{
	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if(!p)
		return 0;

	for( int32 i = 0; i < MAX_PARTY; i++ ){
		if(p->party.member[i].leader)
			p->party.member[i].leader = 0;
		if(p->party.member[i].account_id == account_id &&
			p->party.member[i].char_id == char_id)
	  	{
			p->party.member[i].leader = 1;
			inter_party_tosql(&p->party,PS_LEADER, i);
		}
	}
	return 1;
}

/**
 * Used to update party share level range in run time
 * @param fd : map-serv link
 * @param share_lvl : Max level number of difference to share exp
 * @return 
 */
int32 mapif_parse_PartyShareLevel(int32 fd,uint32 share_lvl)
{
	std::vector<int32> party_ids;

	party_share_level = share_lvl;

	// Update online parties
	for( const auto& pair : party_db ){
		if( pair.second->party.count > 1 ){
			party_ids.push_back( pair.first );
		}
	}

	for( int32 party_id : party_ids ){
		inter_party_load( party_id, [party_id](){
			std::shared_ptr<struct party_data> p = inter_party_find( party_id );

			if( p != nullptr ){
				int_party_update_state( p, [](){} );
			}
		} );
	}

	return 1;
}


// Communication from the map server
//-Analysis that only one packet
// Data packet length is set to inter.cpp that you
// Do NOT go and check the packet length, RFIFOSKIP is done by the caller
// Return :
// 	0 : error
//	1 : ok
/// @param packet: Copy of the packet or the packet itself
static void inter_party_parse( int32 fd, uint8* packet )
{
	switch(RBUFW(packet,0)) {
	case 0x3020: mapif_parse_CreateParty(fd, RBUFCP(packet,4), RBUFB(packet,28), RBUFB(packet,29), (struct party_member*)RBUFP(packet,30)); break;
	case 0x3021: mapif_parse_PartyInfo(fd, RBUFL(packet,2), RBUFL(packet,6)); break;
	case 0x3022: mapif_parse_PartyAddMember(fd, RBUFL(packet,4), (struct party_member*)RBUFP(packet,8)); break;
	case 0x3023: mapif_parse_PartyChangeOption(fd, RBUFL(packet,2), RBUFL(packet,6), RBUFW(packet,10), RBUFW(packet,12)); break;
	case 0x3024: mapif_parse_PartyLeave(fd, RBUFL(packet,2), RBUFL(packet,6), RBUFL(packet,10), RBUFCP(packet,14), (enum e_party_member_withdraw)RBUFB(packet,14+NAME_LENGTH)); break;
	case 0x3025: mapif_parse_PartyChangeMap( fd, RBUFL(packet,2 ), RBUFL(packet,6 ), RBUFL(packet,10 ), RBUFB(packet,14 ), RBUFW(packet,15 ), RBUFCP(packet,17 ) ); break;
	case 0x3026: mapif_parse_BreakParty(fd, RBUFL(packet,2)); break;
	case 0x3027: mapif_parse_PartyMessage(fd, RBUFL(packet,4), RBUFL(packet,8), RBUFCP(packet,12), RBUFW(packet,2)-12); break;
	case 0x3029: mapif_parse_PartyLeaderChange(fd, RBUFL(packet,2), RBUFL(packet,6), RBUFL(packet,10)); break;
	case 0x302A: mapif_parse_PartyShareLevel(fd, RBUFL(packet,2)); break;
	}
}

int32 inter_party_parse_frommap( int32 fd, int32 len )
{
	int32 party_id;

	switch(RFIFOW(fd,0)) {
	case 0x3020:
	case 0x3027:
	case 0x302A:
		party_id = 0; // They do not need the data of a party
		break;
	case 0x3021:
	case 0x3023:
	case 0x3024:
	case 0x3025:
	case 0x3026:
	case 0x3029:
		party_id = RFIFOL(fd,2);
		break;
	case 0x3022:
		party_id = RFIFOL(fd,4);
		break;
	default:
		return 0;
	}

	if( party_id == 0 || ( !party_waiting.is_busy( party_id ) && inter_party_find( party_id ) != nullptr ) ){
		inter_party_parse( fd, RFIFOP(fd,0) );
		return 1;
	}

	std::shared_ptr<std::vector<uint8>> packet = std::make_shared<std::vector<uint8>>( RFIFOP(fd,0), RFIFOP(fd,0) + len );

	inter_party_load( party_id, [fd, packet](){
		inter_party_parse( fd, packet->data() );
	} );

	return 1;
}

//Leave request from the server (for delete character)
void inter_party_leave( int32 party_id, uint32 account_id, uint32 char_id, const char* name ){
	std::string member = name;

	inter_party_load( party_id, [party_id, account_id, char_id, member](){
		char buf[NAME_LENGTH];

		safestrncpy( buf, member.c_str(), NAME_LENGTH );

		mapif_parse_PartyLeave( -1, party_id, account_id, char_id, buf, PARTY_MEMBER_WITHDRAW_EXPEL );
	} );
}

static int32 party_charname_changed( int32 party_id, uint32 char_id, const char* name )
{
	int32 i;

	std::shared_ptr<struct party_data> p = inter_party_find( party_id );

	if( p == nullptr || p->party.party_id == 0 ){
		ShowError("inter_party_charname_changed: Can't find party %d.\n", party_id);
		return 0;
	}

	ARR_FIND(0, MAX_PARTY, i, p->party.member[i].char_id == char_id);
	if( i == MAX_PARTY )
	{
		ShowError("inter_party_charname_changed: Can't find character %d in party %d.\n", char_id, party_id);
		return 0;
	}

	safestrncpy(p->party.member[i].name, name, NAME_LENGTH);

	mapif_party_info(-1, &p->party, char_id);
	
	return 0;
}

void inter_party_charname_changed( int32 party_id, uint32 char_id, const char* name ){
	std::string new_name = name;

	inter_party_load( party_id, [party_id, char_id, new_name](){
		party_charname_changed( party_id, char_id, new_name.c_str() );
	} );
}
