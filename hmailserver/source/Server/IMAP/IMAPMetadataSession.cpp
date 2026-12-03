#include "stdafx.h"
#include "IMAPConnection.h"
#include "IMAPConfiguration.h"
#include "IMAPMetadata.h"
#include "../Common/BO/Account.h"
#include "../Common/BO/IMAPFolder.h"
#include "../Common/BO/ACLPermission.h"
#include "../Common/Persistence/PersistentIMAPMetadata.h"
namespace HM {
bool IMAPConnection::HandleMetadataLine_(const AnsiString &line) {
   std::string text(line.c_str(),line.GetLength());
   size_t space=text.find(' ');
   std::string tag=space==std::string::npos ? "*" : text.substr(0,space);
   if(!metadata_active_) {
      if(!command_buffer_.IsEmpty() || GetIsIdling() || space==std::string::npos) return false;
      size_t end=text.find(' ',space+1);
      std::string name=Metadata::Lower(text.substr(space+1,end==std::string::npos ? end : end-space-1));
      if(name!="getmetadata" && name!="setmetadata") return false;
      if(tag.empty() || tag.find_first_of("(){}+")!=std::string::npos ||
         tag.find(char(34))!=std::string::npos || tag.find(char(92))!=std::string::npos) {
         SendAsciiData("* BAD Invalid command tag\r\n"); EnqueueRead(); return true;
      }
      if(!IsAuthenticated()) { SendAsciiData(tag+" NO Authenticate first\r\n"); EnqueueRead(); return true; }
      if(!Configuration::Instance()->GetIMAPConfiguration()->GetMetadataEnabled()) {
         SendAsciiData(tag+" BAD METADATA disabled\r\n"); EnqueueRead(); return true;
      }
      // Do not write client annotation values (including private entries) to protocol logs.
      LogClientCommand_(String(tag+" "+name+" [metadata values omitted]"));
      metadata_active_=true;
   }
   metadata_wire_+=text+"\r\n";
   auto wire=Metadata::ParseWire(metadata_wire_);
   if(wire.state==Metadata::Wire::Literal) {
      SendAsciiData("+ Ready for metadata literal\r\n");
      if(wire.bytes) EnqueueReadBytes(wire.bytes); else EnqueueRead();
      return true;
   }
   tag=metadata_wire_.substr(0,metadata_wire_.find(' '));
   try {
      if(wire.state==Metadata::Wire::TooLarge) SendAsciiData(tag+" NO [METADATA MAXSIZE 65536] METADATA request too large\r\n");
      else if(wire.state!=Metadata::Wire::Complete) SendAsciiData(tag+" BAD Invalid METADATA syntax\r\n");
      else ExecuteMetadata_();
   } catch(...) {
      SendAsciiData(tag+" NO METADATA operation failed\r\n");
   }
   metadata_wire_.clear(); metadata_active_=false;
   EnqueueRead(); return true;
}
void IMAPConnection::ExecuteMetadata_() {
   Metadata::Request r;
   auto wire=Metadata::ParseWire(metadata_wire_);
   std::string tag=metadata_wire_.substr(0,metadata_wire_.find(' '));
   if(!Metadata::ParseRequest(wire.tokens,r)) { SendAsciiData(tag+" BAD Invalid METADATA arguments\r\n"); return; }
   // Synchronize with persistence deletion and other sessions' updates.
   boost::lock_guard<boost::recursive_mutex> lock(PersistentIMAPMetadata::Mutex());
   __int64 scope=0, account=GetAccount()->GetID();
   if(!r.mailbox.empty()) {
      auto folder=GetFolderByFullPath(String(r.mailbox));
      if(!folder || !CheckPermission(folder,ACLPermission::PermissionLookup) ||
         !(CheckPermission(folder,ACLPermission::PermissionRead) || CheckPermission(folder,ACLPermission::PermissionWriteSeen) ||
           CheckPermission(folder,ACLPermission::PermissionWriteOthers) || CheckPermission(folder,ACLPermission::PermissionInsert) ||
           CheckPermission(folder,ACLPermission::PermissionPost))) {
         SendAsciiData(tag+" NO METADATA mailbox unavailable\r\n"); return;
      }
      scope=folder->GetID();
   }
   size_t loggedEntries=0;
   auto logValue = [&](const std::string &operation, const std::string &entry, const std::string &value, bool nil) {
      if(!Logger::Instance()->GetLogIMAP() || !Logger::Instance()->GetLogIMAPMetadataValues()) return;
      // Bound the entire request as well as each value; escape entry names against log injection.
      if(loggedEntries++ >= 8) {
         if(loggedEntries==9) LOG_IMAP(GetSessionID(),GetIPAddressString(),"METADATA additional value previews omitted");
         return;
      }
      std::string detail="METADATA "+operation+" "+Metadata::LogPreview(entry)+" = "+(nil ? "NIL" : Metadata::LogPreview(value));
      LOG_IMAP(GetSessionID(),GetIPAddressString(),String(detail));
   };
   if(r.set) {
      for(const auto &c:r.changes) {
         if(!scope && (c.entry=="/shared/admin" ||
            (c.entry.compare(0,8,"/shared/")==0 && GetAccount()->GetAdminLevel()!=Account::ServerAdmin))) {
            SendAsciiData(tag+" NO METADATA server entry is not writable\r\n"); return;
         }
      }
      std::string error;
      if(!PersistentIMAPMetadata::Write(scope,account,r.changes,error)) SendAsciiData(tag+" NO "+error+"\r\n");
      else {
         for(const auto &c:r.changes) logValue("SET",c.entry,c.value,c.remove);
         SendAsciiData(tag+" OK SETMETADATA completed\r\n");
      }
      return;
   }
   std::map<std::string,std::string> values;
   if(!PersistentIMAPMetadata::Read(scope,account,values)) { SendAsciiData(tag+" NO METADATA storage failure\r\n"); return; }
   std::map<std::string,bool> selected;
   for(const auto &prefix:r.entries) {
      selected[prefix]=values.count(prefix)!=0;
      for(const auto &item:values) if(Metadata::Matches(item.first,prefix,r.depth)) selected[item.first]=true;
   }
   size_t longest=0;
   std::string response="* METADATA "+Metadata::Quote(r.mailbox)+" (";
   bool first=true;
   for(const auto &entry:selected) {
      if(entry.second && values[entry.first].size()>r.maxsize) { longest=(std::max)(longest,values[entry.first].size()); continue; }
      logValue("GET",entry.first,entry.second ? values[entry.first] : "",!entry.second);
      if(!first) response+=' '; first=false;
      response+=Metadata::Quote(entry.first)+" "+(entry.second ? Metadata::Value(values[entry.first]) : "NIL");
   }
   if(!first) EnqueueWrite(AnsiString(response+")\r\n"));
   std::string code=longest ? "[METADATA LONGENTRIES "+std::to_string(longest)+"] " : "";
   SendAsciiData(tag+" OK "+code+"GETMETADATA completed\r\n");
}
}
