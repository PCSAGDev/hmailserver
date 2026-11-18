#include "../../hmailserver/source/Server/IMAP/IMAPSentLogPolicy.h"
#include <iostream>
int main()
{
   int failures = 0;
   auto check = [&](bool expected, const std::string &data, bool fetch, bool enabled, bool debug, int level) {
      if (HM::ShouldLogIMAPSentData(data, fetch, enabled, debug, level) != expected) {
         std::cerr << "Unexpected logging decision: " << data << " fetch=" << fetch
                   << " enabled=" << enabled << " debug=" << debug << " level=" << level << '\n';
         ++failures;
      }
   };
   for (bool debug : {false, true})
      for (int level : {0, 3})
      {
         for (const auto &chunk : {"* 1 FETCH (UID 7 FLAGS ())\r\n", " BODY[HEADER] {25}\r\n", ")\r\n"}) {
            check(false, chunk, true, false, debug, level);
            check(true, chunk, true, true, debug, level);
         }
         for (const auto &completion : {"A1 OK FETCH completed\r\n", "A2 OK UID FETCH completed\r\n",
              "A3 BAD FETCH invalid\r\n", "A4 NO FETCH failed\r\n", "FETCHtag OK NOOP completed\r\n"})
            check(true, completion, false, false, debug, level);
         check(true, "* 2 EXISTS\r\n", false, false, debug, level);
      }
   check(false, "* STATUS INBOX (MESSAGES 1)\r\n", false, false, false, 0);
   check(true, "* STATUS INBOX (MESSAGES 1)\r\n", false, false, true, 0);
   // Unsolicited FETCH from STORE/IDLE retains the legacy policy (outside this switch).
   check(true, "* 1 FETCH (FLAGS (\\Seen))\r\n", false, false, true, 0);
   if (failures) { std::cerr << failures << " failed checks\n"; return 1; }
   std::cout << "All IMAP sent-log policy checks passed.\n";
}
