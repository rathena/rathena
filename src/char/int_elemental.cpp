// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "int_elemental.hpp"

#include <cstdlib>
#include <cstring>
#include <memory>

#include <common/mmo.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/sql.hpp>
#include <common/strlib.hpp>

#include "char.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"

/// Runs in a thread
static bool elemental_tosql( Sql* handle, struct s_elemental* ele ) {
	bool flag = true;

	if( ele->elemental_id == 0 ) { // Create new DB entry
		if( SQL_ERROR == Sql_Query(handle,
								   "INSERT INTO `%s` (`char_id`,`class`,`mode`,`hp`,`sp`,`max_hp`,`max_sp`,`atk1`,`atk2`,`matk`,`aspd`,`def`,`mdef`,`flee`,`hit`,`life_time`)"
								   "VALUES ('%d','%d','%d','%u','%u','%u','%u','%d','%d','%d','%d','%d','%d','%d','%d','%" PRtf "')",
								   schema_config.elemental_db, ele->char_id, ele->class_, ele->mode, ele->hp, ele->sp, ele->max_hp, ele->max_sp, ele->atk, ele->atk2, ele->matk, ele->amotion, ele->def, ele->mdef, ele->flee, ele->hit, ele->life_time) )
		{
			Sql_ShowDebug(handle);
			flag = false;
		}
		else
			ele->elemental_id = (int32)Sql_LastInsertId(handle);
	} else if( SQL_ERROR == Sql_Query(handle,
									"UPDATE `%s` SET `char_id` = '%d', `class` = '%d', `mode` = '%d', `hp` = '%u', `sp` = '%u',"
									"`max_hp` = '%u', `max_sp` = '%u', `atk1` = '%d', `atk2` = '%d', `matk` = '%d', `aspd` = '%d', `def` = '%d',"
									"`mdef` = '%d', `flee` = '%d', `hit` = '%d', `life_time` = '%" PRtf "' WHERE `ele_id` = '%d'", schema_config.elemental_db,
									ele->char_id, ele->class_, ele->mode, ele->hp, ele->sp, ele->max_hp, ele->max_sp, ele->atk, ele->atk2,
									ele->matk, ele->amotion, ele->def, ele->mdef, ele->flee, ele->hit, ele->life_time, ele->elemental_id) )
	{ // Update DB entry
		Sql_ShowDebug(handle);
		flag = false;
	}
	return flag;
}

/// Runs in a thread
/// @param found: Whether it exists
/// @return false if there was an error
static bool elemental_fromsql( Sql* handle, int32 ele_id, uint32 char_id, struct s_elemental* ele, bool& found ) {
	char* data;

	memset(ele, 0, sizeof(struct s_elemental));
	found = false;
	ele->elemental_id = ele_id;
	ele->char_id = char_id;

	if( SQL_ERROR == Sql_Query(handle, "SELECT `class`, `mode`, `hp`, `sp`, `max_hp`, `max_sp`, `atk1`, `atk2`, `matk`, `aspd`,"
							   "`def`, `mdef`, `flee`, `hit`, `life_time` FROM `%s` WHERE `ele_id` = '%d' AND `char_id` = '%d'",
							   schema_config.elemental_db, ele_id, char_id) ) {
		Sql_ShowDebug(handle);
		return false;
	}

	if( SQL_SUCCESS != Sql_NextRow(handle) ) {
		Sql_FreeResult(handle);
		return true;
	}

	Sql_GetData(handle,  0, &data, nullptr); ele->class_ = atoi(data);
	Sql_GetData(handle,  1, &data, nullptr); ele->mode = (e_mode)atoi(data);
	Sql_GetData(handle,  2, &data, nullptr); ele->hp = atoi(data);
	Sql_GetData(handle,  3, &data, nullptr); ele->sp = atoi(data);
	Sql_GetData(handle,  4, &data, nullptr); ele->max_hp = atoi(data);
	Sql_GetData(handle,  5, &data, nullptr); ele->max_sp = atoi(data);
	Sql_GetData(handle,  6, &data, nullptr); ele->atk = atoi(data);
	Sql_GetData(handle,  7, &data, nullptr); ele->atk2 = atoi(data);
	Sql_GetData(handle,  8, &data, nullptr); ele->matk = atoi(data);
	Sql_GetData(handle,  9, &data, nullptr); ele->amotion = atoi(data);
	Sql_GetData(handle, 10, &data, nullptr); ele->def = atoi(data);
	Sql_GetData(handle, 11, &data, nullptr); ele->mdef = atoi(data);
	Sql_GetData(handle, 12, &data, nullptr); ele->flee = atoi(data);
	Sql_GetData(handle, 13, &data, nullptr); ele->hit = atoi(data);
	Sql_GetData(handle, 14, &data, nullptr); ele->life_time = strtoll( data, nullptr, 10 );
	Sql_FreeResult(handle);
	if( charserv_config.save_log )
		ShowInfo("Elemental loaded (ID: %d / Class: %d / CID: %d).\n", ele->elemental_id, ele->class_, ele->char_id);

	found = true;

	return true;
}

bool elemental_delete( Sql* handle, int32 ele_id ) {
	if( SQL_ERROR == Sql_Query(handle, "DELETE FROM `%s` WHERE `ele_id` = '%d'", schema_config.elemental_db, ele_id) ) {
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

void mapif_elemental_send(int32 fd, struct s_elemental *ele, unsigned char flag) {
	int32 size = sizeof(struct s_elemental) + 5;

	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd,size);
	WFIFOW(fd,0) = 0x387c;
	WFIFOW(fd,2) = size;
	WFIFOB(fd,4) = flag;
	memcpy(WFIFOP(fd,5),ele,sizeof(struct s_elemental));
	WFIFOSET(fd,size);
}

void mapif_parse_elemental_create(int32 fd, struct s_elemental* ele) {
	std::shared_ptr<struct s_elemental> data = std::make_shared<struct s_elemental>( *ele );

	char_save_run_char( ele->char_id, [data, elemental_id = ele->elemental_id]( Sql* handle ){
		data->elemental_id = elemental_id;

		return elemental_tosql( handle, data.get() );
	}, [data, fd]( bool success ){
		mapif_elemental_send( fd, data.get(), success );
	} );
}

void mapif_parse_elemental_load(int32 fd, int32 ele_id, uint32 char_id) {
	std::shared_ptr<struct s_elemental> data = std::make_shared<struct s_elemental>();
	std::shared_ptr<bool> found = std::make_shared<bool>( false );

	char_save_run( ele_id, [data, found, ele_id, char_id]( Sql* handle ){
		return elemental_fromsql( handle, ele_id, char_id, data.get(), *found );
	}, [data, found, fd]( bool success ){
		mapif_elemental_send( fd, data.get(), success && *found );
	} );
}

void mapif_elemental_deleted(int32 fd, unsigned char flag) {
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd,3);
	WFIFOW(fd,0) = 0x387d;
	WFIFOB(fd,2) = flag;
	WFIFOSET(fd,3);
}

void mapif_parse_elemental_delete(int32 fd, int32 ele_id) {
	char_save_run( ele_id, [ele_id]( Sql* handle ){
		return elemental_delete( handle, ele_id );
	}, [fd]( bool success ){
		mapif_elemental_deleted( fd, success );
	} );
}

void mapif_elemental_saved(int32 fd, unsigned char flag) {
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd,3);
	WFIFOW(fd,0) = 0x387e;
	WFIFOB(fd,2) = flag;
	WFIFOSET(fd,3);
}

void mapif_parse_elemental_save(int32 fd, struct s_elemental* ele) {
	// The order of the saves depends on the id of the elemental, because the owner is unknown when it is deleted
	char_save_run( ele->elemental_id, [data = *ele]( Sql* handle ){
		struct s_elemental copy = data;

		return elemental_tosql( handle, &copy );
	}, [fd]( bool success ){
		mapif_elemental_saved( fd, success );
	} );
}

void inter_elemental_sql_init(void) {
	return;
}
void inter_elemental_sql_final(void) {
	return;
}

/*==========================================
 * Inter Packets
 *------------------------------------------*/
int32 inter_elemental_parse_frommap(int32 fd) {
	uint16 cmd = RFIFOW(fd,0);

	switch( cmd ) {
		case 0x307c: mapif_parse_elemental_create(fd, (struct s_elemental*)RFIFOP(fd,4)); break;
		case 0x307d: mapif_parse_elemental_load(fd, (int32)RFIFOL(fd,2), (int32)RFIFOL(fd,6)); break;
		case 0x307e: mapif_parse_elemental_delete(fd, (int32)RFIFOL(fd,2)); break;
		case 0x307f: mapif_parse_elemental_save(fd, (struct s_elemental*)RFIFOP(fd,4)); break;
		default:
			return 0;
	}
	return 1;
}
