create table hm_pcs_metadata (scopeid bigint not null, ownerid bigint not null, entryname nvarchar(255) not null, entryvalue ntext not null, primary key (scopeid, ownerid, entryname));




insert into hm_settings (settingname, settingstring, settinginteger) values ('PcsIMAPMetadataEnabled', '', 1);

update hm_dbversion set value = 5714;
