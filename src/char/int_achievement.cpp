// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "int_achievement.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include <common/mmo.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/sql.hpp>
#include <common/strlib.hpp>

#include "char.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"
#include "int_mail.hpp"

/**
 * Load achievements for a character. Runs in a thread.
 * @param char_id: Character ID
 * @param achievelog: Receives the found entries
 * @return false in case of errors, true otherwise
 */
static bool mapif_achievements_fromsql( Sql* handle, uint32 char_id, std::vector<struct achievement>& achievelog )
{
	struct achievement tmp_achieve = {};
	SqlStmt stmt{ *handle };
	StringBuf buf;
	int32 i;

	achievelog.clear();

	StringBuf_Init(&buf);
	StringBuf_AppendStr(&buf, "SELECT `id`, COALESCE(UNIX_TIMESTAMP(`completed`),0), COALESCE(UNIX_TIMESTAMP(`rewarded`),0)");
	for (i = 0; i < MAX_ACHIEVEMENT_OBJECTIVES; ++i)
		StringBuf_Printf(&buf, ", `count%d`", i + 1);
	StringBuf_Printf(&buf, " FROM `%s` WHERE `char_id` = '%u'", schema_config.achievement_table, char_id);

	if( SQL_ERROR == stmt.PrepareStr(StringBuf_Value(&buf))
	||  SQL_ERROR == stmt.Execute() )
	{
		SqlStmt_ShowDebug(stmt);
		return false;
	}

	stmt.BindColumn(0, SQLDT_INT32, &tmp_achieve.achievement_id);
	stmt.BindColumn(1, SQLDT_INT32, &tmp_achieve.completed);
	stmt.BindColumn(2, SQLDT_INT32, &tmp_achieve.rewarded);
	for (i = 0; i < MAX_ACHIEVEMENT_OBJECTIVES; ++i)
		stmt.BindColumn(3 + i, SQLDT_INT32, &tmp_achieve.count[i]);

	while( SQL_SUCCESS == stmt.NextRow() ){
		achievelog.push_back( tmp_achieve );
	}

	ShowInfo("achievement load complete from DB - id: %d (total: %" PRIuPTR ")\n", char_id, achievelog.size());

	return true;
}

/**
 * Deletes an achievement from a character's achievementlog.
 * @param char_id: Character ID
 * @param achievement_id: Achievement ID
 * @return false in case of errors, true otherwise
 */
static bool mapif_achievement_delete( Sql* handle, uint32 char_id, int32 achievement_id)
{
	if (SQL_ERROR == Sql_Query(handle, "DELETE FROM `%s` WHERE `id` = '%d' AND `char_id` = '%u'", schema_config.achievement_table, achievement_id, char_id)) {
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/**
 * Adds an achievement to a character's achievementlog.
 * @param char_id: Character ID
 * @param ad: Achievement data
 * @return false in case of errors, true otherwise
 */
static bool mapif_achievement_add( Sql* handle, uint32 char_id, const struct achievement* ad)
{
	StringBuf buf;
	int32 i;

	ARR_FIND( 0, MAX_ACHIEVEMENT_OBJECTIVES, i, ad->count[i] != 0 );

	if( i == MAX_ACHIEVEMENT_OBJECTIVES && ad->completed == 0 && ad->rewarded == 0 ){
		// Do not save
		return true;
	}

	StringBuf_Init(&buf);
	StringBuf_Printf(&buf, "INSERT INTO `%s` (`char_id`, `id`, `completed`, `rewarded`", schema_config.achievement_table);
	for (i = 0; i < MAX_ACHIEVEMENT_OBJECTIVES; ++i)
		StringBuf_Printf(&buf, ", `count%d`", i + 1);
	StringBuf_AppendStr(&buf, ")");
	StringBuf_Printf(&buf, " VALUES ('%u', '%d',", char_id, ad->achievement_id, (uint32)ad->completed, (uint32)ad->rewarded);
	if( ad->completed ){
		StringBuf_Printf(&buf, "FROM_UNIXTIME('%u'),", (uint32)ad->completed);
	}else{
		StringBuf_AppendStr(&buf, "NULL,");
	}
	if( ad->rewarded ){
		StringBuf_Printf(&buf, "FROM_UNIXTIME('%u')", (uint32)ad->rewarded);
	}else{
		StringBuf_AppendStr(&buf, "NULL");
	}
	for (i = 0; i < MAX_ACHIEVEMENT_OBJECTIVES; ++i)
		StringBuf_Printf(&buf, ", '%d'", ad->count[i]);
	StringBuf_AppendStr(&buf, ")");

	if (SQL_ERROR == Sql_QueryStr(handle, StringBuf_Value(&buf))) {
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/**
 * Updates an achievement in a character's achievementlog.
 * @param char_id: Character ID
 * @param ad: Achievement data
 * @return false in case of errors, true otherwise
 */
static bool mapif_achievement_update( Sql* handle, uint32 char_id, const struct achievement* ad)
{
	StringBuf buf;
	int32 i;

	StringBuf_Init(&buf);
	StringBuf_Printf(&buf, "UPDATE `%s` SET ", schema_config.achievement_table);
	if( ad->completed ){
		StringBuf_Printf(&buf, "`completed` = FROM_UNIXTIME('%u'),", (uint32)ad->completed);
	}else{
		StringBuf_AppendStr(&buf, "`completed` = NULL,");
	}
	if( ad->rewarded ){
		StringBuf_Printf(&buf, "`rewarded` = FROM_UNIXTIME('%u')", (uint32)ad->rewarded);
	}else{
		StringBuf_AppendStr(&buf, "`rewarded` = NULL");
	}
	for (i = 0; i < MAX_ACHIEVEMENT_OBJECTIVES; ++i)
		StringBuf_Printf(&buf, ", `count%d` = '%d'", i + 1, ad->count[i]);
	StringBuf_Printf(&buf, " WHERE `id` = %d AND `char_id` = %u", ad->achievement_id, char_id);

	if (SQL_ERROR == Sql_QueryStr(handle, StringBuf_Value(&buf))) {
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/**
 * Notifies the map-server of the result of saving a character's achievementlog.
 */
void mapif_achievement_save( int32 fd, uint32 char_id, bool success ){
	uint8 buf[7];

	WBUFW(buf, 0) = 0x3863;
	WBUFL(buf, 2) = char_id;
	WBUFB(buf, 6) = success;
	chmapif_send( fd, buf, sizeof( buf ) );
}

/// Changes the achievementlog of a character in the database. Runs in a thread.
static bool mapif_achievements_tosql( Sql* handle, uint32 char_id, const std::vector<struct achievement>& achievelog ){
	std::vector<struct achievement> old;

	// Without the old entries it is not known what has to be changed
	if( !mapif_achievements_fromsql( handle, char_id, old ) ){
		return false;
	}

	for( const struct achievement& ad : achievelog ){
		auto it = std::find_if( old.begin(), old.end(), [&ad]( const struct achievement& entry ){ return entry.achievement_id == ad.achievement_id; } );

		if( it != old.end() ){ // Update existing achievements
			// Only counts, complete, and reward are changable.
			if( ad.completed != it->completed || ad.rewarded != it->rewarded || !std::equal( std::begin( ad.count ), std::end( ad.count ), std::begin( it->count ) ) ){
				if( !mapif_achievement_update( handle, char_id, &ad ) )
					return false;
			}

			old.erase( it );
		}else if( ad.achievement_id ){ // Add new achievements
			if( !mapif_achievement_add( handle, char_id, &ad ) )
				return false;
		}
	}

	for( const struct achievement& entry : old ){ // Achievements not in the new log but in the old one are to be erased.
		if( !mapif_achievement_delete( handle, char_id, entry.achievement_id ) )
			return false;
	}

	return true;
}

/**
 * Handles the save request from mapserver for a character's achievementlog.
 * Received achievements are saved, and an ack is sent back to the map server.
 * @see inter_parse_frommap
 */
int32 mapif_parse_achievement_save(int32 fd)
{
	uint32 char_id = RFIFOL(fd, 4);
	std::vector<struct achievement> achievelog( ( RFIFOW(fd, 2) - 8 ) / sizeof(struct achievement) );

	if( !achievelog.empty() )
		memcpy( achievelog.data(), RFIFOP( fd, 8 ), achievelog.size() * sizeof( struct achievement ) );

	char_save_run_char( char_id, [char_id, achievelog = std::move( achievelog )]( Sql* handle ){
		return mapif_achievements_tosql( handle, char_id, achievelog );
	}, [fd, char_id]( bool success ){
		mapif_achievement_save( fd, char_id, success );
	} );

	return 0;
}

/**
 * Sends the achievementlog of a character to the map-server.
 */
void mapif_achievement_load( int32 fd, uint32 char_id ){
	chmapif_load_char( fd, char_id, [char_id]( Sql* handle, std::vector<uint8>& answer ){
		std::vector<struct achievement> achievelog;

		if( !mapif_achievements_fromsql( handle, char_id, achievelog ) ){
			return false;
		}

		answer.resize( achievelog.size() * sizeof( struct achievement ) + 8 );
		WBUFW( answer.data(), 0 ) = 0x3862;
		WBUFW( answer.data(), 2 ) = static_cast<int16>( answer.size() );
		WBUFL( answer.data(), 4 ) = char_id;

		if( !achievelog.empty() )
			memcpy( WBUFP( answer.data(), 8 ), achievelog.data(), achievelog.size() * sizeof( struct achievement ) );

		return true;
	} );
}

/**
 * Sends achievementlog to the map server
 * NOTE: Achievements sent to the player are only completed ones
 * @see inter_parse_frommap
 */
int32 mapif_parse_achievement_load(int32 fd)
{
	mapif_achievement_load( fd, RFIFOL(fd, 2) );

	return 0;
}

/**
 * Notify the map-server if claiming the reward has succeeded.
 */
void mapif_achievement_reward( int32 fd, uint32 char_id, int32 achievement_id, time_t rewarded ){
	uint8 buf[14];

	WBUFW(buf, 0) = 0x3864;
	WBUFL(buf, 2) = char_id;
	WBUFL(buf, 6) = achievement_id;
	WBUFL(buf, 10) = (uint32)rewarded;
	chmapif_send( fd, buf, sizeof( buf ) );
}

/**
 * Request of the map-server that a player claimed his achievement rewards.
 * @see inter_parse_frommap
 */
int32 mapif_parse_achievement_reward(int32 fd){
	struct s_reward{
		time_t rewarded;
		bool send_mail;
		struct mail_message msg;
	};

	time_t current = time(nullptr);
	uint32 char_id = RFIFOL(fd, 2);
	int32 achievement_id = RFIFOL(fd, 6);
	std::shared_ptr<s_reward> reward = std::make_shared<s_reward>();

	reward->send_mail = RFIFOW(fd,10) > 0; // Do not send a mail if no item reward

	if( reward->send_mail ){
		char mail_sender[NAME_LENGTH];
		char mail_receiver[NAME_LENGTH];
		char mail_title[MAIL_TITLE_LENGTH];
		char mail_text[MAIL_BODY_LENGTH];
		struct item item;

		memset(&item, 0, sizeof(struct item));
		item.nameid = RFIFOL(fd, 10);
		item.amount = RFIFOW(fd, 14);
		item.identify = 1;

		safesnprintf(mail_sender, NAME_LENGTH, char_msg_txt(227)); // 227: GM
		safestrncpy(mail_receiver, RFIFOCP(fd,16), NAME_LENGTH);
		safesnprintf(mail_title, MAIL_TITLE_LENGTH, char_msg_txt(228)); // 228: Achievement Reward Mail
		safesnprintf(mail_text, MAIL_BODY_LENGTH, char_msg_txt(229), RFIFOCP(fd,16+NAME_LENGTH) ); // 229: [%s] Achievement Reward.

		reward->msg = mail_create( 0, mail_sender, char_id, mail_receiver, mail_title, mail_text, 0, &item, 1 );
	}

	char_save_run_char( char_id, [reward, current, char_id, achievement_id]( Sql* handle ){
		return char_save_transaction( handle, [&](){
			reward->rewarded = 0;

			if( SQL_ERROR == Sql_Query( handle, "UPDATE `%s` SET `rewarded` = FROM_UNIXTIME('%u') WHERE `char_id`='%u' AND `id` = '%d' AND `completed` IS NOT NULL AND `rewarded` IS NULL", schema_config.achievement_table, (uint32)current, char_id, achievement_id ) ){
				Sql_ShowDebug( handle );
				return false;
			}

			if( Sql_NumRowsAffected( handle ) <= 0 ){
				return true;
			}

			if( reward->send_mail && !mail_savemessage( handle, reward->msg ) ){
				return false;
			}

			reward->rewarded = current;

			return true;
		} );
	}, [reward, fd, char_id, achievement_id]( bool success ){
		if( !success ){
			reward->rewarded = 0;
		}else if( reward->rewarded != 0 && reward->send_mail ){
			mapif_Mail_new( &reward->msg );
		}

		mapif_achievement_reward( fd, char_id, achievement_id, reward->rewarded );
	} );

	return 0;
}

/**
 * Parses achievementlog related packets from the map server.
 * @see inter_parse_frommap
 */
int32 inter_achievement_parse_frommap(int32 fd)
{
	switch (RFIFOW(fd, 0)) {
		case 0x3062: mapif_parse_achievement_load(fd); break;
		case 0x3063: mapif_parse_achievement_save(fd); break;
		case 0x3064: mapif_parse_achievement_reward(fd); break;
		default:
			return 0;
	}
	return 1;
}
