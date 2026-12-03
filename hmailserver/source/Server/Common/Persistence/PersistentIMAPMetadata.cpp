#include "stdafx.h"
#include "PersistentIMAPMetadata.h"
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
}
