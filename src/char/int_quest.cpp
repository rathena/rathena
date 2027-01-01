// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "int_quest.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include <common/mmo.hpp>
#include <common/socket.hpp>
#include <common/sql.hpp>
#include <common/strlib.hpp>

#include "char.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"

/**
 * Loads the entire questlog for a character. Runs in a thread.
 *
 * @param char_id  Character ID
 * @param questlog Receives the found entries
 * @return false in case of errors, true otherwise
 */
static bool mapif_quests_fromsql( Sql* handle, uint32 char_id, std::vector<struct quest>& questlog ){
	struct quest tmp_quest = {};
	SqlStmt stmt{ *handle };

	questlog.clear();

	if( SQL_ERROR == stmt.Prepare("SELECT `quest_id`, `state`, `time`, `count1`, `count2`, `count3` FROM `%s` WHERE `char_id`=? ", schema_config.quest_db)
	||	SQL_ERROR == stmt.BindParam(0, SQLDT_INT32, &char_id, 0)
	||	SQL_ERROR == stmt.Execute()
	||	SQL_ERROR == stmt.BindColumn(0, SQLDT_INT32, &tmp_quest.quest_id)
	||	SQL_ERROR == stmt.BindColumn(1, SQLDT_INT32, &tmp_quest.state)
	||	SQL_ERROR == stmt.BindColumn(2, SQLDT_UINT32, &tmp_quest.time)
	||	SQL_ERROR == stmt.BindColumn(3, SQLDT_INT32, &tmp_quest.count[0])
	||	SQL_ERROR == stmt.BindColumn(4, SQLDT_INT32, &tmp_quest.count[1])
	||	SQL_ERROR == stmt.BindColumn(5, SQLDT_INT32, &tmp_quest.count[2])
	) {
		SqlStmt_ShowDebug(stmt);
		return false;
	}

	while( SQL_SUCCESS == stmt.NextRow() ){
		questlog.push_back( tmp_quest );
	}

	return true;
}

/**
 * Deletes a quest from a character's questlog.
 *
 * @param char_id  Character ID
 * @param quest_id Quest ID
 * @return false in case of errors, true otherwise
 */
static bool mapif_quest_delete( Sql* handle, uint32 char_id, int32 quest_id) {
	if( SQL_ERROR == Sql_Query(handle, "DELETE FROM `%s` WHERE `quest_id` = '%d' AND `char_id` = '%d'", schema_config.quest_db, quest_id, char_id) )
	{
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/**
 * Adds a quest to a character's questlog.
 *
 * @param char_id Character ID
 * @param qd      Quest data
 * @return false in case of errors, true otherwise
 */
static bool mapif_quest_add( Sql* handle, uint32 char_id, struct quest qd) {
	if( SQL_ERROR == Sql_Query(handle, "INSERT INTO `%s`(`quest_id`, `char_id`, `state`, `time`, `count1`, `count2`, `count3`) VALUES ('%d', '%d', '%d', '%u', '%d', '%d', '%d')", schema_config.quest_db, qd.quest_id, char_id, qd.state, qd.time, qd.count[0], qd.count[1], qd.count[2]) )
	{
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/**
 * Updates a quest in a character's questlog.
 *
 * @param char_id Character ID
 * @param qd      Quest data
 * @return false in case of errors, true otherwise
 */
static bool mapif_quest_update( Sql* handle, uint32 char_id, struct quest qd) {
	if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `state`='%d', `count1`='%d', `count2`='%d', `count3`='%d' WHERE `quest_id` = '%d' AND `char_id` = '%d'", schema_config.quest_db, qd.state, qd.count[0], qd.count[1], qd.count[2], qd.quest_id, char_id) ) 
	{
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/// Changes the questlog of a character in the database. Runs in a thread.
static bool mapif_quests_tosql( Sql* handle, uint32 char_id, const std::vector<struct quest>& questlog ){
	std::vector<struct quest> old;
	bool success = true;

	// Without the old entries it is not known what has to be changed
	if( !mapif_quests_fromsql( handle, char_id, old ) ){
		return false;
	}

	for( const struct quest& qd : questlog ){
		auto it = std::find_if( old.begin(), old.end(), [&qd]( const struct quest& entry ){ return entry.quest_id == qd.quest_id; } );

		if( it != old.end() ){ //Update existing quests
			//Only states and counts are changable.
			if( qd.state != it->state || !std::equal( std::begin( qd.count ), std::end( qd.count ), std::begin( it->count ) ) )
				success &= mapif_quest_update( handle, char_id, qd );

			old.erase( it );
		}else //Add new quests
			success &= mapif_quest_add( handle, char_id, qd );
	}

	// Quests not in the new questlog but in the old one are to be erased.
	for( const struct quest& entry : old ){
		success &= mapif_quest_delete( handle, char_id, entry.quest_id );
	}

	return success;
}

/**
 * Handles the save request from mapserver for a character's questlog.
 *
 * Received quests are saved, and an ack is sent back to the map server.
 *
 * @see inter_parse_frommap
 */
int32 mapif_parse_quest_save(int32 fd) {
	uint32 char_id = RFIFOL(fd,4);
	std::vector<struct quest> questlog( ( RFIFOW( fd, 2 ) - 8 ) / sizeof( struct quest ) );

	if( !questlog.empty() )
		memcpy( questlog.data(), RFIFOP( fd, 8 ), questlog.size() * sizeof( struct quest ) );

	char_save_run_char( char_id, [char_id, questlog = std::move( questlog )]( Sql* handle ){
		return mapif_quests_tosql( handle, char_id, questlog );
	}, [fd, char_id]( bool success ){
		uint8 buf[7];

		//Send ack
		WBUFW(buf,0) = 0x3861;
		WBUFL(buf,2) = char_id;
		WBUFB(buf,6) = success ? 1 : 0;
		chmapif_send( fd, buf, sizeof( buf ) );
	} );

	return 0;
}

/**
 * Sends questlog to the map server
 *
 * NOTE: Completed quests (state == Q_COMPLETE) are guaranteed to be sent last
 * and the map server relies on this behavior (once the first Q_COMPLETE quest,
 * all of them are considered to be Q_COMPLETE)
 *
 * @see inter_parse_frommap
 */
int32 mapif_parse_quest_load(int32 fd) {
	uint32 char_id = RFIFOL(fd,2);

	chmapif_load_char( fd, char_id, [char_id]( Sql* handle, std::vector<uint8>& answer ){
		std::vector<struct quest> questlog;

		if( !mapif_quests_fromsql( handle, char_id, questlog ) ){
			return false;
		}

		answer.resize( questlog.size() * sizeof( struct quest ) + 8 );
		WBUFW( answer.data(), 0 ) = 0x3860;
		WBUFW( answer.data(), 2 ) = static_cast<int16>( answer.size() );
		WBUFL( answer.data(), 4 ) = char_id;

		if( !questlog.empty() )
			memcpy( WBUFP( answer.data(), 8 ), questlog.data(), questlog.size() * sizeof( struct quest ) );

		return true;
	} );

	return 0;
}

/**
 * Parses questlog related packets from the map server.
 *
 * @see inter_parse_frommap
 */
int32 inter_quest_parse_frommap(int32 fd) {
	switch(RFIFOW(fd,0)) {
		case 0x3060: mapif_parse_quest_load(fd); break;
		case 0x3061: mapif_parse_quest_save(fd); break;
		default:
			return 0;
	}
	return 1;
}
