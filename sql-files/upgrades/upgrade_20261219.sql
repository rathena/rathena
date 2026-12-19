CREATE TABLE IF NOT EXISTS `kafra_membership_status` (
  `char_id` int(11) unsigned NOT NULL,
  `membership_id` int(11) unsigned NOT NULL,
  `kexp` int(11) unsigned NOT NULL default '0',
  `weekly_kexp` int(11) unsigned NOT NULL default '0',
  `weekly_key` bigint(20) NOT NULL default '-1',
  `daily_key` bigint(20) NOT NULL default '-1',
  `premium` tinyint(1) unsigned NOT NULL default '0',
  `special` tinyint(1) unsigned NOT NULL default '0',
  `claimed_basic` smallint(5) unsigned NOT NULL default '0',
  `claimed_premium` smallint(5) unsigned NOT NULL default '0',
  `claimed_special` smallint(5) unsigned NOT NULL default '0',
  PRIMARY KEY (`char_id`,`membership_id`)
) ENGINE=InnoDB;

CREATE TABLE IF NOT EXISTS `kafra_membership_slot` (
  `char_id` int(11) unsigned NOT NULL,
  `membership_id` int(11) unsigned NOT NULL,
  `group_id` tinyint(3) unsigned NOT NULL,
  `slot` tinyint(3) unsigned NOT NULL,
  `mission_id` int(11) unsigned NOT NULL default '0',
  `state` tinyint(3) unsigned NOT NULL default '0',
  `reroll` tinyint(3) unsigned NOT NULL default '0',
  `progress` varchar(255) NOT NULL default '',
  PRIMARY KEY (`char_id`,`membership_id`,`group_id`,`slot`)
) ENGINE=InnoDB;
