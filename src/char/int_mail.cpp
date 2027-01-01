// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "int_mail.hpp"

#include <cstdlib>
#include <cstring>
#include <memory>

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

static bool mail_loadmessage( Sql* handle, int32 mail_id, struct mail_message* msg );
void mapif_Mail_return( int32 fd, uint32 char_id, int32 mail_id, uint32 account_id = 0 );
void mapif_Mail_delete( int32 fd, uint32 char_id, int32 mail_id, uint32 account_id = 0 );

/// Loads the inbox of a character. Runs in a thread.
static bool mail_fromsql( Sql* handle, uint32 char_id, struct mail_data* md)
{
	int32 i;
	char *data;

	memset(md, 0, sizeof(struct mail_data));
	md->amount = 0;
	md->full = false;

	// First we prefill the msg ids
	if( SQL_ERROR == Sql_Query(handle, "SELECT `id` FROM `%s` WHERE `dest_id`='%d' AND `status` < 3 ORDER BY `id` LIMIT %d", schema_config.mail_db, char_id, MAIL_MAX_INBOX + 1) ){
		Sql_ShowDebug(handle);
		return false;
	}

	md->full = (Sql_NumRows(handle) > MAIL_MAX_INBOX);

	for( i = 0; i < MAIL_MAX_INBOX && SQL_SUCCESS == Sql_NextRow(handle); i++ ){
		Sql_GetData(handle, 0, &data, nullptr); md->msg[i].id = atoi(data);
	}

	md->amount = i;
	Sql_FreeResult(handle);

	// Now we load them
	for( i = 0; i < md->amount; i++ ){
		if( !mail_loadmessage( handle, md->msg[i].id, &md->msg[i] ) ){
			return false;
		}
	}

	md->unchecked = 0;
	md->unread = 0;
	for (i = 0; i < md->amount; i++)
	{
		struct mail_message *msg = &md->msg[i];

		if( msg->status == MAIL_NEW )
		{
			if ( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `status` = '%d' WHERE `id` = '%d'", schema_config.mail_db, MAIL_UNREAD, msg->id) )
				Sql_ShowDebug(handle);

			msg->status = MAIL_UNREAD;
			md->unchecked++;
		}
		else if ( msg->status == MAIL_UNREAD )
			md->unread++;
	}

	ShowInfo("mail load complete from DB - id: %d (total: %d)\n", char_id, md->amount);
	return true;
}

/// Stores a single message in the database and sets its id.
static bool mail_tosql( Sql* handle, struct mail_message& msg )
{
	StringBuf buf;
	SqlStmt stmt{ *handle };
	int32 i, j;
	bool found = false;

	msg.id = 0;

	// build message save query
	StringBuf_Init(&buf);
	StringBuf_Printf(&buf, "INSERT INTO `%s` (`send_name`, `send_id`, `dest_name`, `dest_id`, `title`, `message`, `time`, `status`, `zeny`,`type`", schema_config.mail_db);
	StringBuf_Printf(&buf, ") VALUES (?, '%d', ?, '%d', ?, ?, '%lu', '%d', '%d', '%d'", msg.send_id, msg.dest_id, (unsigned long)msg.timestamp, msg.status, msg.zeny, msg.type);
	StringBuf_AppendStr(&buf, ")");

	// prepare and execute query
	if( SQL_SUCCESS != stmt.PrepareStr(StringBuf_Value(&buf))
	||  SQL_SUCCESS != stmt.BindParam(0, SQLDT_STRING, msg.send_name, strnlen(msg.send_name, NAME_LENGTH))
	||  SQL_SUCCESS != stmt.BindParam(1, SQLDT_STRING, msg.dest_name, strnlen(msg.dest_name, NAME_LENGTH))
	||  SQL_SUCCESS != stmt.BindParam(2, SQLDT_STRING, msg.title, strnlen(msg.title, MAIL_TITLE_LENGTH))
	||  SQL_SUCCESS != stmt.BindParam(3, SQLDT_STRING, msg.body, strnlen(msg.body, MAIL_BODY_LENGTH))
	||  SQL_SUCCESS != stmt.Execute() )
	{
		SqlStmt_ShowDebug(stmt);
		return false;
	}

	int32 id = (int32)stmt.LastInsertId();
	
	StringBuf_Clear(&buf);
	StringBuf_Printf(&buf,"INSERT INTO `%s` (`id`, `index`, `amount`, `nameid`, `refine`, `attribute`, `identify`, `unique_id`, `bound`, `enchantgrade`", schema_config.mail_attachment_db);
	for (j = 0; j < MAX_SLOTS; j++)
		StringBuf_Printf(&buf, ", `card%d`", j);
	for (j = 0; j < MAX_ITEM_RDM_OPT; ++j) {
		StringBuf_Printf(&buf, ", `option_id%d`", j);
		StringBuf_Printf(&buf, ", `option_val%d`", j);
		StringBuf_Printf(&buf, ", `option_parm%d`", j);
	}
	StringBuf_AppendStr(&buf, ") VALUES ");

	for( i = 0; i < MAIL_MAX_ITEM; i++ ){
		// skip empty and already matched entries
		if( msg.item[i].nameid == 0 )
			continue;

		if( found ){
			StringBuf_AppendStr(&buf, ",");
		}else{
			found = true;
		}

		StringBuf_Printf(&buf, "('%" PRIu64 "', '%hu', '%d', '%u', '%d', '%d', '%d', '%" PRIu64 "', '%d', '%d'", (uint64)id, i, msg.item[i].amount, msg.item[i].nameid, msg.item[i].refine, msg.item[i].attribute, msg.item[i].identify, msg.item[i].unique_id, msg.item[i].bound, msg.item[i].enchantgrade);
		for (j = 0; j < MAX_SLOTS; j++)
			StringBuf_Printf(&buf, ", '%u'", msg.item[i].card[j]);
		for (j = 0; j < MAX_ITEM_RDM_OPT; ++j) {
			StringBuf_Printf(&buf, ", '%d'", msg.item[i].option[j].id);
			StringBuf_Printf(&buf, ", '%d'", msg.item[i].option[j].value);
			StringBuf_Printf(&buf, ", '%d'", msg.item[i].option[j].param);
		}
		StringBuf_AppendStr(&buf, ")");
	}

	if( found && SQL_ERROR == Sql_QueryStr(handle, StringBuf_Value(&buf)) ){
		Sql_ShowDebug(handle);
		return false;
	}

	msg.id = id;

	return true;
}

bool mail_savemessage( Sql* handle, struct mail_message& msg ){
	bool success = char_save_transaction( handle, [handle, &msg](){
		return mail_tosql( handle, msg );
	} );

	if( !success ){
		msg.id = 0;
	}

	return success;
}

/// Retrieves a single message from the database.
/// Returns true if the operation succeeds (or false if it fails).
static bool mail_loadmessage( Sql* handle, int32 mail_id, struct mail_message* msg)
{
	int32 i, j;
	StringBuf buf;
	char* data;

	if( SQL_ERROR == Sql_Query(handle, "SELECT `id`,`send_name`,`send_id`,`dest_name`,`dest_id`,`title`,`message`,`time`,`status`,`zeny`,`type` FROM `%s` WHERE `id` = '%d'", schema_config.mail_db, mail_id )
	||  SQL_SUCCESS != Sql_NextRow(handle) ){
		Sql_ShowDebug(handle);
		Sql_FreeResult(handle);
		return false;
	}else{
		Sql_GetData(handle, 0, &data, nullptr); msg->id = atoi(data);
		Sql_GetData(handle, 1, &data, nullptr); safestrncpy(msg->send_name, data, NAME_LENGTH);
		Sql_GetData(handle, 2, &data, nullptr); msg->send_id = atoi(data);
		Sql_GetData(handle, 3, &data, nullptr); safestrncpy(msg->dest_name, data, NAME_LENGTH);
		Sql_GetData(handle, 4, &data, nullptr); msg->dest_id = atoi(data);
		Sql_GetData(handle, 5, &data, nullptr); safestrncpy(msg->title, data, MAIL_TITLE_LENGTH);
		Sql_GetData(handle, 6, &data, nullptr); safestrncpy(msg->body, data, MAIL_BODY_LENGTH);
		Sql_GetData(handle, 7, &data, nullptr); msg->timestamp = atoi(data);
		Sql_GetData(handle, 8, &data, nullptr); msg->status = (mail_status)atoi(data);
		Sql_GetData(handle, 9, &data, nullptr); msg->zeny = atoi(data);
		Sql_GetData(handle,10, &data, nullptr); msg->type = (mail_inbox_type)atoi(data);

		if( msg->type == MAIL_INBOX_NORMAL && charserv_config.mail_return_days > 0 ){
			msg->scheduled_deletion = msg->timestamp + charserv_config.mail_return_days * 24 * 60 * 60;
		}else if( msg->type == MAIL_INBOX_RETURNED && charserv_config.mail_delete_days > 0 ){
			msg->scheduled_deletion = msg->timestamp + charserv_config.mail_delete_days * 24 * 60 * 60;
		}else{
			msg->scheduled_deletion = 0;
		}

		Sql_FreeResult(handle);
	}

	StringBuf_Init(&buf);
	StringBuf_AppendStr(&buf, "SELECT `amount`,`nameid`,`refine`,`attribute`,`identify`,`unique_id`,`bound`,`enchantgrade`");
	for (j = 0; j < MAX_SLOTS; j++)
		StringBuf_Printf(&buf, ",`card%d`", j);
	for (j = 0; j < MAX_ITEM_RDM_OPT; ++j) {
		StringBuf_Printf(&buf, ", `option_id%d`", j);
		StringBuf_Printf(&buf, ", `option_val%d`", j);
		StringBuf_Printf(&buf, ", `option_parm%d`", j);
	}
	StringBuf_Printf(&buf, " FROM `%s`", schema_config.mail_attachment_db);
	StringBuf_Printf(&buf, " WHERE `id` = '%d'", mail_id);
	StringBuf_AppendStr(&buf, " ORDER BY `index` ASC");
	StringBuf_Printf(&buf, " LIMIT %d", MAIL_MAX_ITEM);

	if( SQL_ERROR == Sql_Query(handle, StringBuf_Value(&buf)) ){
		Sql_ShowDebug(handle);
		Sql_FreeResult(handle);
		return false;
	}

	memset(msg->item, 0, sizeof(struct item) * MAIL_MAX_ITEM);

	for( i = 0; i < MAIL_MAX_ITEM && SQL_SUCCESS == Sql_NextRow(handle); i++ ){
		Sql_GetData(handle,0, &data, nullptr); msg->item[i].amount = (int16)atoi(data);
		Sql_GetData(handle,1, &data, nullptr); msg->item[i].nameid = strtoul(data, nullptr, 10);
		Sql_GetData(handle,2, &data, nullptr); msg->item[i].refine = atoi(data);
		Sql_GetData(handle,3, &data, nullptr); msg->item[i].attribute = atoi(data);
		Sql_GetData(handle,4, &data, nullptr); msg->item[i].identify = atoi(data);
		Sql_GetData(handle,5, &data, nullptr); msg->item[i].unique_id = strtoull(data, nullptr, 10);
		Sql_GetData(handle,6, &data, nullptr); msg->item[i].bound = atoi(data);
		Sql_GetData(handle,7, &data, nullptr); msg->item[i].enchantgrade = atoi(data);
		msg->item[i].expire_time = 0;

		for( j = 0; j < MAX_SLOTS; j++ ){
			Sql_GetData(handle,8 + j, &data, nullptr); msg->item[i].card[j] = strtoul(data, nullptr, 10);
		}

		for( j = 0; j < MAX_ITEM_RDM_OPT; j++ ){
			Sql_GetData(handle, 8 + MAX_SLOTS + j * 3, &data, nullptr); msg->item[i].option[j].id = atoi(data);
			Sql_GetData(handle, 9 + MAX_SLOTS + j * 3, &data, nullptr); msg->item[i].option[j].value = atoi(data);
			Sql_GetData(handle,10 + MAX_SLOTS + j * 3, &data, nullptr); msg->item[i].option[j].param = atoi(data);
		}
	}

	Sql_FreeResult(handle);

	return true;
}

/// Old mail that has to be returned or deleted
struct s_mail_expired{
	int32 mail_id;
	int32 char_id;
	int32 account_id;
};

/// Deletes the old mails of the server and finds the ones of the players. Runs in a thread.
static bool mail_expired_fromsql( Sql* handle, int32 limit, enum mail_inbox_type type, std::vector<s_mail_expired>& mails ){
	mails.clear();

	// Start by deleting all expired mails sent by the server
	if( SQL_ERROR == Sql_Query( handle, "DELETE FROM `%s`WHERE `type` = '%d' AND `send_id` = '0' AND `time` <= UNIX_TIMESTAMP( NOW() - INTERVAL %d DAY )", schema_config.mail_db, type, limit ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	if( SQL_ERROR == Sql_Query( handle,
		"SELECT `m`.`id`, `c`.`char_id`, `c`.`account_id` "
		"FROM `%s` `m` "
		"INNER JOIN `%s` `c` ON `c`.`char_id`=`m`.`dest_id` "
		"INNER JOIN `%s` `c2` ON `c2`.`char_id`=`m`.`send_id` "
		"WHERE `type` = '%d' AND `time` <= UNIX_TIMESTAMP( NOW() - INTERVAL %d DAY ) "
		"ORDER BY `id` LIMIT %d",
		schema_config.mail_db, schema_config.char_db, schema_config.char_db, type, limit, MAIL_ITERATION_SIZE ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	while( SQL_SUCCESS == Sql_NextRow( handle ) ){
		s_mail_expired mail = {};
		char* data;

		Sql_GetData( handle, 0, &data, nullptr ); mail.mail_id = atoi( data );
		Sql_GetData( handle, 1, &data, nullptr ); mail.char_id = atoi( data );
		Sql_GetData( handle, 2, &data, nullptr ); mail.account_id = atoi( data );
		mails.push_back( mail );
	}

	Sql_FreeResult( handle );

	return true;
}

int32 mail_timer_sub( int32 limit, enum mail_inbox_type type ){
	// Server is configured to never delete or return mails
	if( limit <= 0 ){
		return 0;
	}

	std::shared_ptr<std::vector<s_mail_expired>> mails = std::make_shared<std::vector<s_mail_expired>>();

	char_save_run( 0, [mails, limit, type]( Sql* handle ){
		return mail_expired_fromsql( handle, limit, type, *mails );
	}, [mails, type]( bool success ){
		if( !success ){
			return;
		}

		for( const s_mail_expired& mail : *mails ){
			if( type == MAIL_INBOX_NORMAL ){
				mapif_Mail_return( 0, mail.char_id, mail.mail_id, mail.account_id );
			}else if( type == MAIL_INBOX_RETURNED ){
				mapif_Mail_delete( 0, mail.char_id, mail.mail_id, mail.account_id );
			}
		}
	} );

	return 0;
}

TIMER_FUNC(mail_return_timer){
	return mail_timer_sub( charserv_config.mail_return_days, MAIL_INBOX_NORMAL );
}

TIMER_FUNC(mail_delete_timer){
	return mail_timer_sub( charserv_config.mail_delete_days, MAIL_INBOX_RETURNED );
}

/*==========================================
 * Client Inbox Request
 *------------------------------------------*/
void mapif_Mail_sendinbox(int32 fd, uint32 char_id, unsigned char flag, enum mail_inbox_type type)
{
	chmapif_load_char( fd, char_id, [char_id, flag, type]( Sql* handle, std::vector<uint8>& answer ){
		// It is too big for the stack
		std::unique_ptr<struct mail_data> md = std::make_unique<struct mail_data>();

		if( !mail_fromsql( handle, char_id, md.get() ) ){
			return false;
		}

		//FIXME: dumping the whole structure like this is unsafe [ultramage]
		answer.resize( sizeof( *md ) + 10 );
		WBUFW( answer.data(), 0 ) = 0x3848;
		WBUFW( answer.data(), 2 ) = static_cast<uint16>( answer.size() );
		WBUFL( answer.data(), 4 ) = char_id;
		WBUFB( answer.data(), 8 ) = flag;
		WBUFB( answer.data(), 9 ) = type;
		memcpy( WBUFP( answer.data(), 10 ), md.get(), sizeof( *md ) );

		return true;
	} );
}

void mapif_parse_Mail_requestinbox(int32 fd)
{
	mapif_Mail_sendinbox(fd, RFIFOL(fd,2), RFIFOB(fd,6), (mail_inbox_type)RFIFOB(fd,7));
}

/*==========================================
 * Mark mail as 'Read'
 *------------------------------------------*/
void mapif_parse_Mail_read(int32 fd)
{
	int32 mail_id = RFIFOL(fd,2);
	uint32 char_id = RFIFOL(fd,6);

	char_save_run_char( char_id, [mail_id]( Sql* handle ){
		if( SQL_ERROR == Sql_Query( handle, "UPDATE `%s` SET `status` = '%d' WHERE `id` = '%d'", schema_config.mail_db, MAIL_READ, mail_id ) ){
			Sql_ShowDebug( handle );
			return false;
		}

		return true;
	} );
}

/*==========================================
 * Client Attachment Request
 *------------------------------------------*/
static bool mail_DeleteAttach( Sql* handle, int32 mail_id){
	if( SQL_ERROR == Sql_Query(handle, "DELETE FROM `%s` WHERE `id` = '%d'", schema_config.mail_attachment_db, mail_id ) ){
		Sql_ShowDebug(handle);
		return false;
	}

	return true;
}

/// Takes the attachments out of a mail and creates the packet for the map-server. Runs in a thread.
static bool mail_getattach( Sql* handle, uint32 char_id, int32 mail_id, int32 type, std::vector<uint8>& answer ){
	struct mail_message msg = {};

	if( ( type&MAIL_ATT_ALL ) == 0 ){
		return true;
	}

	if( !mail_loadmessage(handle, mail_id, &msg) )
		return true;

	if( msg.dest_id != char_id )
		return true;

	if( charserv_config.mail_retrieve == 0 && msg.status != MAIL_READ )
		return true;

	if( type & MAIL_ATT_ZENY ){
		if( msg.zeny > 0 ){
			if( SQL_ERROR == Sql_Query(handle, "UPDATE `%s` SET `zeny` = 0 WHERE `id` = '%d'", schema_config.mail_db, mail_id ) ){
				Sql_ShowDebug(handle);
				return false;
			}
		}else{
			type &= ~MAIL_ATT_ZENY;
		}
	}

	if( type & MAIL_ATT_ITEM ){
		int32 i;

		ARR_FIND(0, MAIL_MAX_ITEM, i, msg.item[i].nameid > 0 && msg.item[i].amount > 0);

		// No item was found
		if( i == MAIL_MAX_ITEM ){
			type &= ~MAIL_ATT_ITEM;
		}else{
			if( !mail_DeleteAttach(handle, mail_id) ){
				return false;
			}
		}
	}

	if( type == MAIL_ATT_NONE )
		return true; // No Attachment

	answer.resize( sizeof( struct item ) * MAIL_MAX_ITEM + 16 );

	uint8* buf = answer.data();

	WBUFW( buf,0) = 0x384a;
	WBUFW( buf,2) = sizeof(struct item)*MAIL_MAX_ITEM + 16;
	WBUFL( buf,4) = char_id;
	WBUFL( buf,8) = mail_id;
	if( type & MAIL_ATT_ZENY ){
		WBUFL( buf,12) = msg.zeny;
	}else{
		WBUFL( buf, 12) = 0;
	}
	if( type & MAIL_ATT_ITEM ){
		memcpy(WBUFP( buf, 16), &msg.item, sizeof(struct item)*MAIL_MAX_ITEM);
	}else{
		memset(WBUFP( buf, 16), 0, sizeof(struct item)*MAIL_MAX_ITEM);
	}

	return true;
}

void mapif_Mail_getattach(int32 fd, uint32 char_id, int32 mail_id, int32 type)
{
	chmapif_load_char( fd, char_id, [char_id, mail_id, type]( Sql* handle, std::vector<uint8>& answer ){
		return char_save_transaction( handle, [&](){
			return mail_getattach( handle, char_id, mail_id, type, answer );
		} );
	} );
}

void mapif_parse_Mail_getattach(int32 fd)
{
	mapif_Mail_getattach(fd, RFIFOL(fd,2), RFIFOL(fd,6),RFIFOB(fd,10));
}

/*==========================================
 * Delete Mail
 *------------------------------------------*/
/// If the char-server triggered it, the map-server of the player has to be notified
/// @return 0 if nobody has to be notified
static int32 mapif_Mail_find_server( int32 fd, uint32 char_id, uint32 account_id ){
	if( fd > 0 ){
		return chmapif_is_connected( fd ) ? fd : 0;
	}

	std::shared_ptr<struct online_char_data> character = util::umap_find( char_get_onlinedb(), account_id );

	// Check for online players
	if( character != nullptr && character->server >= 0 && character->char_id == char_id ){
		return map_server[character->server].fd;
	}

	// The request was triggered inside the character server or the player is offline now
	return 0;
}

static void mapif_Mail_delete_ack( int32 fd, uint32 char_id, int32 mail_id, bool failed ){
	WFIFOHEAD(fd,11);
	WFIFOW(fd,0) = 0x384b;
	WFIFOL(fd,2) = char_id;
	WFIFOL(fd,6) = mail_id;
	WFIFOB(fd,10) = failed;
	WFIFOSET(fd,11);
}

/// Runs in a thread
static bool mail_delete( Sql* handle, int32 mail_id ){
	// The Foreign Key will automatically delete all attachments
	if( SQL_ERROR == Sql_Query( handle, "DELETE FROM `%s` WHERE `id` = '%d'", schema_config.mail_db, mail_id ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	return true;
}

void mapif_Mail_delete( int32 fd, uint32 char_id, int32 mail_id, uint32 account_id ){
	char_save_run_char( char_id, [mail_id]( Sql* handle ){
		return mail_delete( handle, mail_id );
	}, [fd, char_id, mail_id, account_id]( bool success ){
		// We do not want to trigger failure messages, if the map server did not send a request
		if( !success && fd <= 0 ){
			return;
		}

		int32 server_fd = mapif_Mail_find_server( fd, char_id, account_id );

		if( server_fd > 0 ){
			mapif_Mail_delete_ack( server_fd, char_id, mail_id, !success );
		}
	} );
}

void mapif_parse_Mail_delete(int32 fd)
{
	mapif_Mail_delete( fd, RFIFOL( fd, 2 ), RFIFOL( fd, 6 ) );
}

/*==========================================
 * Report New Mail to Map Server
 *------------------------------------------*/
void mapif_Mail_new( const struct mail_message* msg )
{
	unsigned char buf[75];

	if( !msg || !msg->id )
		return;

	WBUFW(buf,0) = 0x3849;
	WBUFL(buf,2) = msg->dest_id;
	WBUFL(buf,6) = msg->id;
	memcpy(WBUFP(buf,10), msg->send_name, NAME_LENGTH);
	memcpy(WBUFP(buf,34), msg->title, MAIL_TITLE_LENGTH);
	WBUFB(buf,74) = msg->type;
	chmapif_sendall(buf, 75);
}

/*==========================================
 * Return Mail
 *------------------------------------------*/
/// Deletes a mail and sends it back. Runs in a thread.
/// @param msg: Receives the returned mail, the id stays 0 if it was only deleted
/// @param found: Receives whether the mail exists and belongs to the character
static bool mail_return( Sql* handle, uint32 char_id, int32 mail_id, bool requested, struct mail_message& msg, bool& found ){
	msg = {};
	found = false;

	if( !mail_loadmessage( handle, mail_id, &msg ) || msg.dest_id != char_id ){
		msg.id = 0;
		return true;
	}

	msg.id = 0;

	if( !mail_delete( handle, mail_id ) ){
		// Stop processing to not duplicate the mail
		return false;
	}

	found = true;

	// If it was sent by the server we do not want to return the mail
	if( msg.send_id == 0 ){
		return true;
	}

	// If we do not want to return mails without any attachments and the request was not sent by a user
	if( !requested && !charserv_config.mail_return_empty ){
		int32 i;

		ARR_FIND( 0, MAIL_MAX_ITEM, i, msg.item[i].nameid > 0 );

		if( i == MAIL_MAX_ITEM && msg.zeny == 0 ){
			return true;
		}
	}

	char temp_[MAIL_TITLE_LENGTH + 3];

	// swap sender and receiver
	std::swap( msg.send_id, msg.dest_id );
	safestrncpy( temp_, msg.send_name, NAME_LENGTH );
	safestrncpy( msg.send_name, msg.dest_name, NAME_LENGTH );
	safestrncpy( msg.dest_name, temp_, NAME_LENGTH );

	// set reply message title
	snprintf( temp_, sizeof( temp_ ), "RE:%s", msg.title );
	safestrncpy( msg.title, temp_, sizeof( temp_ ) );

	msg.status = MAIL_NEW;
	msg.type = MAIL_INBOX_RETURNED;
	msg.timestamp = time( nullptr );

	return mail_savemessage( handle, msg );
}

void mapif_Mail_return( int32 fd, uint32 char_id, int32 mail_id, uint32 account_id ){
	struct s_mail_return{
		struct mail_message msg;
		bool found;
	};

	std::shared_ptr<s_mail_return> data = std::make_shared<s_mail_return>();

	char_save_run_char( char_id, [data, fd, char_id, mail_id]( Sql* handle ){
		return char_save_transaction( handle, [&](){
			return mail_return( handle, char_id, mail_id, fd > 0, data->msg, data->found );
		} );
	}, [data, fd, char_id, mail_id, account_id]( bool success ){
		// If the char server triggered this, check if we have to notify a map server
		int32 server_fd = mapif_Mail_find_server( fd, char_id, account_id );

		if( success ){
			if( !data->found ){
				return;
			}

			if( fd <= 0 && server_fd > 0 ){
				mapif_Mail_delete_ack( server_fd, char_id, mail_id, false );
			}

			// It was only deleted
			if( data->msg.id == 0 ){
				return;
			}

			mapif_Mail_new( &data->msg );
		}else if( fd <= 0 ){
			return;
		}

		if( server_fd <= 0 ){
			return;
		}

		WFIFOHEAD(server_fd,11);
		WFIFOW(server_fd,0) = 0x384c;
		WFIFOL(server_fd,2) = char_id;
		WFIFOL(server_fd,6) = mail_id;
		WFIFOB(server_fd,10) = !success;
		WFIFOSET(server_fd,11);
	} );
}

void mapif_parse_Mail_return(int32 fd)
{
	mapif_Mail_return(fd, RFIFOL(fd,2), RFIFOL(fd,6));
}

/*==========================================
 * Send Mail
 *------------------------------------------*/
void mapif_Mail_send(int32 fd, struct mail_message* msg)
{
	int32 len = sizeof(struct mail_message) + 4;

	WFIFOHEAD(fd,len);
	WFIFOW(fd,0) = 0x384d;
	WFIFOW(fd,2) = len;
	memcpy(WFIFOP(fd,4), msg, sizeof(struct mail_message));
	WFIFOSET(fd,len);
}

/// Finds the receiver of a mail and saves it. Runs in a thread.
static bool mail_send( Sql* handle, struct mail_message& msg, uint32 account_id ){
	char esc_name[NAME_LENGTH*2+1];
	char *data;
	size_t len;

	msg.id = 0;

	if( msg.dest_id != 0 ){
		if( SQL_ERROR == Sql_Query(handle, "SELECT `char_id`, `name` FROM `%s` WHERE `char_id` = '%u'", schema_config.char_db, msg.dest_id) ){
			Sql_ShowDebug(handle);
			return false;
		}
		
		msg.dest_id = 0;
		msg.dest_name[0] = '\0';

		if( SQL_SUCCESS == Sql_NextRow(handle) ){
			Sql_GetData(handle, 0, &data, nullptr);
			msg.dest_id = atoi(data);
			Sql_GetData(handle, 1, &data, &len);
			safestrncpy(msg.dest_name, data, NAME_LENGTH);
		}

		Sql_FreeResult(handle);
	}

	// Try to find the Dest Char by Name
	Sql_EscapeStringLen(handle, esc_name, msg.dest_name, strnlen(msg.dest_name, NAME_LENGTH));
	if ( SQL_ERROR == Sql_Query(handle, "SELECT `account_id`, `char_id` FROM `%s` WHERE `name` = '%s'", schema_config.char_db, esc_name) ){
		Sql_ShowDebug(handle);
		return false;
	}else if ( SQL_SUCCESS == Sql_NextRow(handle) ){
#if PACKETVER < 20150513
		Sql_GetData(handle, 0, &data, nullptr);
		if (atoi(data) != account_id)
		{ // Cannot send mail to char in the same account
			Sql_GetData(handle, 1, &data, nullptr);
			msg.dest_id = atoi(data);
		}
#else
		// In RODEX you can even send mails to yourself
		Sql_GetData(handle, 1, &data, nullptr);
		msg.dest_id = atoi(data);
#endif
	}
	Sql_FreeResult(handle);
	msg.status = MAIL_NEW;

	return msg.dest_id == 0 || mail_savemessage( handle, msg );
}

void mapif_parse_Mail_send(int32 fd)
{
	if(RFIFOW(fd,2) != 8 + sizeof(struct mail_message))
		return;

	struct s_mail_send{
		struct mail_message request;
		struct mail_message msg;
	};

	std::shared_ptr<s_mail_send> data = std::make_shared<s_mail_send>();
	uint32 account_id = RFIFOL(fd,4);

	memcpy(&data->request, RFIFOP(fd,8), sizeof(struct mail_message));

	char_save_run( account_id, [data, account_id]( Sql* handle ){
		data->msg = data->request;

		return mail_send( handle, data->msg, account_id );
	}, [data, fd]( bool success ){
		if( !success ){
			data->msg.id = 0;
		}

		if( chmapif_is_connected( fd ) ){
			mapif_Mail_send( fd, &data->msg ); // notify sender
		}

		mapif_Mail_new( &data->msg ); // notify recipient
	} );
}

struct mail_message mail_create( int32 send_id, const char* send_name, int32 dest_id, const char* dest_name, const char* title, const char* body, int32 zeny, const struct item* item, int32 amount ){
	struct mail_message msg = {};

	msg.send_id = send_id;
	safestrncpy(msg.send_name, send_name, NAME_LENGTH);
	msg.dest_id = dest_id;
	safestrncpy(msg.dest_name, dest_name, NAME_LENGTH);
	safestrncpy(msg.title, title, MAIL_TITLE_LENGTH);
	safestrncpy(msg.body, body, MAIL_BODY_LENGTH);
	msg.zeny = zeny;
	if( item != nullptr ){
		int32 i;

		for( i = 0; i < amount && i < MAIL_MAX_ITEM; i++ ){
			memcpy(&msg.item[i], &item[i], sizeof(struct item));
		}
	}

	msg.timestamp = time(nullptr);
	msg.type = MAIL_INBOX_NORMAL;

	return msg;
}

void mapif_Mail_receiver_send( int32 fd, int32 requesting_char_id, int32 char_id, int32 class_, int32 base_level, const char* name ){
	WFIFOHEAD(fd,38);
	WFIFOW(fd,0) = 0x384e;
	WFIFOL(fd,2) = requesting_char_id;
	WFIFOL(fd,6) = char_id;
	WFIFOW(fd,10) = class_;
	WFIFOW(fd,12) = base_level;
	strncpy(WFIFOCP(fd, 14), name, NAME_LENGTH);
	WFIFOSET(fd,38);
}

void mapif_parse_Mail_receiver_check( int32 fd ){
	struct s_receiver{
		uint32 char_id;
		uint16 class_, base_level;
	};

	uint32 requesting_char_id = RFIFOL(fd, 2);
	char name[NAME_LENGTH], esc_name[NAME_LENGTH * 2 + 1];
	std::shared_ptr<s_receiver> receiver = std::make_shared<s_receiver>();

	safestrncpy( name, RFIFOCP(fd, 6), NAME_LENGTH );
	Sql_EscapeStringLen( sql_handle, esc_name, name, strnlen( name, NAME_LENGTH ) );

	// Try to find the Dest Char by Name
	char_save_run_char( requesting_char_id, [receiver, esc_name = std::string( esc_name )]( Sql* handle ){
		*receiver = {};

		if( SQL_ERROR == Sql_Query( handle, "SELECT `char_id`,`class`,`base_level` FROM `%s` WHERE `name` = '%s'", schema_config.char_db, esc_name.c_str() ) ){
			Sql_ShowDebug( handle );
			return false;
		}

		if( SQL_SUCCESS == Sql_NextRow( handle ) ){
			char *data;

			Sql_GetData( handle, 0, &data, nullptr ); receiver->char_id = atoi( data );
			Sql_GetData( handle, 1, &data, nullptr ); receiver->class_ = atoi( data );
			Sql_GetData( handle, 2, &data, nullptr ); receiver->base_level = atoi( data );
		}

		Sql_FreeResult( handle );

		return true;
	}, [receiver, fd, requesting_char_id, name = std::string( name )]( bool success ){
		if( chmapif_is_connected( fd ) ){
			mapif_Mail_receiver_send( fd, requesting_char_id, receiver->char_id, receiver->class_, receiver->base_level, name.c_str() );
		}
	} );
}

/*==========================================
 * Packets From Map Server
 *------------------------------------------*/
int32 inter_mail_parse_frommap(int32 fd)
{
	switch(RFIFOW(fd,0))
	{
		case 0x3048: mapif_parse_Mail_requestinbox(fd); break;
		case 0x3049: mapif_parse_Mail_read(fd); break;
		case 0x304a: mapif_parse_Mail_getattach(fd); break;
		case 0x304b: mapif_parse_Mail_delete(fd); break;
		case 0x304c: mapif_parse_Mail_return(fd); break;
		case 0x304d: mapif_parse_Mail_send(fd); break;
		case 0x304e: mapif_parse_Mail_receiver_check(fd); break;
		default:
			return 0;
	}
	return 1;
}

int32 inter_mail_sql_init(void)
{
	return 1;
}

void inter_mail_sql_final(void)
{
	return;
}
