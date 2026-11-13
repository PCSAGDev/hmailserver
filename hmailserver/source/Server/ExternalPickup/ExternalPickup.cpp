// PCS AG SMTP pickup, ported from the read-only 08_26 source tree.
#include "StdAfx.h"
#include "ExternalPickup.h"
#include "../Common/Application/Application.h"
#include "../Common/Application/Configuration.h"
#include "../Common/Application/ExceptionHandler.h"
#include "../Common/Application/ErrorManager.h"
#include "../Common/Application/Logger.h"
#include "../Common/BO/Message.h"
#include "../Common/BO/MessageRecipients.h"
#include "../Common/Persistence/PersistentMessage.h"
#include "../Common/Util/FileInfo.h"
#include "../Common/Util/FileUtilities.h"
#include "../Common/Util/GUIDCreator.h"
#include "../Common/Util/Time.h"
#include "../Common/Util/Utilities.h"
#include "../Common/Util/Parsing/AddresslistParser.h"
#include "../SMTP/RecipientParser.h"

namespace HM
{
   bool ExternalPickup::EnsureSettings()
   {
      // Add only missing extension settings. Preserve existing PCS values and normalize
      // the spelling used by old SQL scripts, including case-sensitive databases.
      auto db = Application::Instance()->GetDBManager();
      for (const String name : {String(PROPERTY_SMTPPICKENABLE), String(PROPERTY_SMTPPICKPATH)})
      {
         SQLCommand query("select settingname from hm_settings where lower(settingname) = lower(@NAME)");
         query.AddParameter("@NAME", name);
         auto rows = db->OpenRecordset(query);
         if (!rows) return false;
         if (!rows->IsEOF())
         {
            String oldName = rows->GetStringValue("settingname");
            rows.reset();
            if (oldName != name)
            {
               SQLCommand rename("update hm_settings set settingname = @NAME where settingname = @OLDNAME");
               rename.AddParameter("@NAME", name);
               rename.AddParameter("@OLDNAME", oldName);
               if (!db->Execute(rename)) return false;
            }
            continue;
         }
         rows.reset();
         SQLCommand insert("insert into hm_settings (settingname, settingstring, settinginteger) values (@NAME, @VALUE, 0)");
         insert.AddParameter("@NAME", name);
         insert.AddParameter("@VALUE", String(""));
         if (!db->Execute(insert)) return false;
      }
      return true;
   }

   ExternalPickup::~ExternalPickup() { Stop(); }

   void ExternalPickup::Start()
   {
      boost::lock_guard<boost::mutex> guard(starterMutex_);
      if (workerThread_.joinable()) return;
      // The directory is immutable while this worker runs. Configuration changes stop
      // and join it before starting another worker, avoiding concurrent settings reads.
      directory_ = Configuration::Instance()->GetSmtpPickupDir();
      if (directory_.IsEmpty()) return;
      workerThread_ = boost::thread(&ExternalPickup::WorkerFunc, this);
   }

   void ExternalPickup::Stop()
   {
      boost::lock_guard<boost::mutex> guard(starterMutex_);
      if (!workerThread_.joinable()) return;
      workerThread_.interrupt();
      workerThread_.join();
   }

   void ExternalPickup::LookupNow() { pickup_message_.Set(); }

   void ExternalPickup::WorkerFunc()
   {
      boost::function<void()> work = boost::bind(&ExternalPickup::WorkerFuncInternal, this);
      ExceptionHandler::Run("ExternalPickup", work);
   }

   void ExternalPickup::WorkerFuncInternal()
   {
      LOG_DEBUG("Pickup Directory started.");
      while (true)
      {
         boost::this_thread::interruption_point();
         PickupMessages_();
         pickup_message_.WaitFor(boost::chrono::seconds(15));
      }
   }

   void ExternalPickup::PickupMessages_()
   {
      auto files = FileUtilities::GetFilesInDirectory(directory_, _T("^.*[.][eE][mM][lL]$"));
      for (auto &file : files)
      {
         boost::this_thread::interruption_point();
         const String source = FileUtilities::Combine(directory_, file.GetName());
         const String work = source + ".work";
         // MoveFileW claims without replacing an existing .work file. Producers must
         // finish a temporary file and atomically rename it to .eml when it is ready.
         if (!::MoveFileW(source.c_str(), work.c_str())) continue;
         // Do not interrupt between claiming, committing to the queue and archiving.
         // After a crash .work requires manual reconciliation, never automatic retry.
         boost::this_thread::disable_interruption transaction;
         const bool imported = ImportMessage_(work, file.GetName());
         String archive = source + (imported ? ".send" : ".error");
         if (FileUtilities::Exists(archive)) archive += "." + GUIDCreator::GetGUID();
         if (!::MoveFileW(work.c_str(), archive.c_str()))
            ErrorManager::Instance()->ReportError(ErrorManager::Medium, 19002, "ExternalPickup",
               "Could not archive pickup file; inspect before retrying: " + work);
         if (imported)
         {
            LOG_APPLICATION("Pickup Message success. File: " + source);
            Application::Instance()->SubmitPendingEmail();
         }
         else
            ErrorManager::Instance()->ReportError(ErrorManager::Low, 19001, "ExternalPickup",
               "Pickup Message cannot import. File: " + source);
      }
   }

   bool ExternalPickup::ImportMessage_(const String &path, const String &name)
   {
      auto message = std::make_shared<Message>();
      auto data = std::make_shared<MessageData>();
      if (!data->LoadFromMessage(path, message)) return false;
      message->SetCreateTime(GetInternalDate_(data));
      AddresslistParser parser;
      auto senders = parser.ParseList(data->GetFrom());
      if (!senders.empty())
         message->SetFromAddress(senders.front()->sMailboxName + "@" + senders.front()->sDomainName);
      RecipientParser recipients;
      for (const String header : {data->GetTo(), data->GetCC()})
      {
         for (const auto &address : parser.ParseList(header))
         {
            bool accepted = false;
            recipients.CreateMessageRecipientList(address->sMailboxName + "@" + address->sDomainName,
               message->GetRecipients(), accepted);
         }
      }
      if (name.StartsWith(_T("onlylocal."))) message->GetRecipients()->RemoveNonLocalAccounts();
      if (message->GetRecipients()->GetCount() == 0) return false;
      message->SetState(Message::Delivering);
      const String destination = PersistentMessage::GetFileName(message);
      if (!data->Write(destination)) return false;
      message->SetSize(FileUtilities::FileSize(destination));
      if (PersistentMessage::SaveObject(message)) return true;
      FileUtilities::DeleteFile(destination);
      return false;
   }

   String ExternalPickup::GetInternalDate_(std::shared_ptr<MessageData> data)
   {
      String received = data->GetFieldValue("Received");
      if (!received.IsEmpty())
      {
         DateTime time = Utilities::GetDateTimeFromReceivedHeader(received);
         if (time.GetYear() > 1980 && time.GetYear() < 2040)
            return GetInternalDate_DatePlusTimeZone(time);
      }
      String date = data->GetFieldValue("Date");
      if (!date.IsEmpty())
      {
         DateTime time = Time::GetDateTimeFromMimeHeader(date);
         if (time.GetYear() > 1980 && time.GetYear() < 2040)
            return GetInternalDate_DatePlusTimeZone(time);
      }
      return Time::GetCurrentDateTime();
   }

   String ExternalPickup::GetInternalDate_DatePlusTimeZone(DateTime time)
   {
      DateTimeSpan span;
      span.SetDateTimeSpan(0, 0, Time::GetUTCRelationMinutes(), 0);
      return Time::GetTimeStampFromDateTime(time + span);
   }
}
