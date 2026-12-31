// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef INT_MERCENARY_HPP
#define INT_MERCENARY_HPP

#include <common/sql.hpp>
#include <common/cbasetypes.hpp>

int32 inter_mercenary_sql_init(void);
void inter_mercenary_sql_final(void);
int32 inter_mercenary_parse_frommap(int32 fd);

// Mercenary Owner Database
bool mercenary_owner_fromsql(Sql* handle, uint32 char_id, struct mmo_charstatus *status);
bool mercenary_owner_tosql(Sql* handle, uint32 char_id, const struct mmo_charstatus *status);
/// Can run in a thread
bool mercenary_owner_delete( Sql* handle, uint32 char_id );

bool mapif_mercenary_delete(int32 merc_id);


#endif /* INT_MERCENARY_HPP */
