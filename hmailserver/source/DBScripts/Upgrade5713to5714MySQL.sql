create table hm_pcs_metadata (scopeid bigint not null, ownerid bigint not null, entryname varchar(255) not null, entryvalue longtext not null, primary key (scopeid, ownerid, entryname)) ENGINE=InnoDB DEFAULT CHARSET=utf8;




insert into hm_settings (settingname, settingstring, settinginteger) values ('PcsIMAPMetadataEnabled', '', 1);

update hm_dbversion set value = 5714;
