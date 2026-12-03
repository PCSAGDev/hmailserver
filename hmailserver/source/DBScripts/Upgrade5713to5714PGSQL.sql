create table hm_pcs_metadata (scopeid bigint not null, ownerid bigint not null, entryname varchar(255) not null, entryvalue text not null, primary key (scopeid, ownerid, entryname));




insert into hm_settings (settingname, settingstring, settinginteger) values ('PcsIMAPMetadataEnabled', '', 1);

update hm_dbversion set value = 5714;
