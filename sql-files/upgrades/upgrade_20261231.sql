-- Add indexes for the inbox of a character and for the timers that delete and return old mails
ALTER TABLE `mail`
	ADD INDEX `dest_id` (`dest_id`),
	ADD INDEX `type_time` (`type`,`time`)
;
