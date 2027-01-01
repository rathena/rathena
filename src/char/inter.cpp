// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#include "inter.hpp"

#include <cstdlib>
#include <cstring>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <iterator>
#include <vector>

#include <sys/stat.h> // for stat/lstat/fstat - [Dekamaster/Ultimate GM Tool]

#include <common/cbasetypes.hpp>
#include <common/database.hpp>
#include <common/malloc.hpp>
#include <common/showmsg.hpp>
#include <common/socket.hpp>
#include <common/sqlthreads.hpp>
#include <common/strlib.hpp>
#include <common/timer.hpp>

#include "char.hpp"
#include "char_logif.hpp"
#include "char_mapif.hpp"
#include "inter.hpp"
#include "int_achievement.hpp"
#include "int_auction.hpp"
#include "int_clan.hpp"
#include "int_elemental.hpp"
#include "int_guild.hpp"
#include "int_homun.hpp"
#include "int_mail.hpp"
#include "int_mercenary.hpp"
#include "int_party.hpp"
#include "int_pet.hpp"
#include "int_quest.hpp"
#include "int_storage.hpp"

using namespace rathena;

std::string cfgFile = "inter_athena.yml"; ///< Inter-Config file
InterServerDatabase interServerDb;

#define WISDATA_TTL (60*1000)	//Wis data Time To Live (60 seconds)

Sql* sql_handle = nullptr;	///Link to mysql db, connection FD
// Writes the logs to the database, nullptr if the main loop does it
static std::unique_ptr<SqlThreads> log_threads;

int32 char_server_port = 3306;
std::string char_server_ip = "127.0.0.1";
std::string char_server_id = "ragnarok";
std::string char_server_pw = ""; // Allow user to send empty password (bugreport:7787)
std::string char_server_db = "ragnarok";
std::string default_codepage = ""; //Feature by irmin.
uint32 party_share_level = 10;

/// Received packet Lengths from map-server
int32 inter_recv_packet_length[] = {
	-1,-1, 7,-1, -1,13,36, (2+4+4+4+NAME_LENGTH),  0,-1, 0, 0,  0, 0,  0, 0,	// 3000-
	 6,-1, 0, 0,  0, 0, 0, 0, 10,-1, 0, 0,  0, 0,  0, 0,	// 3010-
	-1,10,-1,14, 15+NAME_LENGTH,17+MAP_NAME_LENGTH_EXT, 6,-1, 14,14, 6, 0,  0, 0,  0, 0,	// 3020- Party
	-1, 6,-1,-1, 55,19, 6,-1, 14,-1,-1,-1, 18,19,186,-1,	// 3030-
	-1, 9,10, 0,  0, 0, 0, 0,  8,10,11,10, 10,-1,6+NAME_LENGTH, 0,	// 3040-
	-1,-1,10,10,  0,-1,12, 0,  0, 0, 0, 0,  0, 0,  0, 0,	// 3050-  Auction System [Zephyrus]
	 6,-1, 6,-1, 16+NAME_LENGTH+ACHIEVEMENT_NAME_LENGTH, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0,	// 3060-  Quest system [Kevin] [Inkfish] / Achievements [Aleos]
	-1,10, 6,-1,  0, 0, 0, 0,  0, 0, 0, 0, -1,10,  6,-1,	// 3070-  Mercenary packets [Zephyrus], Elemental packets [pakpil]
	52,14,-1, 6,  0, 0, 0, 0,  0, 0,13,-1,  0, 0,  0, 0,	// 3080-  Pet System, Storage
	-1,10,-1, 6,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0,	// 3090-  Homunculus packets [albator]
	 2,-1, 6, 6,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0,  0, 0,	// 30A0-  Clan packets
};

#ifndef WHISPER_MESSAGE_SIZE
	#define WHISPER_MESSAGE_SIZE 512
#endif

struct WisData {
	int32 id, fd, count, len, gmlvl;
	t_tick tick;
	char src[NAME_LENGTH], dst[NAME_LENGTH], msg[WHISPER_MESSAGE_SIZE];
};

// int32 wis_id -> struct WisData*
static std::unordered_map<int32, std::shared_ptr<struct WisData>> wis_db;

/* from pc.cpp due to @accinfo. any ideas to replace this crap are more than welcome. */
const char* job_name(int32 class_) {
	switch (class_) {
		case JOB_NOVICE:
		case JOB_SWORDMAN:
		case JOB_MAGE:
		case JOB_ARCHER:
		case JOB_ACOLYTE:
		case JOB_MERCHANT:
		case JOB_THIEF:
			return msg_txt(JOB_NOVICE+class_);

		case JOB_KNIGHT:
		case JOB_PRIEST:
		case JOB_WIZARD:
		case JOB_BLACKSMITH:
		case JOB_HUNTER:
		case JOB_ASSASSIN:
			return msg_txt(7 - JOB_KNIGHT+class_);

		case JOB_KNIGHT2:
			return msg_txt(7);

		case JOB_CRUSADER:
		case JOB_MONK:
		case JOB_SAGE:
		case JOB_ROGUE:
		case JOB_ALCHEMIST:
		case JOB_BARD:
		case JOB_DANCER:
			return msg_txt(13 - JOB_CRUSADER+class_);

		case JOB_CRUSADER2:
			return msg_txt(13);

		case JOB_WEDDING:
		case JOB_SUPER_NOVICE:
		case JOB_GUNSLINGER:
		case JOB_NINJA:
		case JOB_XMAS:
			return msg_txt(20 - JOB_WEDDING+class_);

		case JOB_SUMMER:
		case JOB_SUMMER2:
			return msg_txt(71);

		case JOB_HANBOK:
		case JOB_OKTOBERFEST:
			return msg_txt(105 - JOB_HANBOK+class_);

		case JOB_NOVICE_HIGH:
		case JOB_SWORDMAN_HIGH:
		case JOB_MAGE_HIGH:
		case JOB_ARCHER_HIGH:
		case JOB_ACOLYTE_HIGH:
		case JOB_MERCHANT_HIGH:
		case JOB_THIEF_HIGH:
			return msg_txt(25 - JOB_NOVICE_HIGH+class_);

		case JOB_LORD_KNIGHT:
		case JOB_HIGH_PRIEST:
		case JOB_HIGH_WIZARD:
		case JOB_WHITESMITH:
		case JOB_SNIPER:
		case JOB_ASSASSIN_CROSS:
			return msg_txt(32 - JOB_LORD_KNIGHT+class_);

		case JOB_LORD_KNIGHT2:
			return msg_txt(32);

		case JOB_PALADIN:
		case JOB_CHAMPION:
		case JOB_PROFESSOR:
		case JOB_STALKER:
		case JOB_CREATOR:
		case JOB_CLOWN:
		case JOB_GYPSY:
			return msg_txt(38 - JOB_PALADIN + class_);

		case JOB_PALADIN2:
			return msg_txt(38);

		case JOB_BABY:
		case JOB_BABY_SWORDMAN:
		case JOB_BABY_MAGE:
		case JOB_BABY_ARCHER:
		case JOB_BABY_ACOLYTE:
		case JOB_BABY_MERCHANT:
		case JOB_BABY_THIEF:
			return msg_txt(45 - JOB_BABY + class_);

		case JOB_BABY_KNIGHT:
		case JOB_BABY_PRIEST:
		case JOB_BABY_WIZARD:
		case JOB_BABY_BLACKSMITH:
		case JOB_BABY_HUNTER:
		case JOB_BABY_ASSASSIN:
			return msg_txt(52 - JOB_BABY_KNIGHT + class_);

		case JOB_BABY_KNIGHT2:
			return msg_txt(52);

		case JOB_BABY_CRUSADER:
		case JOB_BABY_MONK:
		case JOB_BABY_SAGE:
		case JOB_BABY_ROGUE:
		case JOB_BABY_ALCHEMIST:
		case JOB_BABY_BARD:
		case JOB_BABY_DANCER:
			return msg_txt(58 - JOB_BABY_CRUSADER + class_);

		case JOB_BABY_CRUSADER2:
			return msg_txt(58);

		case JOB_SUPER_BABY:
			return msg_txt(65);

		case JOB_TAEKWON:
			return msg_txt(66);
		case JOB_STAR_GLADIATOR:
		case JOB_STAR_GLADIATOR2:
			return msg_txt(67);
		case JOB_SOUL_LINKER:
			return msg_txt(68);

		case JOB_GANGSI:
		case JOB_DEATH_KNIGHT:
		case JOB_DARK_COLLECTOR:
			return msg_txt(72 - JOB_GANGSI+class_);

		case JOB_RUNE_KNIGHT:
		case JOB_WARLOCK:
		case JOB_RANGER:
		case JOB_ARCH_BISHOP:
		case JOB_MECHANIC:
		case JOB_GUILLOTINE_CROSS:
			return msg_txt(75 - JOB_RUNE_KNIGHT+class_);

		case JOB_RUNE_KNIGHT_T:
		case JOB_WARLOCK_T:
		case JOB_RANGER_T:
		case JOB_ARCH_BISHOP_T:
		case JOB_MECHANIC_T:
		case JOB_GUILLOTINE_CROSS_T:
			return msg_txt(75 - JOB_RUNE_KNIGHT_T+class_);

		case JOB_ROYAL_GUARD:
		case JOB_SORCERER:
		case JOB_MINSTREL:
		case JOB_WANDERER:
		case JOB_SURA:
		case JOB_GENETIC:
		case JOB_SHADOW_CHASER:
			return msg_txt(81 - JOB_ROYAL_GUARD+class_);

		case JOB_ROYAL_GUARD_T:
		case JOB_SORCERER_T:
		case JOB_MINSTREL_T:
		case JOB_WANDERER_T:
		case JOB_SURA_T:
		case JOB_GENETIC_T:
		case JOB_SHADOW_CHASER_T:
			return msg_txt(81 - JOB_ROYAL_GUARD_T+class_);

		case JOB_RUNE_KNIGHT2:
		case JOB_RUNE_KNIGHT_T2:
			return msg_txt(75);

		case JOB_ROYAL_GUARD2:
		case JOB_ROYAL_GUARD_T2:
			return msg_txt(81);

		case JOB_RANGER2:
		case JOB_RANGER_T2:
			return msg_txt(77);

		case JOB_MECHANIC2:
		case JOB_MECHANIC_T2:
			return msg_txt(79);

		case JOB_BABY_RUNE_KNIGHT:
		case JOB_BABY_WARLOCK:
		case JOB_BABY_RANGER:
		case JOB_BABY_ARCH_BISHOP:
		case JOB_BABY_MECHANIC:
		case JOB_BABY_GUILLOTINE_CROSS:
		case JOB_BABY_ROYAL_GUARD:
		case JOB_BABY_SORCERER:
		case JOB_BABY_MINSTREL:
		case JOB_BABY_WANDERER:
		case JOB_BABY_SURA:
		case JOB_BABY_GENETIC:
		case JOB_BABY_SHADOW_CHASER:
			return msg_txt(88 - JOB_BABY_RUNE_KNIGHT+class_);

		case JOB_BABY_RUNE_KNIGHT2:
			return msg_txt(88);

		case JOB_BABY_ROYAL_GUARD2:
			return msg_txt(94);

		case JOB_BABY_RANGER2:
			return msg_txt(90);

		case JOB_BABY_MECHANIC2:
			return msg_txt(92);

		case JOB_SUPER_NOVICE_E:
		case JOB_SUPER_BABY_E:
			return msg_txt(101 - JOB_SUPER_NOVICE_E+class_);

		case JOB_KAGEROU:
		case JOB_OBORO:
			return msg_txt(103 - JOB_KAGEROU+class_);

		case JOB_REBELLION:
			return msg_txt(106);

		case JOB_SUMMONER:
			return msg_txt(108);

		case JOB_BABY_SUMMONER:
			return msg_txt(109);

		case JOB_BABY_NINJA:
		case JOB_BABY_KAGEROU:
		case JOB_BABY_OBORO:
		case JOB_BABY_TAEKWON:
		case JOB_BABY_STAR_GLADIATOR:
		case JOB_BABY_SOUL_LINKER:
		case JOB_BABY_GUNSLINGER:
		case JOB_BABY_REBELLION:
			return msg_txt(110 - JOB_BABY_NINJA+class_);

		case JOB_BABY_STAR_GLADIATOR2:
		case JOB_STAR_EMPEROR:
		case JOB_SOUL_REAPER:
		case JOB_BABY_STAR_EMPEROR:
		case JOB_BABY_SOUL_REAPER:
			return msg_txt(114 - JOB_BABY_STAR_GLADIATOR2 + class_);

		case JOB_STAR_EMPEROR2:
			return msg_txt(118);

		case JOB_BABY_STAR_EMPEROR2:
			return msg_txt(120);

		case JOB_DRAGON_KNIGHT:
		case JOB_MEISTER:
		case JOB_SHADOW_CROSS:
		case JOB_ARCH_MAGE:
		case JOB_CARDINAL:
		case JOB_WINDHAWK:
		case JOB_IMPERIAL_GUARD:
		case JOB_BIOLO:
		case JOB_ABYSS_CHASER:
		case JOB_ELEMENTAL_MASTER:
		case JOB_INQUISITOR:
		case JOB_TROUBADOUR:
		case JOB_TROUVERE:
			return msg_txt( 122 - JOB_DRAGON_KNIGHT + class_ );

		case JOB_WINDHAWK2:
			return msg_txt( 127 );

		case JOB_MEISTER2:
			return msg_txt( 123 );

		case JOB_DRAGON_KNIGHT2:
			return msg_txt( 122 );

		case JOB_IMPERIAL_GUARD2:
			return msg_txt( 128 );

		case JOB_SKY_EMPEROR:
		case JOB_SOUL_ASCETIC:
		case JOB_SHINKIRO:
		case JOB_SHIRANUI:
		case JOB_NIGHT_WATCH:
		case JOB_HYPER_NOVICE:
		case JOB_SPIRIT_HANDLER:
			return msg_txt( 135 - JOB_SKY_EMPEROR + class_ );

		case JOB_SKY_EMPEROR2:
			return msg_txt( 135 );

		default:
			return msg_txt(199);
	}
}

/**
  * [Dekamaster/Nightroad]
  **/
const char * geoip_countryname[253] = {"Unknown","Asia/Pacific Region","Europe","Andorra","United Arab Emirates","Afghanistan","Antigua and Barbuda","Anguilla","Albania","Armenia","Netherlands Antilles",
		"Angola","Antarctica","Argentina","American Samoa","Austria","Australia","Aruba","Azerbaijan","Bosnia and Herzegovina","Barbados",
		"Bangladesh","Belgium","Burkina Faso","Bulgaria","Bahrain","Burundi","Benin","Bermuda","Brunei Darussalam","Bolivia",
		"Brazil","Bahamas","Bhutan","Bouvet Island","Botswana","Belarus","Belize","Canada","Cocos (Keeling) Islands","Congo, The Democratic Republic of the",
		"Central African Republic","Congo","Switzerland","Cote D'Ivoire","Cook Islands","Chile","Cameroon","China","Colombia","Costa Rica",
		"Cuba","Cape Verde","Christmas Island","Cyprus","Czech Republic","Germany","Djibouti","Denmark","Dominica","Dominican Republic",
		"Algeria","Ecuador","Estonia","Egypt","Western Sahara","Eritrea","Spain","Ethiopia","Finland","Fiji",
		"Falkland Islands (Malvinas)","Micronesia, Federated States of","Faroe Islands","France","France, Metropolitan","Gabon","United Kingdom","Grenada","Georgia","French Guiana",
		"Ghana","Gibraltar","Greenland","Gambia","Guinea","Guadeloupe","Equatorial Guinea","Greece","South Georgia and the South Sandwich Islands","Guatemala",
		"Guam","Guinea-Bissau","Guyana","Hong Kong","Heard Island and McDonald Islands","Honduras","Croatia","Haiti","Hungary","Indonesia",
		"Ireland","Israel","India","British Indian Ocean Territory","Iraq","Iran, Islamic Republic of","Iceland","Italy","Jamaica","Jordan",
		"Japan","Kenya","Kyrgyzstan","Cambodia","Kiribati","Comoros","Saint Kitts and Nevis","Korea, Democratic People's Republic of","Korea, Republic of","Kuwait",
		"Cayman Islands","Kazakhstan","Lao People's Democratic Republic","Lebanon","Saint Lucia","Liechtenstein","Sri Lanka","Liberia","Lesotho","Lithuania",
		"Luxembourg","Latvia","Libyan Arab Jamahiriya","Morocco","Monaco","Moldova, Republic of","Madagascar","Marshall Islands","Macedonia","Mali",
		"Myanmar","Mongolia","Macau","Northern Mariana Islands","Martinique","Mauritania","Montserrat","Malta","Mauritius","Maldives",
		"Malawi","Mexico","Malaysia","Mozambique","Namibia","New Caledonia","Niger","Norfolk Island","Nigeria","Nicaragua",
		"Netherlands","Norway","Nepal","Nauru","Niue","New Zealand","Oman","Panama","Peru","French Polynesia",
		"Papua New Guinea","Philippines","Pakistan","Poland","Saint Pierre and Miquelon","Pitcairn Islands","Puerto Rico","Palestinian Territory","Portugal","Palau",
		"Paraguay","Qatar","Reunion","Romania","Russian Federation","Rwanda","Saudi Arabia","Solomon Islands","Seychelles","Sudan",
		"Sweden","Singapore","Saint Helena","Slovenia","Svalbard and Jan Mayen","Slovakia","Sierra Leone","San Marino","Senegal","Somalia","Suriname",
		"Sao Tome and Principe","El Salvador","Syrian Arab Republic","Swaziland","Turks and Caicos Islands","Chad","French Southern Territories","Togo","Thailand",
		"Tajikistan","Tokelau","Turkmenistan","Tunisia","Tonga","Timor-Leste","Turkey","Trinidad and Tobago","Tuvalu","Taiwan",
		"Tanzania, United Republic of","Ukraine","Uganda","United States Minor Outlying Islands","United States","Uruguay","Uzbekistan","Holy See (Vatican City State)","Saint Vincent and the Grenadines","Venezuela",
		"Virgin Islands, British","Virgin Islands, U.S.","Vietnam","Vanuatu","Wallis and Futuna","Samoa","Yemen","Mayotte","Serbia","South Africa",
		"Zambia","Montenegro","Zimbabwe","Anonymous Proxy","Satellite Provider","Other","Aland Islands","Guernsey","Isle of Man","Jersey",
		"Saint Barthelemy","Saint Martin"};
unsigned char *geoip_cache;
void geoip_readdb(void){
	struct stat bufa;
	FILE *db=fopen("./db/GeoIP.dat","rb");
	fstat(fileno(db), &bufa);
	geoip_cache = (unsigned char *) aMalloc(sizeof(unsigned char) * bufa.st_size);
	if(fread(geoip_cache, sizeof(unsigned char), bufa.st_size, db) != bufa.st_size) { ShowError("geoip_cache reading didn't read all elements \n"); }
	fclose(db);
	ShowStatus("Finished Reading " CL_GREEN "GeoIP" CL_RESET " Database.\n");
}
/* [Dekamaster/Nightroad] */
/* There are millions of entries in GeoIP and it has its own algorithm to go quickly through them */
const char* geoip_getcountry(uint32 ipnum){
	int32 depth;
	uint32 x;
	uint32 offset = 0;

	for (depth = 31; depth >= 0; depth--) {
		const unsigned char *buf;
		buf = geoip_cache + (long)6 *offset;
		if (ipnum & (1 << depth)) {
			/* Take the right-hand branch */
			x =   (buf[3*1 + 0] << (0*8))
				+ (buf[3*1 + 1] << (1*8))
				+ (buf[3*1 + 2] << (2*8));
		} else {
			/* Take the left-hand branch */
			x =   (buf[3*0 + 0] << (0*8))
				+ (buf[3*0 + 1] << (1*8))
				+ (buf[3*0 + 2] << (2*8));
		}
		if (x >= 16776960) {
			x=x-16776960;
			return geoip_countryname[x];
		}
		offset = x;
	}
	return geoip_countryname[0];
}
/* sends a mesasge to map server (fd) to a user (u_fd) although we use fd we keep aid for safe-check */
/* extremely handy I believe it will serve other uses in the near future */
void inter_to_fd(int32 fd, int32 u_fd, int32 aid, char* msg, ...) {
	char msg_out[512];
	va_list ap;
	int32 len = 1;/* yes we start at 1 */

	va_start(ap,msg);
		len += vsnprintf(msg_out, 512, msg, ap);
	va_end(ap);

	WFIFOHEAD(fd,12 + len);

	WFIFOW(fd,0) = 0x3807;
	WFIFOW(fd,2) = 12 + (uint16)len;
	WFIFOL(fd,4) = u_fd;
	WFIFOL(fd,8) = aid;
	safestrncpy(WFIFOCP(fd,12), msg_out, len);

	WFIFOSET(fd,12 + len);

	return;
}

/**
 * Transmit the result of a account_information request from map-serv, with type 1
 * @param fd : map-serv link
 * @param u_fd : player fd to send info to
 * @param acc_id : id of player found
 * @param acc_name : name of player found
 */
void mapif_acc_info_ack(int32 fd, int32 u_fd, int32 acc_id, const char* acc_name){
	WFIFOHEAD(fd,10 + NAME_LENGTH);
	WFIFOW(fd,0) = 0x3808;
	WFIFOL(fd,2) = u_fd;
	WFIFOL(fd,6) = acc_id;
	safestrncpy(WFIFOCP(fd,10),acc_name,NAME_LENGTH);
	WFIFOSET(fd,10 + NAME_LENGTH);
}

/// Character in the answer of an account information request
struct s_accinfo_char{
	uint32 account_id;
	uint32 char_id;
	int32 char_num;
	int32 class_;
	int32 base_level;
	int32 job_level;
	bool online;
	char name[NAME_LENGTH];
};

/// Reads the characters for an account information request. Runs in a thread
static bool inter_accinfo_load( Sql* handle, const std::string& condition, std::vector<s_accinfo_char>& characters ){
	characters.clear();

	if( SQL_ERROR == Sql_Query( handle, "SELECT `account_id`, `char_id`, `char_num`, `class`, `base_level`, `job_level`, `online`, `name` FROM `%s` WHERE %s", schema_config.char_db, condition.c_str() ) ){
		Sql_ShowDebug( handle );
		return false;
	}

	while( SQL_SUCCESS == Sql_NextRow( handle ) ){
		s_accinfo_char character = {};
		char* data;

		Sql_GetData( handle, 0, &data, nullptr ); character.account_id = atoi( data );
		Sql_GetData( handle, 1, &data, nullptr ); character.char_id = atoi( data );
		Sql_GetData( handle, 2, &data, nullptr ); character.char_num = atoi( data );
		Sql_GetData( handle, 3, &data, nullptr ); character.class_ = atoi( data );
		Sql_GetData( handle, 4, &data, nullptr ); character.base_level = atoi( data );
		Sql_GetData( handle, 5, &data, nullptr ); character.job_level = atoi( data );
		Sql_GetData( handle, 6, &data, nullptr ); character.online = atoi( data ) != 0;
		Sql_GetData( handle, 7, &data, nullptr ); safestrncpy( character.name, data, sizeof( character.name ) );

		characters.push_back( character );
	}

	Sql_FreeResult( handle );

	return true;
}

/// Asks the login-server for the data of the account
static void inter_accinfo_login( int32 fd, int32 u_fd, int32 u_aid, uint32 account_id ){
	if (!account_id || chlogif_req_accinfo(fd, u_fd, u_aid, account_id) != 1) {
		inter_to_fd(fd, u_fd, u_aid, (char *)msg_txt(213)); // An error occurred, bother your admin about it.
	}
}

/**
 * Receive a account_info request from map-serv
 * @author : [Dekamaster/Nightroad]
 * @param fd : map-serv link
 */
void mapif_parse_accinfo(int32 fd) {
	int32 u_fd = RFIFOL(fd,2), u_aid = RFIFOL(fd,6);
	char query[NAME_LENGTH];

	safestrncpy(query, RFIFOCP(fd,14), NAME_LENGTH);

	uint32 account_id = atoi(query);

	if( account_id >= START_ACCOUNT_NUM ){
		inter_accinfo_login( fd, u_fd, u_aid, account_id );
		return;
	}

	// is string
	std::string name = query;
	std::shared_ptr<std::vector<s_accinfo_char>> characters = std::make_shared<std::vector<s_accinfo_char>>();

	char_save_run( 0, [name, characters]( Sql* handle ){
		char esc_name[NAME_LENGTH*2+1];

		Sql_EscapeString( handle, esc_name, name.c_str() );

		return inter_accinfo_load( handle, "`name` LIKE '" + std::string( esc_name ) + "' LIMIT 10", *characters );
	}, [fd, u_fd, u_aid, name, characters]( bool success ){
		// The map-server could be gone after a database thread was finished
		if( !chmapif_is_connected( fd ) ){
			return;
		}

		if( !success ){
			inter_to_fd(fd, u_fd, u_aid, (char *)msg_txt(213)); // An error occurred, bother your admin about it.
		}else if( characters->empty() ){
			inter_to_fd(fd, u_fd, u_aid, (char *)msg_txt(212), name.c_str()); // No matches were found for your criteria, '%s'
		}else if( characters->size() == 1 ){ //we found a perfect match
			/* if we have a single match then ask login-server to fetch the `login` record */
			inter_accinfo_login( fd, u_fd, u_aid, characters->front().account_id );
		}else{ // more than one, listing... [Dekamaster/Nightroad]
			inter_to_fd(fd, u_fd, u_aid, (char *)msg_txt(214), static_cast<int32>( characters->size() )); // Your query returned the following %d results, please be more specific...

			for( const s_accinfo_char& character : *characters ){
				inter_to_fd(fd, u_fd, u_aid, (char *)msg_txt(215), character.account_id, character.name, job_name(character.class_), character.base_level, character.job_level, character.online?"Online":"Offline"); // [AID: %d] %s | %s | Level: %d/%d | %s
			}
		}
	} );
}

/**
 * Show account info from login-server to user
 */
void mapif_accinfo_ack( bool success, int32 map_fd, int32 u_fd, int32 u_aid, int32 account_id, int32 group_id, int32 logincount, int32 state, const char *email, const char *last_ip, const char *lastlogin, const char *birthdate, const char *userid ){
	
	if (map_fd <= 0 || !session_isActive(map_fd))
		return; // check if we have a valid fd

	if (!success) {
		inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(216), account_id); // No account with ID '%d' was found.
		return;
	}

	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(217), account_id); // -- Account %d --
	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(218), userid, group_id, state); // User: %s | GM Group: %d | State: %d
	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(221), email, birthdate); // Account e-mail: %s | Birthdate: %s
	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(222), last_ip, geoip_getcountry(str2ip(last_ip))); // Last IP: %s (%s)
	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(223), logincount, lastlogin); // This user has logged in %d times, the last time was at %s
	inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(224)); // -- Character Details --

	std::shared_ptr<std::vector<s_accinfo_char>> characters = std::make_shared<std::vector<s_accinfo_char>>();

	char_save_run( account_id, [account_id, characters]( Sql* handle ){
		return inter_accinfo_load( handle, "`account_id` = '" + std::to_string( account_id ) + "' ORDER BY `char_num` LIMIT " + std::to_string( MAX_CHARS ), *characters );
	}, [map_fd, u_fd, u_aid, characters]( bool success2 ){
		// The map-server could be gone after a database thread was finished
		if( !chmapif_is_connected( map_fd ) ){
			return;
		}

		if( !success2 ){
			inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(213)); // An error occurred, bother your admin about it.
		}else if( characters->empty() ){
			inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(226)); // This account doesn't have characters.
		}

		for( const s_accinfo_char& character : *characters ){
			inter_to_fd(map_fd, u_fd, u_aid, (char *)msg_txt(225), character.char_num, character.char_id, character.name, job_name(character.class_), character.base_level, character.job_level, character.online?"Online":"Offline"); // [Slot/CID: %d/%d] %s | %s | Level: %d/%d | %s
		}
	} );
}

/**
 * Handles save reg data from map server and distributes accordingly.
 *
 * @param val either str or int, depending on type
 * @param type false when int, true otherwise
 **/
static void inter_savereg(uint32 account_id, uint32 char_id, const char *key, uint32 index, int64 int_value, const char* string_value, bool is_string, std::vector<std::string>& queries )
{
	char esc_val[254*2+1];
	char esc_key[32*2+1];
	StringBuf buf;

	StringBuf_Init( &buf );

	Sql_EscapeString(sql_handle, esc_key, key);
	if( is_string && string_value ) {
		Sql_EscapeString(sql_handle, esc_val, string_value);
	}
	if( key[0] == '#' && key[1] == '#' ) { // global account reg
		if( session_isValid(login_fd) )
			chlogif_send_global_accreg( key, index, int_value, string_value, is_string );
		else {
			ShowError("Login server unavailable, can't perform update on '%s' variable for AID:%" PRIu32 " CID:%" PRIu32 "\n",key,account_id,char_id);
		}
	} else if ( key[0] == '#' ) { // local account reg
		if( is_string ) {
			if( string_value ) {
				StringBuf_Printf( &buf, "REPLACE INTO `%s` (`account_id`,`key`,`index`,`value`) VALUES ('%" PRIu32 "','%s','%" PRIu32 "','%s')", schema_config.acc_reg_str_table, account_id, esc_key, index, esc_val );
			} else {
				StringBuf_Printf( &buf, "DELETE FROM `%s` WHERE `account_id` = '%" PRIu32 "' AND `key` = '%s' AND `index` = '%" PRIu32 "' LIMIT 1", schema_config.acc_reg_str_table, account_id, esc_key, index );
			}
		} else {
			if( int_value ) {
				StringBuf_Printf( &buf, "REPLACE INTO `%s` (`account_id`,`key`,`index`,`value`) VALUES ('%" PRIu32 "','%s','%" PRIu32 "','%" PRId64 "')", schema_config.acc_reg_num_table, account_id, esc_key, index, int_value );
			} else {
				StringBuf_Printf( &buf, "DELETE FROM `%s` WHERE `account_id` = '%" PRIu32 "' AND `key` = '%s' AND `index` = '%" PRIu32 "' LIMIT 1", schema_config.acc_reg_num_table, account_id, esc_key, index );
			}
		}
	} else { /* char reg */
		if( is_string ) {
			if( string_value ) {
				StringBuf_Printf( &buf, "REPLACE INTO `%s` (`char_id`,`key`,`index`,`value`) VALUES ('%" PRIu32 "','%s','%" PRIu32 "','%s')", schema_config.char_reg_str_table, char_id, esc_key, index, esc_val );
			} else {
				StringBuf_Printf( &buf, "DELETE FROM `%s` WHERE `char_id` = '%" PRIu32 "' AND `key` = '%s' AND `index` = '%" PRIu32 "' LIMIT 1", schema_config.char_reg_str_table, char_id, esc_key, index );
			}
		} else {
			if( int_value ) {
				StringBuf_Printf( &buf, "REPLACE INTO `%s` (`char_id`,`key`,`index`,`value`) VALUES ('%" PRIu32 "','%s','%" PRIu32 "','%" PRId64 "')", schema_config.char_reg_num_table, char_id, esc_key, index, int_value );
			} else {
				StringBuf_Printf( &buf, "DELETE FROM `%s` WHERE `char_id` = '%" PRIu32 "' AND `key` = '%s' AND `index` = '%" PRIu32 "' LIMIT 1", schema_config.char_reg_num_table, char_id, esc_key, index );
			}
		}
	}

	if( StringBuf_Length( &buf ) > 0 ){
		queries.push_back( StringBuf_Value( &buf ) );
	}
}

/// Loads the variables of a character or an account and creates the packets for the map-server. Runs in a thread.
static bool inter_accreg_load( Sql* handle, uint32 account_id, uint32 char_id, int32 type, std::vector<std::vector<uint8>>& packets ){
	char* data;

	// First the variables with a text, then the ones with a number
	for( bool is_string : { true, false } ){
		const char* table = type == 3 ? ( is_string ? schema_config.char_reg_str_table : schema_config.char_reg_num_table )
			: ( is_string ? schema_config.acc_reg_str_table : schema_config.acc_reg_num_table );

		if( SQL_ERROR == Sql_Query( handle, "SELECT `key`, `index`, `value` FROM `%s` WHERE `%s`='%" PRIu32 "'", table, type == 3 ? "char_id" : "account_id", type == 3 ? char_id : account_id ) ){
			Sql_ShowDebug( handle );
			return false;
		}

		std::vector<uint8> packet;
		uint16 count = 0;

		auto add = [&packet]( const void* value, size_t size ){
			packet.insert( packet.end(), static_cast<const uint8*>( value ), static_cast<const uint8*>( value ) + size );
		};
		auto add_string = [&packet, &add]( const char* value ){
			// won't be higher; the column sizes are 32 and 254
			size_t len = std::min<size_t>( strlen( value ) + 1, UINT8_MAX );

			packet.push_back( static_cast<uint8>( len ) );
			add( value, len - 1 );
			packet.push_back( 0 );
		};
		auto finish = [&]( int32 var_type ){
			WBUFW( packet.data(), 0 ) = 0x3804;
			WBUFW( packet.data(), 2 ) = static_cast<uint16>( packet.size() );
			WBUFL( packet.data(), 4 ) = account_id;
			WBUFL( packet.data(), 8 ) = char_id;
			WBUFB( packet.data(), 12 ) = var_type; // var type (only set when all vars have been sent, regardless of type)
			WBUFB( packet.data(), 13 ) = is_string;
			WBUFW( packet.data(), 14 ) = count;
			packets.push_back( std::move( packet ) );
			packet.assign( 16, 0 );
			count = 0;
		};

		packet.assign( 16, 0 );

		/**
		 * Vessel!
		 *
		 * str type
		 * { keyLength(B), key(<keyLength>), index(L), valLength(B), val(<valLength>) }
		 * int type
		 * { keyLength(B), key(<keyLength>), index(L), value(Q) }
		 **/
		while( SQL_SUCCESS == Sql_NextRow( handle ) ){
			Sql_GetData( handle, 0, &data, nullptr );
			add_string( data );

			Sql_GetData( handle, 1, &data, nullptr );
			uint32 index = static_cast<uint32>( atol( data ) );
			add( &index, sizeof( index ) );

			Sql_GetData( handle, 2, &data, nullptr );
			if( is_string ){
				add_string( data );
			}else{
				int64 value = strtoll( data, nullptr, 10 );

				add( &value, sizeof( value ) );
			}

			count++;

			if( packet.size() > 60000 ){
				finish( 0 );
			}
		}

		Sql_FreeResult( handle );
		finish( is_string ? 0 : type );
	}

	return true;
}

/// Loads the variables of a character or an account in a thread and sends them to the map-server
/// @param type: 3 = character, 2 = account
void inter_accreg_fromsql( uint32 account_id, uint32 char_id, int32 fd, int32 type ){
	std::shared_ptr<std::vector<std::vector<uint8>>> packets = std::make_shared<std::vector<std::vector<uint8>>>();

	char_save_run( account_id, [packets, account_id, char_id, type]( Sql* handle ){
		// It could run again
		packets->clear();

		return inter_accreg_load( handle, account_id, char_id, type, *packets );
	}, [packets, fd]( bool success ){
		if( !success || !chmapif_is_connected( fd ) ){
			return;
		}

		for( std::vector<uint8>& packet : *packets ){
			chmapif_send( fd, packet.data(), static_cast<uint32>( packet.size() ) );
		}
	} );
}

/*==========================================
 * read config file
 *------------------------------------------*/
int32 inter_config_read(const char* cfgName)
{
	char line[1024];
	FILE* fp;

	fp = fopen(cfgName, "r");
	if(fp == nullptr) {
		ShowError("File not found: %s\n", cfgName);
		return 1;
	}

	while(fgets(line, sizeof(line), fp)) {
		char w1[24], w2[1024];

		if (line[0] == '/' && line[1] == '/')
			continue;

		if (sscanf(line, "%23[^:]: %1023[^\r\n]", w1, w2) != 2)
			continue;

		if(!strcmpi(w1,"char_server_ip"))
			char_server_ip = w2;
		else if(!strcmpi(w1,"char_server_port"))
			char_server_port = atoi(w2);
		else if(!strcmpi(w1,"char_server_id"))
			char_server_id = w2;
		else if(!strcmpi(w1,"char_server_pw"))
			char_server_pw = w2;
		else if(!strcmpi(w1,"char_server_db"))
			char_server_db = w2;
		else if(!strcmpi(w1,"default_codepage"))
			default_codepage = w2;
		else if(!strcmpi(w1,"party_share_level"))
			party_share_level = (uint32)atof(w2);
		else if(!strcmpi(w1,"log_inter"))
			charserv_config.log_inter = atoi(w2);
		else if(!strcmpi(w1,"inter_server_conf"))
			cfgFile = w2;
		else if(!strcmpi(w1,"import"))
			inter_config_read(w2);
	}
	fclose(fp);

	ShowInfo ("Done reading %s.\n", cfgName);

	return 0;
}

// Save interlog into sql
void inter_log_query( const char* format, ... ){
	StringBuf buf;
	va_list args;

	StringBuf_Init( &buf );
	va_start( args, format );
	StringBuf_Vprintf( &buf, format, args );
	va_end( args );

	if( log_threads != nullptr ){
		log_threads->query( 0, StringBuf_Value( &buf ) );
	}else if( SQL_ERROR == Sql_QueryStr( sql_handle, StringBuf_Value( &buf ) ) ){
		Sql_ShowDebug( sql_handle );
	}
}

int32 inter_log(const char* fmt, ...)
{
	char str[255];
	char esc_str[sizeof(str)*2+1];// escaped str
	va_list ap;

	va_start(ap,fmt);
	vsnprintf(str, sizeof(str), fmt, ap);
	va_end(ap);

	Sql_EscapeStringLen(sql_handle, esc_str, str, strnlen(str, sizeof(str)));
	inter_log_query( "INSERT INTO `%s` (`time`, `log`) VALUES (FROM_UNIXTIME(%" PRId64 "),  '%s')", schema_config.interlog_db, static_cast<int64>( time( nullptr ) ), esc_str );

	return 0;
}

const std::string InterServerDatabase::getDefaultLocation(){
	return std::string(conf_path) + "/" + cfgFile;
}

/**
 * Reads and parses an entry from the inter_server.
 * @param node: YAML node containing the entry.
 * @return count of successfully parsed rows
 */
uint64 InterServerDatabase::parseBodyNode( const ryml::NodeRef& node ){
	uint32 id;

	if( !this->asUInt32( node, "ID", id ) ){
		return 0;
	}

	auto storage_table = this->find( id );
	bool existing = storage_table != nullptr;

	if( !existing ){
		if( !this->nodesExist( node, { "Name", "Table" } ) ){
			return 0;
		}

		storage_table = std::make_shared<s_storage_table>();

		storage_table->id = (uint8)id;
	}

	if( this->nodeExists( node, "Name" ) ){
		std::string name;

		if( !this->asString( node, "Name", name ) ){
			return 0;
		}

		safestrncpy( storage_table->name, name.c_str(), NAME_LENGTH );
	}

	if( this->nodeExists( node, "Table" ) ){
		std::string table;

		if( !this->asString( node, "Table", table ) ){
			return 0;
		}

		safestrncpy( storage_table->table, table.c_str(), DB_NAME_LEN );
	}

	if( this->nodeExists( node, "Max" ) ){
		uint16 max;

		if( !this->asUInt16( node, "Max", max ) ){
			return 0;
		}

		storage_table->max_num = max;
	}else{
		if( !existing ){
			storage_table->max_num = MAX_STORAGE;
		}
	}

	if( !existing ){
		this->put( storage_table->id, storage_table );
	}

	return 1;
}

// initialize
int32 inter_init_sql(const char *file)
{
	inter_config_read(file);

	//DB connection initialized
	sql_handle = Sql_Malloc();
	ShowInfo("Connect Character DB server.... (Character Server)\n");
	if( SQL_ERROR == Sql_Connect(sql_handle, char_server_id.c_str(), char_server_pw.c_str(), char_server_ip.c_str(), (uint16)char_server_port, char_server_db.c_str()))
	{
		ShowError("Couldn't connect with username = '%s', host = '%s', port = '%d', database = '%s'\n",
			char_server_id.c_str(), char_server_ip.c_str(), char_server_port, char_server_db.c_str());
		Sql_ShowDebug(sql_handle);
		Sql_Free(sql_handle);
		exit(EXIT_FAILURE);
	}

	if( !default_codepage.empty() ) {
		if( SQL_ERROR == Sql_SetEncoding(sql_handle, default_codepage.c_str()) )
			Sql_ShowDebug(sql_handle);
	}

	if( sql_threads > 0 ){
		log_threads = std::make_unique<SqlThreads>( "log" );

		if( !log_threads->start( 1, { char_server_ip, static_cast<uint16>( char_server_port ), char_server_id, char_server_pw, char_server_db, default_codepage } ) ){
			log_threads = nullptr;
		}
	}

	interServerDb.load();
	char_save_init( { char_server_ip, static_cast<uint16>( char_server_port ), char_server_id, char_server_pw, char_server_db, default_codepage } );
	inter_guild_sql_init();
	inter_storage_sql_init();
	inter_party_sql_init();
	inter_pet_sql_init();
	inter_homunculus_sql_init();
	inter_mercenary_sql_init();
	inter_elemental_sql_init();
	inter_mail_sql_init();
	inter_auction_sql_init();
	inter_clan_init();

	geoip_readdb();
	return 0;
}

// finalize
void inter_final(void)
{
	wis_db.clear();

	inter_guild_sql_final();
	inter_storage_sql_final();
	inter_party_sql_final();
	inter_pet_sql_final();
	inter_homunculus_sql_final();
	inter_mercenary_sql_final();
	inter_elemental_sql_final();
	inter_mail_sql_final();
	inter_auction_sql_final();
	inter_clan_final();

	if(geoip_cache) aFree(geoip_cache);

	log_threads = nullptr;
	
	return;
}

/**
 * IZ 0x388c <len>.W { <storage_table>.? }*?
 * Sends storage information to map-server
 * @param fd
 **/
void inter_Storage_sendInfo(int32 fd) {
	size_t offset = 4;
	size_t size = sizeof( struct s_storage_table );
	size_t len = offset + interServerDb.size() * size;

	// Send storage table information
	WFIFOHEAD(fd, len);
	WFIFOW(fd, 0) = 0x388c;
	WFIFOW( fd, 2 ) = static_cast<int16>( len );
	offset = 4;
	for( auto storage : interServerDb ){
		memcpy(WFIFOP(fd, offset), storage.second.get(), size);
		offset += size;
	}
	WFIFOSET(fd, len);
}

int32 inter_mapif_init(int32 fd)
{
	inter_Storage_sendInfo(fd);
	return 0;
}


//--------------------------------------------------------

// broadcast sending
int32 mapif_broadcast(unsigned char *mes, int32 len, unsigned long fontColor, int16 fontType, int16 fontSize, int16 fontAlign, int16 fontY, int32 sfd)
{
	unsigned char *buf = (unsigned char*)aMalloc((len)*sizeof(unsigned char));

	WBUFW(buf,0) = 0x3800;
	WBUFW(buf,2) = len;
	WBUFL(buf,4) = fontColor;
	WBUFW(buf,8) = fontType;
	WBUFW(buf,10) = fontSize;
	WBUFW(buf,12) = fontAlign;
	WBUFW(buf,14) = fontY;
	memcpy(WBUFP(buf,16), mes, len - 16);
	chmapif_sendallwos(sfd, buf, len);

	aFree(buf);
	return 0;
}

// Wis sending
int32 mapif_wis_message( std::shared_ptr<struct WisData> wd ){
	unsigned char buf[2048];
	int32 headersize = 12 + 2 * NAME_LENGTH;

	if (wd->len > 2047-headersize) wd->len = 2047-headersize; //Force it to fit to avoid crashes. [Skotlex]

	WBUFW(buf, 0) = 0x3801;
	WBUFW(buf, 2) = headersize+wd->len;
	WBUFL(buf, 4) = wd->id;
	WBUFL(buf, 8) = wd->gmlvl;
	safestrncpy(WBUFCP(buf,12), wd->src, NAME_LENGTH);
	safestrncpy(WBUFCP(buf,12 + NAME_LENGTH), wd->dst, NAME_LENGTH);
	safestrncpy(WBUFCP(buf,12 + 2*NAME_LENGTH), wd->msg, wd->len);
	wd->count = chmapif_sendall(buf,WBUFW(buf,2));

	return 0;
}

// Send the requested account_reg
int32 mapif_account_reg_reply(int32 fd, uint32 account_id, uint32 char_id, int32 type)
{
	inter_accreg_fromsql(account_id,char_id,fd,type);
	return 0;
}

//Request to kick char from a certain map server. [Skotlex]
int32 mapif_disconnectplayer(int32 fd, uint32 account_id, uint32 char_id, int32 reason)
{
	if (session_isValid(fd))
	{
		WFIFOHEAD(fd,7);
		WFIFOW(fd,0) = 0x2b1f;
		WFIFOL(fd,2) = account_id;
		WFIFOB(fd,6) = reason;
		WFIFOSET(fd,7);
		return 0;
	}
	return -1;
}

//--------------------------------------------------------

void check_ttl_wisdata(){
	t_tick tick = gettick();

	for( auto it = wis_db.begin(); it != wis_db.end(); ){
		std::shared_ptr<struct WisData> wd = it->second;

		if( DIFF_TICK( tick, wd->tick ) > WISDATA_TTL ){
			ShowWarning( "inter: wis data id=%d time out : from %s to %s\n", wd->id, wd->src, wd->dst );
			it = wis_db.erase( it );
		}else{
			it++;
		}
	}
}

//--------------------------------------------------------

// broadcast sending
int32 mapif_parse_broadcast(int32 fd)
{
	mapif_broadcast(RFIFOP(fd,16), RFIFOW(fd,2), RFIFOL(fd,4), RFIFOW(fd,8), RFIFOW(fd,10), RFIFOW(fd,12), RFIFOW(fd,14), fd);
	return 0;
}

/**
 * Parse received item broadcast and sends it to all connected map-serves
 * ZI 3009 <cmd>.W <len>.W <nameid>.L <source>.W <type>.B <name>.24B <srcname>.24B
 * IZ 3809 <cmd>.W <len>.W <nameid>.L <source>.W <type>.B <name>.24B <srcname>.24B
 * @param fd
 * @return
 **/
int32 mapif_parse_broadcast_item(int32 fd) {
	unsigned char buf[11 + NAME_LENGTH*2];

	memcpy(WBUFP(buf, 0), RFIFOP(fd, 0), RFIFOW(fd,2));
	WBUFW(buf, 0) = 0x3809;
	chmapif_sendallwos(fd, buf, RFIFOW(fd,2));

	return 0;
}

// Wis sending result
// flag: 0: success to send wisper, 1: target character is not loged in?, 2: ignored by target
int32 mapif_wis_reply( int32 mapserver_fd, char* target, uint8 flag ){
	unsigned char buf[27];

	WBUFW(buf, 0) = 0x3802;
	safestrncpy(WBUFCP(buf, 2), target, NAME_LENGTH);
	WBUFB(buf,26) = flag;

	return chmapif_send(mapserver_fd, buf, 27);
}

/// The target of a whisper was searched
static void mapif_wis_target_found( std::shared_ptr<struct WisData> wd, const std::string& name ){
	static int32 wisid = 0;

	// The map-server could be gone after a database thread was finished
	if( !chmapif_is_connected( wd->fd ) ){
		return;
	}

	// search if character exists before to ask all map-servers
	// if source is destination, don't ask other servers.
	if( name.empty() || strncmp( wd->src, name.c_str(), NAME_LENGTH ) == 0 ){
		mapif_wis_reply( wd->fd, wd->src, 1 );
		return;
	}

	// Character exists. So, ask all map-servers
	// Whether the failure of previous wisp/page transmission (timeout)
	check_ttl_wisdata();

	wd->id = ++wisid;
	wd->tick = gettick();

	wis_db[wd->id] = wd;

	mapif_wis_message( wd );
}

// Wisp/page request to send
int32 mapif_parse_WisRequest(int32 fd)
{
	int32 headersize = 8+2*NAME_LENGTH;


	if ( fd <= 0 ) {return 0;} // check if we have a valid fd

	if( RFIFOW( fd, 2 ) - headersize >= WHISPER_MESSAGE_SIZE ){
		ShowWarning("inter: Wis message size too long.\n");
		return 0;
	} else if (RFIFOW(fd,2)-headersize <= 0) { // normaly, impossible, but who knows...
		ShowError("inter: Wis message doesn't exist.\n");
		return 0;
	}

	std::shared_ptr<struct WisData> wd = std::make_shared<struct WisData>();

	wd->fd = fd;
	wd->len= RFIFOW(fd,2)-headersize;
	wd->gmlvl = RFIFOL(fd,4);
	safestrncpy(wd->src, RFIFOCP(fd,8), NAME_LENGTH);
	safestrncpy(wd->dst, RFIFOCP(fd,8+NAME_LENGTH), NAME_LENGTH); //Received name may be too large and not contain \0! [Skotlex]
	safestrncpy(wd->msg, RFIFOCP(fd,8+2*NAME_LENGTH), wd->len);

	std::string target = wd->dst;
	std::shared_ptr<std::string> name = std::make_shared<std::string>();

	// All whispers use the same key, so they keep their order
	char_save_run( 0, [target, name]( Sql* handle ){
		char esc_name[NAME_LENGTH*2+1];// escaped name
		char* data;

		name->clear();

		Sql_EscapeStringLen(handle, esc_name, target.c_str(), target.length());
		if( SQL_ERROR == Sql_Query(handle, "SELECT `name` FROM `%s` WHERE `name`='%s'", schema_config.char_db, esc_name) ){
			Sql_ShowDebug(handle);
			return false;
		}

		if( SQL_SUCCESS == Sql_NextRow(handle) ){
			Sql_GetData(handle, 0, &data, nullptr);
			*name = data;
		}

		Sql_FreeResult(handle);

		return true;
	}, [wd, name]( bool success ){
		mapif_wis_target_found( wd, success ? *name : "" );
	} );

	return 0;
}


// Wisp/page transmission result
int32 mapif_parse_WisReply(int32 fd)
{
	int32 id;
	uint8 flag;

	id = RFIFOL(fd,2);
	flag = RFIFOB(fd,6);
	std::shared_ptr<struct WisData> wd = util::umap_find( wis_db, id );

	if( wd == nullptr ){
		return 0;	// This wisp was probably suppress before, because it was timeout of because of target was found on another map-server
	}

	if ((--wd->count) <= 0 || flag != 1) {
		mapif_wis_reply(wd->fd, wd->src, flag); // flag: 0: success to send wisper, 1: target character is not loged in?, 2: ignored by target
		wis_db.erase( id );
	}

	return 0;
}

// Received wisp message from map-server for ALL gm (just copy the message and resends it to ALL map-servers)
int32 mapif_parse_WisToGM(int32 fd)
{
	unsigned char buf[2048]; // 0x3003/0x3803 <packet_len>.w <wispname>.24B <permission>.L <message>.?B

	memcpy(WBUFP(buf,0), RFIFOP(fd,0), RFIFOW(fd,2));
	WBUFW(buf, 0) = 0x3803;
	chmapif_sendall(buf, RFIFOW(fd,2));

	return 0;
}

// Save account_reg into sql (type=2)
int32 mapif_parse_Registry(int32 fd)
{
	uint32 account_id = RFIFOL(fd, 4), char_id = RFIFOL(fd, 8);
	uint16 count = RFIFOW(fd, 12);

	if( count ) {
		int32 cursor = 14, i;
		bool isLoginActive = session_isActive(login_fd);
		std::vector<std::string> queries;

		if( isLoginActive )
			chlogif_upd_global_accreg(account_id,char_id);

		for(i = 0; i < count; i++) {
			size_t lenkey = RFIFOB( fd, cursor );
			const char* src_key= RFIFOCP(fd, cursor + 1);
			std::string key( src_key, lenkey );
			cursor += static_cast<decltype(cursor)>( lenkey + 1 );

			uint32  index = RFIFOL(fd, cursor);
			cursor += 4;

			switch (RFIFOB(fd, cursor++)) {
				// int32
				case 0:
					inter_savereg( account_id, char_id, key.c_str(), index, RFIFOQ( fd, cursor ), nullptr, false, queries );
					cursor += 8;
					break;
				case 1:
					inter_savereg( account_id, char_id, key.c_str(), index, 0, nullptr, false, queries );
					break;
				// str
				case 2:
				{
					size_t len_val = RFIFOB( fd, cursor );
					const char* src_val= RFIFOCP(fd, cursor + 1);
					std::string sval( src_val, len_val );
					cursor += static_cast<decltype(cursor)>( len_val + 1 );
					inter_savereg( account_id, char_id, key.c_str(), index, 0, sval.c_str(), true, queries );
					break;
				}
				case 3:
					inter_savereg( account_id, char_id, key.c_str(), index, 0, nullptr, true, queries );
					break;
				default:
					ShowError("mapif_parse_Registry: unknown type %d\n",RFIFOB(fd, cursor - 1));
					return 1;
			}

		}

		if (isLoginActive)
			chlogif_prepsend_global_accreg();

		if( !queries.empty() ){
			char_save_run( account_id, [queries = std::move( queries )]( Sql* handle ){
				bool success = true;

				for( const std::string& query : queries ){
					if( SQL_ERROR == Sql_QueryStr( handle, query.c_str() ) ){
						Sql_ShowDebug( handle );
						success = false;
					}
				}

				return success;
			} );
		}
	}
	return 0;
}

// Request the value of all registries.
int32 mapif_parse_RegistryRequest(int32 fd)
{
	//Load Char Registry
	if (RFIFOB(fd,12)) mapif_account_reg_reply(fd,RFIFOL(fd,2),RFIFOL(fd,6),3);
	//Load Account Registry
	if (RFIFOB(fd,11)) mapif_account_reg_reply(fd,RFIFOL(fd,2),RFIFOL(fd,6),2);
	//Ask Login Server for Account2 values.
	if (RFIFOB(fd,10)) chlogif_request_accreg2(RFIFOL(fd,2),RFIFOL(fd,6));
	return 1;
}

void mapif_namechange_ack(int32 fd, uint32 account_id, uint32 char_id, int32 type, int32 flag, char *name)
{
	WFIFOHEAD(fd, NAME_LENGTH+13);
	WFIFOW(fd, 0) = 0x3806;
	WFIFOL(fd, 2) = account_id;
	WFIFOL(fd, 6) = char_id;
	WFIFOB(fd,10) = type;
	WFIFOB(fd,11) = flag;
	memcpy(WFIFOP(fd, 12), name, NAME_LENGTH);
	WFIFOSET(fd, NAME_LENGTH+13);
}

int32 mapif_parse_NameChangeRequest(int32 fd)
{
	uint32 account_id, char_id;
	int32 type;
	char* name;
	int32 i;

	account_id = RFIFOL(fd,2);
	char_id = RFIFOL(fd,6);
	type = RFIFOB(fd,10);
	name = RFIFOCP(fd,11);

	// Check Authorised letters/symbols in the name
	if (charserv_config.char_config.char_name_option == 1) { // only letters/symbols in char_name_letters are authorised
		for (i = 0; i < NAME_LENGTH && name[i]; i++)
		if (strchr(charserv_config.char_config.char_name_letters, name[i]) == nullptr) {
			mapif_namechange_ack(fd, account_id, char_id, type, 0, name);
			return 0;
		}
	} else if (charserv_config.char_config.char_name_option == 2) { // letters/symbols in char_name_letters are forbidden
		for (i = 0; i < NAME_LENGTH && name[i]; i++)
		if (strchr(charserv_config.char_config.char_name_letters, name[i]) != nullptr) {
			mapif_namechange_ack(fd, account_id, char_id, type, 0, name);
			return 0;
		}
	}
	//TODO: type holds the type of object to rename.
	//If it were a player, it needs to have the guild information and db information
	//updated here, because changing it on the map won't make it be saved [Skotlex]

	//name allowed.
	mapif_namechange_ack(fd, account_id, char_id, type, 1, name);
	return 0;
}

//--------------------------------------------------------

/// Returns the length of the next complete packet to process,
/// or 0 if no complete packet exists in the queue.
///
/// @param length The minimum allowed length, or -1 for dynamic lookup
int32 inter_check_length(int32 fd, int32 length)
{
	if( length == -1 )
	{// variable-length packet
		if( RFIFOREST(fd) < 4 )
			return 0;
		length = RFIFOW(fd,2);
	}

	if( (int32)RFIFOREST(fd) < length )
		return 0;

	return length;
}

bool InterWaitingList::is_busy( int32 id ) const{
	return this->requests.find( id ) != this->requests.end();
}

void InterWaitingList::start( int32 id ){
	this->requests[id];
}

void InterWaitingList::add( int32 id, std::function<void()> request ){
	this->requests[id].push_back( std::move( request ) );
}

void InterWaitingList::finish( int32 id, std::function<void()> first ){
	std::vector<std::function<void()>> list;
	auto it = this->requests.find( id );

	if( it != this->requests.end() ){
		list = std::move( it->second );
		this->requests.erase( it );
	}

	if( first != nullptr ){
		list.insert( list.begin(), std::move( first ) );
	}

	for( size_t i = 0; i < list.size(); i++ ){
		it = this->requests.find( id );

		// One of the requests needs a thread again, the others have to stay in front of requests that arrive later
		if( it != this->requests.end() ){
			it->second.insert( it->second.begin(), std::make_move_iterator( list.begin() + i ), std::make_move_iterator( list.end() ) );
			return;
		}

		list[i]();
	}
}

int32 inter_parse_frommap(int32 fd)
{
	int32 cmd;
	int32 len = 0;
	cmd = RFIFOW(fd,0);
	// Check is valid packet entry
	if(cmd < 0x3000 || cmd >= 0x3000 + ARRAYLENGTH(inter_recv_packet_length) || inter_recv_packet_length[cmd - 0x3000] == 0)
		return 0;

	// Check packet length
	if((len = inter_check_length(fd, inter_recv_packet_length[cmd - 0x3000])) == 0)
		return 2;

	switch(cmd) {
	case 0x3000: mapif_parse_broadcast(fd); break;
	case 0x3001: mapif_parse_WisRequest(fd); break;
	case 0x3002: mapif_parse_WisReply(fd); break;
	case 0x3003: mapif_parse_WisToGM(fd); break;
	case 0x3004: mapif_parse_Registry(fd); break;
	case 0x3005: mapif_parse_RegistryRequest(fd); break;
	case 0x3006: mapif_parse_NameChangeRequest(fd); break;
	case 0x3007: mapif_parse_accinfo(fd); break;
	/* 0x3008 unused */
	case 0x3009: mapif_parse_broadcast_item(fd); break;
	default:
		if(  inter_party_parse_frommap( fd, len )
		  || inter_guild_parse_frommap( fd, len )
		  || inter_storage_parse_frommap(fd)
		  || inter_pet_parse_frommap(fd)
		  || inter_homunculus_parse_frommap(fd)
		  || inter_mercenary_parse_frommap(fd)
		  || inter_elemental_parse_frommap(fd)
		  || inter_mail_parse_frommap(fd)
		  || inter_auction_parse_frommap(fd)
		  || inter_quest_parse_frommap(fd)
		  || inter_clan_parse_frommap(fd)
		  || inter_achievement_parse_frommap(fd)
		   )
			break;
		else
			return 0;
	}

	RFIFOSKIP(fd, len);
	return 1;
}


