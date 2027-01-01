// Copyright (c) rAthena Dev Teams - Licensed under GNU GPL
// For more information, see LICENCE in the main folder

#ifndef INT_MAIL_HPP
#define INT_MAIL_HPP

#include <common/cbasetypes.hpp>
#include <common/sql.hpp>
#include <common/timer.hpp>

struct mail_message;

TIMER_FUNC(mail_return_timer);
TIMER_FUNC(mail_delete_timer);

int32 inter_mail_parse_frommap(int32 fd);
/// Creates a mail with the current time. It has to be saved afterwards.
struct mail_message mail_create( int32 send_id, const char* send_name, int32 dest_id, const char* dest_name, const char* title, const char* body, int32 zeny, const struct item* item, int32 amount );

int32 inter_mail_sql_init(void);
void inter_mail_sql_final(void);

/// Saves a mail completely or not at all. Can run in a thread, afterwards mapif_Mail_new has to be called in the main thread.
bool mail_savemessage( Sql* handle, struct mail_message& msg );
void mapif_Mail_new( const struct mail_message* msg );

#endif /* INT_MAIL_HPP */
