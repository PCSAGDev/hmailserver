#pragma once
#include <string>
namespace HM
{
   inline bool ShouldLogIMAPSentData(const std::string &data, bool fetchResponse,
      bool logSendFetch, bool debug, int level)
   {
      // Classify at the producer, before queuing the async write. FETCH literals
      // may span several chunks; do not infer transaction state from log strings.
      if (fetchResponse)
         return logSendFetch;

      // Never hide tagged success/failure responses, even if the command or tag
      // contains FETCH/STATUS. Unrelated untagged output keeps the legacy policy.
      const bool tagged = !data.empty() && data[0] != '*' && data[0] != '+';
      if (tagged && (data.find(" OK ") != std::string::npos ||
                     data.find(" NO ") != std::string::npos ||
                     data.find(" BAD ") != std::string::npos))
         return true;
      const auto fetch = data.find("FETCH");
      const auto status = data.find("STATUS");
      return debug || level > 2 ||
         ((fetch == std::string::npos || fetch == 0) &&
          (status == std::string::npos || status == 0) && data.size() >= 5);
   }
}
