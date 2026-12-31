// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#pragma warning(disable:4800) //forcing value to bool
#include "int_storage.hpp"

#include <memory>
#include <vector>

#include <cstdlib>
#include <cstring>

#include <common/malloc.hpp>
#include <common/mmo.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/sql.hpp>
#include <common/strlib.hpp> // StringBuf

#include "char.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"
#include "int_guild.hpp"

/**
 * Save inventory entries to SQL
 * @param char_id: Character ID to save
 * @param p: Inventory entries
 * @return 0 if success, or error count
 */
int32 inventory_tosql(Sql* handle, uint32 char_id, const struct s_storage* p)
{
	return char_memitemdata_to_sql(handle, p->u.items_inventory, MAX_INVENTORY, char_id, TABLE_INVENTORY, p->stor_id);
}

/**
 * Save storage entries to SQL
 * @param char_id: Character ID to save
 * @param p: Storage entries
 * @return 0 if success, or error count
 */
int32 storage_tosql(Sql* handle, uint32 account_id, const struct s_storage* p)
{
	return char_memitemdata_to_sql(handle, p->u.items_storage, MAX_STORAGE, account_id, TABLE_STORAGE, p->stor_id);
}

/**
 * Save cart entries to SQL
 * @param char_id: Character ID to save
 * @param p: Cart entries
 * @return 0 if success, or error count
 */
int32 cart_tosql(Sql* handle, uint32 char_id, const struct s_storage* p)
{
	return char_memitemdata_to_sql(handle, p->u.items_cart, MAX_CART, char_id, TABLE_CART, p->stor_id);
}

/**
 * Fetch inventory entries from table
 * @param char_id: Character ID to fetch
 * @param p: Inventory entries
 * @return True if success, False if failed
 */
bool inventory_fromsql(Sql* handle, uint32 char_id, struct s_storage* p)
{
	return char_memitemdata_from_sql( handle, p, MAX_INVENTORY, char_id, TABLE_INVENTORY, p->stor_id );
}

/**
 * Fetch cart entries from table
 * @param char_id: Character ID to fetch
 * @param p: Cart entries
 * @return True if success, False if failed
 */
bool cart_fromsql(Sql* handle, uint32 char_id, struct s_storage* p)
{
	return char_memitemdata_from_sql( handle, p, MAX_CART, char_id, TABLE_CART, p->stor_id );
}

/**
 * Fetch storage entries from table
 * @param account_id: Account ID to fetch
 * @param p: Storage entries
 * @param stor_id: Storage ID
 * @return True if success, False if failed
 */
bool storage_fromsql(Sql* handle, uint32 account_id, struct s_storage* p)
{
	return char_memitemdata_from_sql( handle, p, MAX_STORAGE, account_id, TABLE_STORAGE, p->stor_id );
}

/**
 * Save guild_storage data to sql
 * Runs in a thread
 * @param guild_id: Guild ID to save
 * @param p: Guild Storage entries
 * @return True if success, False if failed
 */
static bool guild_storage_tosql( Sql* handle, int32 guild_id, const struct s_storage* p )
{
	//ShowInfo("Guild Storage has been saved (GID: %d)\n", guild_id);
	return char_memitemdata_to_sql( handle, p->u.items_guild, inter_guild_storagemax( handle, guild_id ), guild_id, TABLE_GUILD_STORAGE, p->stor_id ) == 0;
}

/**
 * Checks if a guild exists
 * Runs in a thread
 */
static bool guild_exists( Sql* handle, int32 guild_id, bool& exists ){
	exists = false;

	if( SQL_ERROR == Sql_Query( handle, "SELECT `guild_id` FROM `%s` WHERE `guild_id`='%d'", schema_config.guild_db, guild_id ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	exists = Sql_NumRows( handle ) > 0;
	Sql_FreeResult( handle );

	return true;
}

/**
 * Fetch guild_storage entries from table
 * @param guild_id: Guild ID to fetch
 * @param p: Guild Storage entries
 * @return True if success, False if failed
 */
bool guild_storage_fromsql(Sql* handle, int32 guild_id, int32 max, struct s_storage* p)
{
	return char_memitemdata_from_sql( handle, p, max, guild_id, TABLE_GUILD_STORAGE, p->stor_id );
}

void inter_storage_checkDB(void) {
	// Checking storage tables
	for( auto storage_table : interServerDb ){
		if (SQL_ERROR == Sql_Query(sql_handle, "SELECT  `id`,`account_id`,`nameid`,`amount`,`equip`,`identify`,`refine`,"
			"`attribute`,`card0`,`card1`,`card2`,`card3`,`option_id0`,`option_val0`,`option_parm0`,`option_id1`,`option_val1`,`option_parm1`,"
			"`option_id2`,`option_val2`,`option_parm2`,`option_id3`,`option_val3`,`option_parm3`,`option_id4`,`option_val4`,`option_parm4`,"
			"`expire_time`,`bound`,`unique_id`,`enchantgrade`"
			" FROM `%s` LIMIT 1;", storage_table.second->table)) {
			Sql_ShowDebug(sql_handle);
		}else{
			Sql_FreeResult(sql_handle);
		}
	}
}

//---------------------------------------------------------
// storage data initialize
void inter_storage_sql_init(void)
{
	inter_storage_checkDB();
	return;
}

// storage data finalize
void inter_storage_sql_final(void)
{
	return;
}

//---------------------------------------------------------
// packet from map server

/**
 * Send guild storage data to the map server
 * @param fd: Map server's fd
 * @param account_id: Account ID requesting
 * @param guild_id: Guild ID requesting
 * @param flag: Additional parameters
 * @return True on success or false on failure
 */
bool mapif_load_guild_storage(int32 fd,uint32 account_id,int32 guild_id, char flag)
{
	std::shared_ptr<struct s_storage> stor = std::make_shared<struct s_storage>();
	std::shared_ptr<bool> exists = std::make_shared<bool>( false );

	char_save_run( guild_id, [stor, exists, guild_id]( Sql* handle ){
		if( !guild_exists( handle, guild_id, *exists ) ){
			return false;
		}

		return !*exists || guild_storage_fromsql( handle, guild_id, inter_guild_storagemax( handle, guild_id ), stor.get() );
	}, [stor, exists, fd, account_id, guild_id, flag]( bool success ){
		// The map-server could be gone
		if( !chmapif_is_connected( fd ) ){
			return;
		}

		if( !*exists ){
			// guild does not exist
			WFIFOHEAD(fd, 12);
			WFIFOW(fd,0) = 0x3818;
			WFIFOW(fd,2) = 12;
			WFIFOL(fd,4) = account_id;
			WFIFOL(fd,8) = 0;
			WFIFOSET(fd, 12);
			return;
		}

		WFIFOHEAD(fd, sizeof(struct s_storage)+13);
		WFIFOW(fd,0) = 0x3818;
		WFIFOW(fd,2) = sizeof(struct s_storage)+13;
		WFIFOL(fd,4) = account_id;
		WFIFOL(fd,8) = guild_id;
		WFIFOB(fd,12) = flag; //1 open storage, 0 don't open
		memcpy(WFIFOP(fd,13), stor.get(), sizeof(struct s_storage));
		WFIFOSET(fd, WFIFOW(fd,2));
	} );
	return true;
}

void mapif_save_guild_storage_ack(int32 fd,uint32 account_id,int32 guild_id,int32 fail)
{
	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd,11);
	WFIFOW(fd,0)=0x3819;
	WFIFOL(fd,2)=account_id;
	WFIFOL(fd,6)=guild_id;
	WFIFOB(fd,10)=fail;
	WFIFOSET(fd,11);
}

//---------------------------------------------------------
// packet from map server

void mapif_parse_LoadGuildStorage(int32 fd)
{
	mapif_load_guild_storage(fd,RFIFOL(fd,2),RFIFOL(fd,6),1);
}

/**
 * Save guild storage data from map server
 * @param fd: Map server's fd
 * @return True on success or false on failure
 */
bool mapif_parse_SaveGuildStorage(int32 fd)
{
	int32 guild_id;
	int32 len;

	guild_id = RFIFOL(fd,8);
	len = RFIFOW(fd,2);

	if( sizeof(struct s_storage) != len - 12 )
	{
		ShowError("inter storage: data size error %" PRIuPTR " != %d\n", sizeof(struct s_storage), len - 12);
	}
	else
	{
		std::shared_ptr<struct s_storage> stor = std::make_shared<struct s_storage>();
		std::shared_ptr<bool> exists = std::make_shared<bool>( false );
		uint32 account_id = RFIFOL(fd,4);

		memcpy( stor.get(), RFIFOP(fd,12), sizeof( struct s_storage ) );

		char_save_run( guild_id, [stor, exists, guild_id]( Sql* handle ){
			if( !guild_exists( handle, guild_id, *exists ) ){
				return false;
			}

			return !*exists || guild_storage_tosql( handle, guild_id, stor.get() );
		}, [exists, fd, account_id, guild_id]( bool success ){
			mapif_save_guild_storage_ack( fd, account_id, guild_id, success && *exists ? 0 : 1 );
		} );
		return false;
	}
	mapif_save_guild_storage_ack(fd, RFIFOL(fd,4), guild_id, 1);
	return true;
}

#ifdef BOUND_ITEMS
/**
 * IZ 0x3856 <account_id>.L <guild_id>.W
 * Tells map-server if the process if complete, unlock the guild storage
 */
void mapif_itembound_ack(int32 fd, int32 account_id, int32 guild_id)
{
	char_unset_session_flag(account_id, 1);

	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd,8);
	WFIFOW(fd,0) = 0x3856;
	WFIFOL(fd,2) = account_id;
	WFIFOW(fd,6) = guild_id;
	WFIFOSET(fd,8);
}

/**
 * IZ 0x3857 <size>.W <count>.W <guild_id>.W { <item>.?B }.*MAX_INVENTORY
 * Send the retrieved guild bound items to map-server, store them to guild storage.
 * By using this method, stackable items will looks how it should be, and overflowed
 * item's stack won't disturbs the guild storage table and the leftover items (when
 * storage is full) will be discarded.
 * @param fd
 * @param guild_id
 * @param items[]
 * @param count
 * @author [Cydh]
 */
void mapif_itembound_store2gstorage(int32 fd, int32 guild_id, struct item items[], uint16 count) {
	int32 size = 8 + sizeof(struct item) * MAX_INVENTORY, i;

	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( fd ) )
		return;

	WFIFOHEAD(fd, size);
	WFIFOW(fd, 0) = 0x3857;
	WFIFOW(fd, 2) = size;
	WFIFOW(fd, 6) = guild_id;
	for (i = 0; i < count && i < MAX_INVENTORY; i++) {
		if (!&items[i])
			continue;
		memcpy(WFIFOP(fd, 8 + (i * sizeof(struct item))), &items[i], sizeof(struct item));
	}
	WFIFOW(fd, 4) = i;
	WFIFOSET(fd, size);
}

/**
 * Takes the guild bound items of an offline character from the inventory
 * Runs in a thread
 * @param items: Receives the items that were removed
 */
static bool itembound_retrieve( Sql* handle, uint32 char_id, std::vector<struct item>& items )
{
	StringBuf buf;
	SqlStmt stmt{ *handle };
	struct item item = {};
	int32 j;

	items.clear();

	StringBuf_Init(&buf);

	// Get bound items from player's inventory
	StringBuf_AppendStr(&buf, "SELECT `id`, `nameid`, `amount`, `equip`, `identify`, `refine`, `attribute`, `expire_time`, `bound`, `unique_id`, `enchantgrade`");
	for( j = 0; j < MAX_SLOTS; ++j )
		StringBuf_Printf(&buf, ", `card%d`", j);
	for( j = 0; j < MAX_ITEM_RDM_OPT; ++j ) {
		StringBuf_Printf(&buf, ", `option_id%d`", j);
		StringBuf_Printf(&buf, ", `option_val%d`", j);
		StringBuf_Printf(&buf, ", `option_parm%d`", j);
	}
	StringBuf_Printf(&buf, " FROM `%s` WHERE `char_id`='%d' AND `bound` = %d", schema_config.inventory_db,char_id, BOUND_GUILD);

	if( SQL_ERROR == stmt.PrepareStr(StringBuf_Value(&buf)) ||
		SQL_ERROR == stmt.Execute() )
	{
		SqlStmt_ShowDebug(stmt);
		return false;
	}

	stmt.BindColumn(0, SQLDT_INT32, &item.id);
	stmt.BindColumn(1, SQLDT_UINT32, &item.nameid);
	stmt.BindColumn(2, SQLDT_INT16, &item.amount);
	stmt.BindColumn(3, SQLDT_UINT32, &item.equip);
	stmt.BindColumn(4, SQLDT_CHAR, &item.identify);
	stmt.BindColumn(5, SQLDT_CHAR, &item.refine);
	stmt.BindColumn(6, SQLDT_CHAR, &item.attribute);
	stmt.BindColumn(7, SQLDT_UINT32, &item.expire_time);
	stmt.BindColumn(8, SQLDT_CHAR, &item.bound);
	stmt.BindColumn(9, SQLDT_ULONGLONG, &item.unique_id);
	stmt.BindColumn(10, SQLDT_INT8, &item.enchantgrade);
	for( j = 0; j < MAX_SLOTS; ++j )
		stmt.BindColumn(11+j, SQLDT_UINT32, &item.card[j]);
	for( j = 0; j < MAX_ITEM_RDM_OPT; ++j ) {
		stmt.BindColumn(11+MAX_SLOTS+j*3, SQLDT_INT16, &item.option[j].id);
		stmt.BindColumn(12+MAX_SLOTS+j*3, SQLDT_INT16, &item.option[j].value);
		stmt.BindColumn(13+MAX_SLOTS+j*3, SQLDT_CHAR, &item.option[j].param);
	}
	while( items.size() < MAX_INVENTORY && SQL_SUCCESS == stmt.NextRow() )
		items.push_back( item );

	if( items.empty() ) //No items found - No need to continue
		return true;

	// Delete bound items from player's inventory
	StringBuf_Clear(&buf);
	StringBuf_Printf(&buf, "DELETE FROM `%s` WHERE `char_id` = %d AND `bound` = %d",schema_config.inventory_db, char_id, BOUND_GUILD);
	if( SQL_ERROR == stmt.PrepareStr(StringBuf_Value(&buf)) ||
		SQL_ERROR == stmt.Execute() )
	{
		SqlStmt_ShowDebug(stmt);
		return false;
	}

	// Verifies equip bitmasks (see item.equip) and handles the sql statement
#define CHECK_REMOVE(var,mask,token,num) {\
	if ((var)&(mask) && !(j&(num))) {\
		if (j)\
			StringBuf_AppendStr(&buf, ",");\
		StringBuf_AppendStr(&buf, "`"#token"`='0'");\
		j |= (1<<num);\
	}\
}

	StringBuf_Clear(&buf);
	j = 0;
	for( const struct item& it : items ){
		if( !it.equip )
			continue;
		// Equips can be at more than one slot at the same time
		CHECK_REMOVE(it.equip, EQP_HAND_R, weapon, 0);
		CHECK_REMOVE(it.equip, EQP_HAND_L, shield, 1);
		CHECK_REMOVE(it.equip, EQP_HEAD_TOP|EQP_COSTUME_HEAD_TOP, head_top, 2);
		CHECK_REMOVE(it.equip, EQP_HEAD_MID|EQP_COSTUME_HEAD_MID, head_mid, 3);
		CHECK_REMOVE(it.equip, EQP_HEAD_LOW|EQP_COSTUME_HEAD_LOW, head_bottom, 4);
		CHECK_REMOVE(it.equip, EQP_GARMENT|EQP_COSTUME_GARMENT, robe, 5);
	}

#undef CHECK_REMOVE

	// Update player's view
	if (j) {
		StringBuf buf2;
		StringBuf_Init(&buf2);
		StringBuf_Printf(&buf2, "UPDATE `%s` SET %s WHERE `char_id`='%d'", schema_config.char_db, StringBuf_Value(&buf), char_id);

		if( SQL_ERROR == stmt.PrepareStr(StringBuf_Value(&buf2)) ||
			SQL_ERROR == stmt.Execute() )
		{
			SqlStmt_ShowDebug(stmt);
			return false;
		}
	}

	return true;
}

/**
 * ZI 0x3056 <char_id>.L <account_id>.L <guild_id>.W
 * Pulls guild bound items for offline characters
 * @author [Akinari]
 */
bool mapif_parse_itembound_retrieve(int32 fd)
{
	int32 guild_id = RFIFOW(fd,10);
	uint32 char_id = RFIFOL(fd,2), account_id = RFIFOL(fd,6);
	std::shared_ptr<std::vector<struct item>> items = std::make_shared<std::vector<struct item>>();

	char_set_session_flag(account_id, 1);

	char_save_run( account_id, [items, char_id]( Sql* handle ){
		return char_save_transaction( handle, [&](){
			return itembound_retrieve( handle, char_id, *items );
		} );
	}, [items, fd, char_id, account_id, guild_id]( bool success ){
		if( success ){
			ShowInfo("Found '" CL_WHITE "%" PRIuPTR CL_RESET "' guild bound item(s) from CID = " CL_WHITE "%d" CL_RESET ", AID = %d, Guild ID = " CL_WHITE "%d" CL_RESET ".\n", items->size(), char_id, account_id, guild_id);
		}

		if( !success || items->empty() ){
			mapif_itembound_ack(fd,account_id,guild_id);
			return;
		}

		// Send the deleted items to map-server to store them in guild storage [Cydh]
		mapif_itembound_store2gstorage( fd, guild_id, items->data(), static_cast<uint16>( items->size() ) );
		char_unset_session_flag(account_id, 1);
	} );

	return true;
}
#endif

/*==========================================
 * Storages (Inventory/Storage/Cart)
 *------------------------------------------*/

/**
 * Sending inventory/cart/storage data to player
 * IZ 0x388a <size>.W <type>.B <account_id>.L <result>.B <inventory>.?B
 * @param fd
 * @param account_id
 * @param type
 * @param entries Inventory/cart/storage entries
 * @param result
 */
void mapif_storage_data_loaded(int32 fd, uint32 account_id, char type, struct s_storage* entries, bool result) {
	uint16 size = sizeof(struct s_storage) + 10;
	
	WFIFOHEAD(fd, size);
	WFIFOW(fd, 0) = 0x388a;
	WFIFOW(fd, 2) = size;
	WFIFOB(fd, 4) = type;
	WFIFOL(fd, 5) = account_id;
	WFIFOB(fd, 9) = result;
	memcpy(WFIFOP(fd, 10), entries, sizeof(struct s_storage));
	WFIFOSET(fd, size);
}

/**
 * Tells player if inventory/cart/storage is saved
 * IZ 0x388b <account_id>.L <result>.B <type>.B
 * @param fd
 * @param account_id
 * @param char_id
 * @param success
 * @param type
 * @param stor_id
 */
void mapif_storage_saved(int32 fd, uint32 account_id, uint32 char_id, bool success, char type, uint8 stor_id) {
	WFIFOHEAD(fd,9);
	WFIFOW(fd, 0) = 0x388b;
	WFIFOL(fd, 2) = account_id;
	WFIFOB(fd, 6) = success;
	WFIFOB(fd, 7) = type;
	WFIFOB(fd, 8) = stor_id;
	WFIFOSET(fd,9);
}

/**
 * Requested inventory/cart/storage data for a player
 * ZI 0x308a <type>.B <account_id>.L <char_id>.L <storage_id>.B <mode>.B
 * @param fd
 */
bool mapif_parse_StorageLoad(int32 fd) {
	uint32 aid, cid;
	int32 type;
	uint8 mode;
	std::shared_ptr<struct s_storage> stor = std::make_shared<struct s_storage>();

	type = RFIFOB(fd,2);
	aid = RFIFOL(fd,3);
	cid = RFIFOL(fd,7);
	stor->stor_id = RFIFOB(fd,11);

	mode = RFIFOB(fd, 12);
	stor->state.put = (mode&STOR_MODE_PUT) ? 1 : 0;
	stor->state.get = (mode&STOR_MODE_GET) ? 1 : 0;

	//ShowInfo("Loading storage for AID=%d.\n", aid);
	char_save_run( aid, [stor, type, aid, cid]( Sql* handle ){
		switch (type) {
			case TABLE_INVENTORY:
				return inventory_fromsql(handle, cid, stor.get());
			case TABLE_STORAGE:
				return storage_fromsql(handle, aid, stor.get());
			case TABLE_CART:
				return cart_fromsql(handle, cid, stor.get());
			default:
				return false;
		}
	}, [stor, fd, type, aid]( bool success ){
		// The map-server could be gone
		if( chmapif_is_connected( fd ) ){
			mapif_storage_data_loaded(fd, aid, type, stor.get(), success);
		}
	} );

	return true;
}

/**
 * Asking to save player's inventory/cart/storage data
 * ZI 0x308b <size>.W <type>.B <account_id>.L <char_id>.L <entries>.?B
 * @param fd
 */
bool mapif_parse_StorageSave(int32 fd) {
	int32 aid, cid, type;

	type = RFIFOB(fd, 4);
	aid = RFIFOL(fd, 5);
	cid = RFIFOL(fd, 9);

	if( type != TABLE_INVENTORY && type != TABLE_STORAGE && type != TABLE_CART ){
		mapif_storage_saved(fd, aid, cid, false, type, 0);
		return true;
	}

	std::shared_ptr<struct s_storage> stor = std::make_shared<struct s_storage>();

	memcpy(stor.get(), RFIFOP(fd, 13), sizeof(struct s_storage));

	uint8 stor_id = stor->stor_id;

	// If the map-server asks for the data now, it already gets the saved one
	mapif_storage_saved(fd, aid, cid, true, type, stor_id);

	//ShowInfo("Saving storage data for AID=%d.\n", aid);
	char_save_run( aid, [stor, type, aid, cid]( Sql* handle ){
		switch(type){
			case TABLE_INVENTORY:
				return inventory_tosql(handle, cid, stor.get()) == 0;
			case TABLE_STORAGE:
				return storage_tosql(handle, aid, stor.get()) == 0;
			default:
				return cart_tosql(handle, cid, stor.get()) == 0;
		}
	}, [type, aid, cid, stor_id]( bool success ){
		if( success ){
			return;
		}

		// The map-server of the player has to save it again
		for( const auto& server : map_server ){
			if( session_isValid( server.fd ) ){
				mapif_storage_saved(server.fd, aid, cid, false, type, stor_id);
			}
		}
	} );

	return true;
}


/*==========================================
 * Parse packet from map-server
 *------------------------------------------*/
bool inter_storage_parse_frommap(int32 fd)
{
	switch(RFIFOW(fd,0)){
		case 0x3018: mapif_parse_LoadGuildStorage(fd); break;
		case 0x3019: mapif_parse_SaveGuildStorage(fd); break;
#ifdef BOUND_ITEMS
		case 0x3056: mapif_parse_itembound_retrieve(fd); break;
#endif
		case 0x308a: mapif_parse_StorageLoad(fd); break;
		case 0x308b: mapif_parse_StorageSave(fd); break;
		default:
			return false;
	}
	return true;
}
