#include "stdafx.h"
#include "PersistentIMAPMetadata.h"
#include "../Application/Backup.h"
#include <tuple>
namespace HM {
namespace {
class Transaction {
public:
   Transaction() : db(Application::Instance()->GetDBManager()), conn(db->BeginTransaction(error)) {}
   ~Transaction() { if(conn) { try { db->RollbackTransaction(conn,error); } catch(...) {} } }
   // Never reconnect/retry a statement inside an open transaction: that could
   // execute only part of SETMETADATA on a new, autocommitting connection.
   SQLCommand Prepare(const SQLCommand &q) {
      if(conn->GetSupportsCommandParameters()) return q;
      SQLStatement statement; return SQLCommand(statement.GenerateFromCommand(q));
   }
   bool Execute(const SQLCommand &q) { return conn && conn->TryExecute(Prepare(q),error)==DALConnection::DALSuccess; }
   std::shared_ptr<DALRecordset> Read(const SQLCommand &q) {
      if(!conn) return nullptr;
      auto rows=conn->CreateRecordset();
      return rows->TryOpen(conn,Prepare(q),error)==DALConnection::DALSuccess ? rows : nullptr;
   }
   bool Commit() { if(!conn) return false; auto c=conn; conn.reset(); return db->CommitTransaction(c,error); }
private:
   String error;
   std::shared_ptr<DatabaseConnectionManager> db;
   std::shared_ptr<DALConnection> conn;
};
SQLCommand Query(__int64 scope, __int64 account) {
   SQLCommand q("select ownerid, entryname, entryvalue from hm_pcs_metadata where scopeid = @SCOPE and (ownerid = 0 or ownerid = @OWNER)");
   q.AddParameter("@SCOPE",scope); q.AddParameter("@OWNER",account); return q;
}
bool Exists(Transaction &tx, const char *sql, __int64 id) {
   SQLCommand q(sql); q.AddParameter("@ID",id); auto rows=tx.Read(q); return rows && !rows->IsEOF();
}
}
boost::recursive_mutex &PersistentIMAPMetadata::Mutex() { static boost::recursive_mutex mutex; return mutex; }
bool PersistentIMAPMetadata::Read(__int64 scope, __int64 account, std::map<std::string,std::string> &values) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex());
   auto rows=Application::Instance()->GetDBManager()->OpenRecordset(Query(scope,account));
   if(!rows) return false;
   while(!rows->IsEOF()) {
      AnsiString name=rows->GetStringValue("entryname"), value=rows->GetStringValue("entryvalue");
      values[name]=Metadata::Unhex(value); rows->MoveNext();
   }
   return true;
}
bool PersistentIMAPMetadata::Write(__int64 scope, __int64 account, const std::vector<Metadata::Change> &changes, std::string &error) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex());
   error="METADATA storage failure";
   Transaction tx;
   if((account && !Exists(tx,"select accountid from hm_accounts where accountid = @ID",account)) ||
      (scope && !Exists(tx,"select folderid from hm_imapfolders where folderid = @ID",scope))) return false;
   auto rows=tx.Read(Query(scope,account));
   if(!rows) return false;
   std::set<std::pair<__int64,std::string>> keys;
   while(!rows->IsEOF()) {
      AnsiString name=rows->GetStringValue("entryname");
      keys.insert({rows->GetInt64Value("ownerid"),name}); rows->MoveNext();
   }
   rows.reset();
   for(const auto &change : changes) {
      __int64 owner=change.entry.compare(0,9,"/private/")==0 ? account : 0;
      if (!account && (scope || change.entry.compare(0,8,"/shared/") != 0)) return false;
      auto key=std::make_pair(owner,change.entry);
      if(change.remove) keys.erase(key); else keys.insert(key);
      if(!change.remove && change.value.size()>Metadata::MaxValue) { error="[METADATA MAXSIZE 65536] Value too large"; return false; }
   }
   size_t shared=0, personal=0;
   for(const auto &key : keys) (key.first==0 ? shared : personal)++;
   if(shared>Metadata::MaxEntries || personal>Metadata::MaxEntries) { error="[METADATA TOOMANY] Too many entries"; return false; }
   for(const auto &change : changes) {
      __int64 owner=change.entry.compare(0,9,"/private/")==0 ? account : 0;
      SQLCommand remove("delete from hm_pcs_metadata where scopeid = @SCOPE and ownerid = @OWNER and entryname = @NAME");
      remove.AddParameter("@SCOPE",scope); remove.AddParameter("@OWNER",owner); remove.AddParameter("@NAME",String(change.entry));
      if(!tx.Execute(remove)) return false;
      if(!change.remove) {
         SQLCommand insert("insert into hm_pcs_metadata (scopeid, ownerid, entryname, entryvalue) values (@SCOPE, @OWNER, @NAME, @VALUE)");
         insert.AddParameter("@SCOPE",scope); insert.AddParameter("@OWNER",owner);
         insert.AddParameter("@NAME",String(change.entry)); insert.AddParameter("@VALUE",String(Metadata::Hex(change.value)));
         if(!tx.Execute(insert)) return false;
      }
   }
   return tx.Commit();
}
bool PersistentIMAPMetadata::DeleteFolder(__int64 folder) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex()); Transaction tx;
   SQLCommand annotations("delete from hm_pcs_metadata where scopeid = @ID"); annotations.AddParameter("@ID",folder);
   SQLCommand object("delete from hm_imapfolders where folderid = @ID"); object.AddParameter("@ID",folder);
   return tx.Execute(annotations) && tx.Execute(object) && tx.Commit();
}
bool PersistentIMAPMetadata::DeleteAccount(__int64 account) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex()); Transaction tx;
   SQLCommand annotations("delete from hm_pcs_metadata where ownerid = @ID"); annotations.AddParameter("@ID",account);
   SQLCommand object("delete from hm_accounts where accountid = @ID"); object.AddParameter("@ID",account);
   return tx.Execute(annotations) && tx.Execute(object) && tx.Commit();
}
namespace {
struct MetadataFolder { __int64 account, parent; String name; };
struct MetadataScope {
   String kind, account, owner;
   std::vector<String> path;
   std::map<std::string,std::string> entries; // Hex, never raw XML text.
};
using MetadataIdentity = std::tuple<String,String,String,std::vector<String>>;
MetadataIdentity Identity(const MetadataScope &s) { return std::make_tuple(s.kind,s.account,s.owner,s.path); }
bool Selected(const MetadataScope &s, int options) {
   if(s.kind == L"Server") return (options & (s.owner.IsEmpty() ? Backup::BOSettings : Backup::BODomains)) != 0;
   return (options & Backup::BOMessages) && (options & (s.kind == L"Public" ? Backup::BOSettings : Backup::BODomains));
}
struct MetadataObjects {
   std::map<__int64,String> accounts;
   std::map<__int64,MetadataFolder> folders;
   std::map<String,__int64> accountIDs;
   std::map<std::tuple<String,String,std::vector<String>>,__int64> folderIDs;
   bool Read(Transaction &tx) {
      auto rows=tx.Read(SQLCommand("select accountid, accountaddress from hm_accounts"));
      if(!rows) return false;
      while(!rows->IsEOF()) {
         String address=rows->GetStringValue("accountaddress"); address.ToLower();
         auto id=rows->GetInt64Value("accountid");
         accounts[id]=address;
         if(!accountIDs.emplace(address,id).second) return false;
         rows->MoveNext();
      }
      rows=tx.Read(SQLCommand("select folderid, folderaccountid, folderparentid, foldername from hm_imapfolders"));
      if(!rows) return false;
      while(!rows->IsEOF()) {
         folders[rows->GetInt64Value("folderid")]={rows->GetInt64Value("folderaccountid"),rows->GetInt64Value("folderparentid"),rows->GetStringValue("foldername")};
         rows->MoveNext();
      }
      for(const auto &f:folders) {
         MetadataScope scope;
         if(!Describe(f.first,0,scope) || !folderIDs.emplace(std::make_tuple(scope.kind,scope.account,scope.path),f.first).second) return false;
      }
      return true;
   }
   bool Describe(__int64 scope, __int64 owner, MetadataScope &out) const {
      out=MetadataScope(); out.kind=L"Server";
      if(owner) { auto a=accounts.find(owner); if(a==accounts.end()) return false; out.owner=a->second; }
      if(!scope) return true;
      auto f=folders.find(scope); if(f==folders.end()) return false;
      auto account=f->second.account;
      out.kind=account ? L"Account" : L"Public";
      if(account) { auto a=accounts.find(account); if(a==accounts.end()) return false; out.account=a->second; }
      std::set<__int64> visited;
      while(scope != -1) {
         if(!visited.insert(scope).second) return false;
         f=folders.find(scope);
         if(f==folders.end() || f->second.account!=account) return false;
         out.path.insert(out.path.begin(),f->second.name); scope=f->second.parent;
      }
      return true;
   }
   bool Resolve(const MetadataScope &s, __int64 &scope, __int64 &owner) const {
      scope=owner=0;
      if(!s.owner.IsEmpty()) {
         auto account=accountIDs.find(s.owner);
         if(account==accountIDs.end()) return false;
         owner=account->second;
      }
      if(s.kind==L"Server") return true;
      auto folder=folderIDs.find(std::make_tuple(s.kind,s.account,s.path));
      if(folder==folderIDs.end()) return false;
      scope=folder->second;
      return true;
   }
};
bool ParseMetadataXML(XNode *backup, std::vector<MetadataScope> &scopes, int &options) {
   auto sections=backup->GetChilds(L"PCSMetadata");
   options=0;
   if(sections.empty()) return true; // Pre-METADATA backups remain valid.
   if(sections.size()!=1) return false;
   auto section=sections[0];
   if(section->GetAttrValue(L"Version")!=L"1") return false;
   String mask=section->GetAttrValue(L"Options");
   if(mask.GetLength()!=1 || mask[0]<L'0' || mask[0]>L'7') return false;
   options=mask[0]-L'0';
   std::set<MetadataIdentity> identities;
   for(auto node:section->GetChilds()) {
      if(node->name!=L"Scope") return false;
      MetadataScope s;
      if(!node->GetAttr(L"Kind") || !node->GetAttr(L"Account") || !node->GetAttr(L"Owner")) return false;
      s.kind=node->GetAttrValue(L"Kind"); s.account=node->GetAttrValue(L"Account"); s.owner=node->GetAttrValue(L"Owner");
      s.account.ToLower(); s.owner.ToLower();
      for(auto child:node->GetChilds()) {
         if(child->name==L"Folder") {
            String name=child->GetAttrValue(L"Name"); if(name.IsEmpty()) return false;
            s.path.push_back(name);
         } else if(child->name==L"Entry") {
            if(!child->GetAttr(L"Name") || !child->GetAttr(L"ValueHex")) return false;
            AnsiString name=child->GetAttrValue(L"Name"), hex=child->GetAttrValue(L"ValueHex");
            std::string canonical=name;
            if(!Metadata::Entry(canonical) || canonical!=name ||
               (canonical.compare(0,9,"/private/")==0)!=!s.owner.IsEmpty() ||
               hex.size()>Metadata::MaxValue*2 || Metadata::Unhex(hex).size()*2!=hex.size() ||
               !s.entries.emplace(canonical,hex).second) return false;
         } else return false;
      }
      if(s.entries.size()>Metadata::MaxEntries ||
         (s.kind!=L"Server" && s.kind!=L"Account" && s.kind!=L"Public") ||
         (s.kind==L"Account")!=!s.account.IsEmpty() ||
         (s.kind==L"Server")!=s.path.empty() || !Selected(s,options) ||
         !identities.insert(Identity(s)).second) return false;
      scopes.push_back(s);
   }
   return true;
}
}
bool PersistentIMAPMetadata::XMLValidate(XNode *backup) {
   try { std::vector<MetadataScope> scopes; int options; return ParseMetadataXML(backup,scopes,options); }
   catch(const std::exception &) { return false; }
}
bool PersistentIMAPMetadata::XMLStore(XNode *backup, int options) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex());
   Transaction tx; MetadataObjects objects;
   if(!objects.Read(tx)) return false;
   auto rows=tx.Read(SQLCommand("select scopeid, ownerid, entryname, entryvalue from hm_pcs_metadata"));
   if(!rows) return false;
   std::map<std::pair<__int64,__int64>,MetadataScope> scopes;
   while(!rows->IsEOF()) {
      auto key=std::make_pair(rows->GetInt64Value("scopeid"),rows->GetInt64Value("ownerid"));
      MetadataScope s; if(!objects.Describe(key.first,key.second,s)) return false;
      if(Selected(s,options)) {
         auto i=scopes.emplace(key,s).first;
         AnsiString name=rows->GetStringValue("entryname"), hex=rows->GetStringValue("entryvalue");
         i->second.entries[name]=hex;
      }
      rows->MoveNext();
   }
   rows.reset();
   auto section=backup->AppendChild(L"PCSMetadata");
   section->AppendAttr(L"Version",L"1");
   section->AppendAttr(L"Options",StringParser::IntToString(options & 7));
   for(const auto &item:scopes) {
      const auto &s=item.second;
      auto node=section->AppendChild(L"Scope");
      node->AppendAttr(L"Kind",s.kind); node->AppendAttr(L"Account",s.account); node->AppendAttr(L"Owner",s.owner);
      for(const auto &name:s.path) node->AppendChild(L"Folder")->AppendAttr(L"Name",name);
      for(const auto &entry:s.entries) {
         auto e=node->AppendChild(L"Entry");
         e->AppendAttr(L"Name",String(entry.first)); e->AppendAttr(L"ValueHex",String(entry.second));
      }
   }
   return XMLValidate(backup) && tx.Commit();
}
bool PersistentIMAPMetadata::XMLLoad(XNode *backup, int options) {
   boost::lock_guard<boost::recursive_mutex> lock(Mutex());
   std::vector<MetadataScope> scopes; int savedOptions;
   try { if(!ParseMetadataXML(backup,scopes,savedOptions)) return false; }
   catch(const std::exception &) { return false; }
   if(!backup->GetChild(L"PCSMetadata")) return true;
   options &= savedOptions;
   Transaction tx; MetadataObjects objects;
   if(!objects.Read(tx)) return false;
   // Resolve every reference before deleting anything. Never reuse saved numeric IDs.
   std::vector<std::tuple<__int64,__int64,const MetadataScope*>> resolved;
   for(const auto &s:scopes) if(Selected(s,options)) {
      __int64 scope,owner;
      if(!objects.Resolve(s,scope,owner)) return false;
      resolved.emplace_back(scope,owner,&s);
   }
   auto rows=tx.Read(SQLCommand("select distinct scopeid, ownerid from hm_pcs_metadata"));
   if(!rows) return false;
   std::vector<std::pair<__int64,__int64>> remove;
   while(!rows->IsEOF()) {
      auto scope=rows->GetInt64Value("scopeid"), owner=rows->GetInt64Value("ownerid");
      MetadataScope s;
      if(!objects.Describe(scope,owner,s)) return false;
      if(Selected(s,options)) remove.emplace_back(scope,owner);
      rows->MoveNext();
   }
   rows.reset();
   for(const auto &key:remove) {
      SQLCommand q("delete from hm_pcs_metadata where scopeid=@SCOPE and ownerid=@OWNER");
      q.AddParameter("@SCOPE",key.first); q.AddParameter("@OWNER",key.second);
      if(!tx.Execute(q)) return false;
   }
   for(const auto &item:resolved) for(const auto &entry:std::get<2>(item)->entries) {
      SQLCommand q("insert into hm_pcs_metadata (scopeid,ownerid,entryname,entryvalue) values (@SCOPE,@OWNER,@NAME,@VALUE)");
      q.AddParameter("@SCOPE",std::get<0>(item)); q.AddParameter("@OWNER",std::get<1>(item));
      q.AddParameter("@NAME",String(entry.first)); q.AddParameter("@VALUE",String(entry.second));
      if(!tx.Execute(q)) return false;
   }
   return tx.Commit();
}

}
