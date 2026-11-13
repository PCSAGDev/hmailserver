using System;
using System.IO;
using System.Text;
using System.Threading;
using NUnit.Framework;
using RegressionTests.Shared;
using RegressionTests.Infrastructure;

namespace RegressionTests.SMTP
{
   [TestFixture]
   public class PcsPickup : TestFixtureBase
   {
      private string directory;
      [SetUp]
      public void CreatePickupDirectory()
      {
         directory = Path.Combine(Path.GetTempPath(), "pcs-pickup-" + Guid.NewGuid());
         Directory.CreateDirectory(directory);
         _settings.SMTPPickupDirEnabled = false;
         _settings.SMTPPickupDirPath = directory;
      }
      [TearDown]
      public void RemovePickupDirectory()
      {
         _settings.SMTPPickupDirEnabled = false;
         _settings.SMTPPickupDirPath = "";
         if (Directory.Exists(directory)) Directory.Delete(directory, true);
      }
      private string PutMessage(string name, string recipients)
      {
         string path = Path.Combine(directory, name);
         File.WriteAllText(path + ".tmp", "From: sender@example.test\r\n" + recipients +
            "Subject: PCS pickup\r\n\r\nPickup test\r\n", Encoding.ASCII);
         File.Move(path + ".tmp", path);
         return path;
      }
      private static void WaitForFile(string path)
      {
         Assert.That(SpinWait.SpinUntil(() => File.Exists(path), 30000), Is.True, path);
      }
      [Test]
      public void EnablingPickupDeliversToAndCcWithoutRestart()
      {
         var first = SingletonProvider<TestSetup>.Instance.AddAccount(_domain, "pickup@example.test", "test");
         var second = SingletonProvider<TestSetup>.Instance.AddAccount(_domain, "copy@example.test", "test");
         string path = PutMessage("message.eml", "To: pickup@example.test\r\nCc: copy@example.test\r\n");
         _settings.SMTPPickupDirEnabled = true;
         WaitForFile(path + ".send");
         Pop3ClientSimulator.AssertMessageCount(first.Address, "test", 1);
         Pop3ClientSimulator.AssertMessageCount(second.Address, "test", 1);
         _settings.SMTPPickupDirEnabled = false;
         string pending = PutMessage("pending.eml", "To: pickup@example.test\r\n");
         Thread.Sleep(1000);
         Assert.That(File.Exists(pending), Is.True);
         _settings.SMTPPickupDirEnabled = true;
         WaitForFile(pending + ".send");
         Pop3ClientSimulator.AssertMessageCount(first.Address, "test", 2);
      }
      [Test]
      public void OnlyLocalMessageWithoutLocalRecipientsIsQuarantined()
      {
         string path = PutMessage("onlylocal.external.eml", "To: remote@external.invalid\r\n");
         _settings.SMTPPickupDirEnabled = true;
         WaitForFile(path + ".error");
         _settings.SMTPPickupDirEnabled = false;
         Assert.That(LogHandler.ReadAndDeleteErrorLog(), Does.Contain("19001"));
         CustomAsserts.AssertRecipientsInDeliveryQueue(0);
      }

      [Test]
      public void MessageWithoutRecipientsIsQuarantined()
      {
         string path = PutMessage("invalid.eml", "");
         _settings.SMTPPickupDirEnabled = true;
         WaitForFile(path + ".error");
         Assert.That(File.Exists(path + ".send"), Is.False);
         _settings.SMTPPickupDirEnabled = false;
         Assert.That(LogHandler.ReadAndDeleteErrorLog(), Does.Contain("19001"));
      }
      [Test]
      public void ExistingWorkFileIsNeverOverwrittenOrResubmitted()
      {
         string path = PutMessage("busy.eml", "To: nobody@example.test\r\n");
         File.WriteAllText(path + ".work", "previous import");
         _settings.SMTPPickupDirEnabled = true;
         Thread.Sleep(1000);
         _settings.SMTPPickupDirEnabled = false;
         Assert.That(File.ReadAllText(path + ".work"), Is.EqualTo("previous import"));
         Assert.That(File.Exists(path), Is.True);
      }
   }
}
