// PCS RFC 5464 storage. Hex preserves arbitrary octets on every backend.
#pragma once
#include "../../IMAP/IMAPMetadata.h"
namespace HM {
class PersistentIMAPMetadata {
public:
   static boost::recursive_mutex &Mutex();
   static bool Read(__int64 scope, __int64 account, std::map<std::string,std::string> &values);
   static bool Write(__int64 scope, __int64 account, const std::vector<Metadata::Change> &changes, std::string &error);
   static bool XMLStore(XNode *backup, int options);
   static bool XMLValidate(XNode *backup);
   static bool XMLLoad(XNode *backup, int options);
   static bool DeleteFolder(__int64 folder);
   static bool DeleteAccount(__int64 account);
};
}
