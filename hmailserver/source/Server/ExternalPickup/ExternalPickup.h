// PCS AG SMTP pickup. See pcs/README.md for import and recovery semantics.
#pragma once
#include <boost/thread.hpp>
#include "../Common/BO/MessageData.h"
#include "../Common/Util/Event.h"
namespace HM
{
   class ExternalPickup : public Singleton<ExternalPickup>
   {
   public:
      ExternalPickup() = default;
      ~ExternalPickup();
      static bool EnsureSettings();
      void Start();
      void Stop();
      void LookupNow();
   private:
      void WorkerFunc();
      void WorkerFuncInternal();
      void PickupMessages_();
      bool ImportMessage_(const String &path, const String &name);
      String GetInternalDate_(std::shared_ptr<MessageData> data);
      String GetInternalDate_DatePlusTimeZone(DateTime time);
      boost::thread workerThread_;
      boost::mutex starterMutex_;
      Event pickup_message_;
      String directory_;
   };
}
