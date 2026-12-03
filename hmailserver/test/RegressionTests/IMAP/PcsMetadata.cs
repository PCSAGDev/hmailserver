using System;
using System.Collections.Generic;
using System.Net.Sockets;
using System.Text;
using System.Threading.Tasks;
using hMailServer;
using NUnit.Framework;
using RegressionTests.Infrastructure;
using RegressionTests.Shared;

namespace RegressionTests.IMAP
{
   // Uses the destructive upstream fixture: run only against a disposable installation.
   [TestFixture]
   public class PcsMetadata : TestFixtureBase
   {
      private bool previousEnabled;
      [SetUp] public void EnableMetadata() { previousEnabled = _settings.IMAPMetadataEnabled; _settings.IMAPMetadataEnabled = true; }
      [TearDown] public void RestoreMetadata() { _settings.IMAPMetadataEnabled = previousEnabled; }
      private Account Add(string name) { return SingletonProvider<TestSetup>.Instance.AddAccount(_domain, name + "@example.test", "test"); }
      private static readonly Encoding Bytes = Encoding.GetEncoding(28591);
      private sealed class Client : IDisposable
      {
         private readonly TcpClient socket = new TcpClient();
         private readonly NetworkStream stream;
         private int sequence;
         public Client(Account account = null)
         {
            socket.Connect("127.0.0.1", 143); stream = socket.GetStream();
            stream.ReadTimeout = 10000; stream.WriteTimeout = 10000; Line();
            if (account != null) Ok("LOGIN " + account.Address + " test");
         }
         public void Send(string value) { byte[] data = Bytes.GetBytes(value); stream.Write(data, 0, data.Length); }
         public string Line()
         {
            var bytes = new List<byte>();
            while (true) { int b = stream.ReadByte(); if (b < 0) throw new Exception("Unexpected EOF"); bytes.Add((byte)b); if (b == 10) return Bytes.GetString(bytes.ToArray()); }
         }
         public string Until(string tag)
         {
            var result = new StringBuilder();
            while (true) { string line = Line(); result.Append(line); if (line.StartsWith(tag + " ")) return result.ToString(); }
         }
         public string Command(string command)
         {
            string tag = "M" + (++sequence); Send(tag + " " + command + "\r\n"); return Until(tag);
         }
         public string Ok(string command) { string result = Command(command); Assert.That(result, Does.Contain(" OK "), result); return result; }
         public void Dispose() { stream.Dispose(); socket.Close(); }
      }
      [Test] public void CapabilityAuthenticationAndEnableSwitch()
      {
         using (var c = new Client()) {
            Assert.That(c.Ok("CAPABILITY"), Does.Contain(" METADATA"));
            Assert.That(c.Command("GETMETADATA \"\" /shared/comment"), Does.Contain(" NO "));
            Assert.That(c.Command("SETMETADATA \"\" (/shared/comment {5}"), Does.Contain(" NO "));
            c.Ok("NOOP");
            _settings.IMAPMetadataEnabled = false;
            Assert.That(c.Ok("CAPABILITY"), Does.Not.Contain(" METADATA"));
         }
      }
      [Test] public void ValuesCaseDeletionAndDepth()
      {
         using (var c = new Client(Add("meta"))) {
            c.Ok("SETMETADATA INBOX (/PRIVATE/COMMENT \"hello\" /private/vendor/pcsag/a \"child\" /private/vendor/pcsag/a/b \"grandchild\")");
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain("{5}\r\nhello"));
            Assert.That(c.Ok("GETMETADATA (MAXSIZE 4) INBOX /private/comment"), Does.Contain("[METADATA LONGENTRIES 5]"));
            string depth = c.Ok("GETMETADATA (DEPTH 1) INBOX /private/vendor/pcsag");
            Assert.That(depth, Does.Contain("child")); Assert.That(depth, Does.Not.Contain("grandchild"));
            Assert.That(c.Ok("GETMETADATA (DEPTH infinity) INBOX /private/vendor/pcsag"), Does.Contain("grandchild"));
            c.Ok("SETMETADATA INBOX (/private/comment \"\")");
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain("{0}\r\n"));
            c.Ok("SETMETADATA INBOX (/private/comment NIL)");
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain("\"/private/comment\" NIL"));
         }
      }
      [Test] public void BinaryLiteralDoesNotConsumePipelinedCommands()
      {
         using (var c = new Client(Add("binary"))) {
            c.Send("L SETMETADATA INBOX (/private/comment ~{5}\r\n");
            Assert.That(c.Line(), Does.StartWith("+"));
            c.Send("x\0\r\n\xff)\r\nP NOOP\r\n");
            Assert.That(c.Until("L"), Does.Contain("L OK"));
            Assert.That(c.Until("P"), Does.Contain("P OK"));
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain("~{5}\r\nx\0\r\n\xff"));
            c.Send("Z SETMETADATA INBOX (/private/comment {0}\r\n");
            Assert.That(c.Line(), Does.StartWith("+")); c.Send(")\r\n");
            Assert.That(c.Until("Z"), Does.Contain("Z OK"));
         }
      }
      [Test] public void MultipleLiteralsAndUtf8ArePreserved()
      {
         using (var c = new Client(Add("utf8"))) {
            var value = Bytes.GetString(Encoding.UTF8.GetBytes("Grüße\r\n世界"));
            c.Send("L SETMETADATA {5}\r\n"); Assert.That(c.Line(), Does.StartWith("+"));
            c.Send("INBOX (/private/comment {" + value.Length + "}\r\n"); Assert.That(c.Line(), Does.StartWith("+"));
            c.Send(value + ")\r\n"); Assert.That(c.Until("L"), Does.Contain("L OK"));
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain(value));
         }
      }
      [Test] public void PrivateServerEntriesAreIsolatedAndUpdatesAtomic()
      {
         using (var a = new Client(Add("alice"))) using (var b = new Client(Add("bob"))) {
            a.Ok("SETMETADATA \"\" (/private/comment \"alice-secret\")");
            Assert.That(b.Ok("GETMETADATA \"\" /private/comment"), Does.Not.Contain("alice-secret"));
            Assert.That(a.Command("SETMETADATA \"\" (/private/comment \"changed\" /shared/admin \"mailto:bad@example.test\")"), Does.Contain(" NO "));
            Assert.That(a.Ok("GETMETADATA \"\" /private/comment"), Does.Contain("alice-secret"));
         }
      }
      [Test] public void RenameAndDeleteFollowFolderIdentity()
      {
         using (var c = new Client(Add("folder"))) {
            c.Ok("CREATE Old"); c.Ok("SETMETADATA Old (/shared/comment \"folder-value\")");
            c.Ok("RENAME Old New"); Assert.That(c.Ok("GETMETADATA New /shared/comment"), Does.Contain("folder-value"));
            c.Ok("DELETE New"); c.Ok("CREATE New");
            Assert.That(c.Ok("GETMETADATA New /shared/comment"), Does.Not.Contain("folder-value"));
         }
      }
      [Test] public void PublicFolderRequiresLookupAndContentRight()
      {
         var account = Add("aclmeta"); var folder = _settings.PublicFolders.Add("MetadataShare"); folder.Save();
         var p = folder.Permissions.Add(); p.PermissionAccountID = account.ID; p.PermissionType = eACLPermissionType.ePermissionTypeUser;
         p.set_Permission(eACLPermission.ePermissionLookup, true); p.Save();
         using (var c = new Client(account)) Assert.That(c.Command("GETMETADATA \"#Public.MetadataShare\" /shared/comment"), Does.Contain(" NO "));
         p.set_Permission(eACLPermission.ePermissionRead, true); p.Save();
         using (var c = new Client(account)) {
            c.Ok("SETMETADATA \"#Public.MetadataShare\" (/shared/comment \"allowed\")");
            Assert.That(c.Ok("GETMETADATA \"#Public.MetadataShare\" /shared/comment"), Does.Contain("allowed"));
         }
      }
      [Test] public void LimitsAndFailedBatchDoNotChangeExistingValues()
      {
         using (var c = new Client(Add("limits"))) {
            c.Ok("SETMETADATA INBOX (/private/comment \"before\")");
            c.Send("L SETMETADATA INBOX (/private/comment {65537}\r\n");
            Assert.That(c.Until("L"), Does.Contain("[METADATA MAXSIZE 65536]")); c.Ok("NOOP");
            var entries = new StringBuilder();
            for (int i = 0; i < 128; ++i) entries.Append(" /private/vendor/pcsag/n" + i + " \"v\"");
            Assert.That(c.Command("SETMETADATA INBOX (/private/comment \"changed\"" + entries + ")"), Does.Contain("[METADATA TOOMANY]"));
            Assert.That(c.Ok("GETMETADATA INBOX /private/comment"), Does.Contain("before"));
         }
      }
      [Test] public void ConcurrentSessionsKeepBothEntries()
      {
         var account = Add("concurrent");
         using (var a = new Client(account)) using (var b = new Client(account)) {
            Task.WaitAll(Task.Run(() => a.Ok("SETMETADATA INBOX (/private/vendor/pcsag/a \"one\")")),
                         Task.Run(() => b.Ok("SETMETADATA INBOX (/private/vendor/pcsag/b \"two\")")));
         }
         using (var c = new Client(account)) {
            string value = c.Ok("GETMETADATA (DEPTH infinity) INBOX /private/vendor/pcsag");
            Assert.That(value, Does.Contain("one")); Assert.That(value, Does.Contain("two"));
         }
      }
      [TestCase(false)]
      [TestCase(true)]
      public void ValueLoggingRequiresSeparateOptInEvenWithDebug(bool enabled)
      {
         var logging = _settings.Logging;
         bool oldEnabled = logging.Enabled, oldImap = logging.LogIMAP;
         bool oldDebug = logging.LogDebug, oldValues = logging.LogMetadataValues;
         try {
            logging.Enabled = true; logging.LogIMAP = true; logging.LogDebug = true;
            logging.LogMetadataValues = enabled;
            Assert.AreEqual(enabled, _application.Settings.Logging.LogMetadataValues);
            using (var c = new Client(Add("logmetadata"))) {
               LogHandler.DeleteCurrentDefaultLog();
               c.Ok("SETMETADATA INBOX (/private/comment \"PCS-metadata-log-marker\")");
               c.Ok("GETMETADATA INBOX /private/comment");
               c.Send("PCSLOGDONE NOOP\r\n"); c.Until("PCSLOGDONE");
               Assert.IsTrue(System.Threading.SpinWait.SpinUntil(
                  () => LogHandler.ReadCurrentDefaultLog().Contains("SENT: PCSLOGDONE OK"), 5000));
               string log = LogHandler.ReadCurrentDefaultLog();
               Assert.AreEqual(enabled, log.Contains("PCS-metadata-log-marker"));
               Assert.That(log, Does.Contain("metadata values omitted"));
            }
         } finally {
            logging.LogMetadataValues = oldValues; logging.LogDebug = oldDebug;
            logging.LogIMAP = oldImap; logging.Enabled = oldEnabled;
         }
      }
      [Test] public void AdministrativeServerEntriesAreVisibleThroughImap()
      {
         string comment = _settings.IMAPMetadataServerComment, admin = _settings.IMAPMetadataServerAdmin;
         try {
            _settings.IMAPMetadataServerComment = "PCS test comment";
            _settings.IMAPMetadataServerAdmin = "mailto:admin@example.test";
            using (var c = new Client(Add("adminmeta"))) {
               string response = c.Ok("GETMETADATA \"\" (/shared/comment /shared/admin)");
               Assert.That(response, Does.Contain("PCS test comment")); Assert.That(response, Does.Contain("mailto:admin@example.test"));
            }
         } finally { _settings.IMAPMetadataServerComment = comment; _settings.IMAPMetadataServerAdmin = admin; }
      }
   }
}
