// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "socket_ipban.hpp"

#include <cstdlib>
#include <cstring>
#include <string>

#include "cbasetypes.hpp"
#include "showmsg.hpp"
#include "socket.hpp"
#include "sql.hpp"
#include "strlib.hpp"
#include "timer.hpp"

std::string ipban_db_hostname = "127.0.0.1";
uint16 ipban_db_port = 3306;
std::string ipban_db_username = "ragnarok";
std::string ipban_db_password = "";
std::string ipban_db_database = "ragnarok";
std::string ipban_codepage = "";
std::string ipban_table = "ipbanlist";
/// perform IP blocking (via contents of `ipbanlist`)?
bool ipban_enabled = true;
/// interval (in seconds) to clean up expired IP bans
static uint32 ipban_cleanup_interval = 60;

// globals
static Sql* sql_handle = nullptr;
static int32 cleanup_timer_id = INVALID_TIMER;
static bool ipban_inited = false;

//early declaration
TIMER_FUNC(ipban_cleanup);

/**
 * Check if ip is in the active bans list.
 * @param ip: ipv4 ip to check if ban
 * @return true if found or error, false if not in list
 */
bool ipban_check(uint32 ip) {
	char* data = nullptr;
	int32 matches;

	if( !ipban_enabled )
		return false;// ipban disabled

	if( SQL_ERROR == Sql_Query(sql_handle, "SELECT count(*) FROM `%s` WHERE `rtime` > NOW() AND `list` = '%s'",
		ipban_table.c_str(), ip2str( ip ) ) )
	{
		Sql_ShowDebug(sql_handle);
		// close connection because we can't verify their connectivity.
		return true;
	}

	if( SQL_ERROR == Sql_NextRow(sql_handle) )
		return true;// Shouldn't happen, but just in case...

	Sql_GetData(sql_handle, 0, &data, nullptr);
	matches = atoi(data);
	Sql_FreeResult(sql_handle);

	return( matches > 0 );
}

/**
 * Creates an ipv4 ban entry.
 * 
 * @param ip ipv4 address to ban
 * @param reason why this ipv4 address was banned
 * @param minutes how many minutes this ipv4 address will be banned or 0 for unlimited
 */
bool ipban_create( uint32 ip, const char* reason, uint32 minutes ){
	if( !ipban_enabled ){
		// ipban disabled
		return false;
	}

	// Unlimited ban
	if( minutes == 0 ){
		if( SQL_ERROR == Sql_Query( sql_handle, "INSERT INTO `%s`(`list`,`btime`,`rtime`,`reason`) VALUES ('%s', NOW(), '9999-12-31 23:59:59', '%s')",
			ipban_table.c_str(), ip2str( ip ), reason ) ){
			Sql_ShowDebug( sql_handle );
			return false;
		}
	}else{
		if( SQL_ERROR == Sql_Query( sql_handle, "INSERT INTO `%s`(`list`,`btime`,`rtime`,`reason`) VALUES ('%s', NOW(), NOW() +  INTERVAL %d MINUTE, '%s')",
			ipban_table.c_str(), ip2str( ip ), minutes, reason ) ){
			Sql_ShowDebug( sql_handle );
			return false;
		}
	}

	return true;
}

/**
 * Timered function to remove expired bans.
 *  Request all characters to update their registered ip and transmit their new ip.
 *  Performed each ip_sync_interval.
 * @param tid: timer id
 * @param tick: tick of execution
 * @param id: unused
 * @param data: unused
 * @return 0
 */
TIMER_FUNC(ipban_cleanup){
	if( !ipban_enabled )
		return 0;// ipban disabled

	if( SQL_ERROR == Sql_Query(sql_handle, "DELETE FROM `%s` WHERE `rtime` <= NOW()", ipban_table.c_str()) )
		Sql_ShowDebug(sql_handle);

	return 0;
}

/**
 * Read configuration options.
 * @param key: config keyword
 * @param value: config value for keyword
 * @return true if successful, false if config not complete or server already running
 */
bool ipban_config_read(const char* key, const char* value) {
	const char* signature;

	if( ipban_inited )
		return false;// settings can only be changed before init

	signature = "ipban_db_";
	if( strncmpi(key, signature, strlen(signature)) == 0 )
	{
		key += strlen(signature);
		if( strcmpi(key, "ip") == 0 )
			ipban_db_hostname = value;
		else
		if( strcmpi(key, "port") == 0 )
			ipban_db_port = (uint16)strtoul( value, nullptr, 10 );
		else
		if( strcmpi(key, "id") == 0 )
			ipban_db_username = value;
		else
		if( strcmpi(key, "pw") == 0 )
			ipban_db_password = value;
		else
		if( strcmpi(key, "db") == 0 )
			ipban_db_database = value;
		else
			return false;// not found
		return true;
	}

	signature = "ipban_";
	if( strncmpi(key, signature, strlen(signature)) == 0 )
	{
		key += strlen(signature);
		if( strcmpi(key, "codepage") == 0 )
			ipban_codepage = value;
		else
		if( strcmpi(key, "ipban_table") == 0 )
			ipban_table = value;
		else
		if( strcmpi(key, "enable") == 0 )
			ipban_enabled = (config_switch(value) != 0);
		else
		if( strcmpi(key, "cleanup_interval") == 0 )
			ipban_cleanup_interval = (uint32)atoi(value);
		else
			return false;// not found
		return true;
	}

	return false;// not found
}


/// Constructor destructor

/**
 * Initialize the module.
 * Launched at login-serv start, create db or other long scope variable here.
 */
void ipban_init(void) {
	ipban_inited = true;

	if( !ipban_enabled )
		return;// ipban disabled

	// establish connections
	sql_handle = Sql_Malloc();
	if( SQL_ERROR == Sql_Connect(sql_handle, ipban_db_username.c_str(), ipban_db_password.c_str(), ipban_db_hostname.c_str(), ipban_db_port, ipban_db_database.c_str()) )
	{
		ShowError("Couldn't connect with uname='%s',host='%s',port='%hu',database='%s'\n",
			ipban_db_username.c_str(), ipban_db_hostname.c_str(), ipban_db_port, ipban_db_database.c_str());
		Sql_ShowDebug(sql_handle);
		Sql_Free(sql_handle);
		exit(EXIT_FAILURE);
	}

	ShowInfo("Ipban connection made.\n");

	if( !ipban_codepage.empty() && SQL_ERROR == Sql_SetEncoding(sql_handle, ipban_codepage.c_str()) )
		Sql_ShowDebug(sql_handle);

	if( ipban_cleanup_interval > 0 )
	{ // set up periodic cleanup of connection history and active bans
		add_timer_func_list(ipban_cleanup, "ipban_cleanup");
		cleanup_timer_id = add_timer_interval(gettick()+10, ipban_cleanup, 0, 0, ipban_cleanup_interval*1000);
	} else // make sure it gets cleaned up on login-server start regardless of interval-based cleanups
		ipban_cleanup(0,0,0,0);
}

/**
 * Destroy the module.
 * Launched at login-serv end, cleanup db connection or other thing here.
 */
void ipban_final(void) {
	if( !ipban_enabled )
		return;// ipban disabled

	if( ipban_cleanup_interval > 0 )
		// release data
		delete_timer(cleanup_timer_id, ipban_cleanup);

	ipban_cleanup(0,0,0,0); // always clean up on login-server stop

	// close connections
	Sql_Free(sql_handle);
	sql_handle = nullptr;
}
