# hMailServer — Codebase Guide for Agents

hMailServer is a free, open-source email server for Microsoft Windows, licensed under AGPLv3. It implements SMTP, IMAP, and POP3, and runs as a Windows service. The codebase is written primarily in C++ (server core) and C# (admin tools), targeting the Visual Studio v142 toolset (VS2026 with the v142 build tools installed) with 64-bit Windows builds.

## Repository Layout

The repository root contains two top-level directories plus a handful of config files:

```
hmailserver/          # All source code, tools, tests, installation scripts
libraries/            # Vendored third-party libraries checked into the repo
build/                # Scripts for building and running tests.
.editorconfig
.gitattributes
.gitignore
README.md
```

Everything of substance lives under `hmailserver/`.

---

## `hmailserver/` — Top-Level Structure

```
hmailserver/
  installation/       # InnoSetup scripts that produce the installer .exe
  source/             # All source code
```

### `installation/`

Contains InnoSetup 6 scripts (`.iss`) and third-party components bundled with the installer. The installer is built as the final step of the release pipeline. Do not add business logic here; this directory is purely packaging.

---

## `hmailserver/source/`

```
source/
  Addons/             # Various scripts, for example, default event scripts
  DBScripts/          # SQL scripts: create DB schema, upgrade old DBs
  Migration/          # Unpublished tools for migrating from other mail servers
  Server/             # The hMailServer service — main C++ codebase
  Tools/              # C# GUI tools (Administrator, DBSetup, etc.)
```

---

## `source/Server/` — The Core Mail Server

This is where almost all feature work happens. The entry point is the Visual Studio solution `source/Server/hMailServer/hMailServer.sln`.

```
Server/
  COM/                # COM/API layer (hMailServer public API)
  common/             # Shared C++ infrastructure used by all server components
  ExternalFetcher/    # POP3 download from remote servers (fetch-from-external)
  hMailServer/        # Service entry point (WinMain, Windows service wiring)
  IMAP/               # IMAP protocol implementation
  POP3/               # POP3 protocol implementation
  SMTP/               # SMTP protocol implementation
```

### `Server/COM/`

Defines and implements the COM interfaces that make up the hMailServer public API (the `.idl` file lives here). The hMailServer Administrator GUI, DBSetup, and any external scripts all talk to the server through this COM API. When adding a new configurable feature, the COM interface typically needs a new property or method.

### `Server/Common/`

Shared infrastructure used by SMTP, IMAP, POP3, and the COM layer. Broken into focused sub-folders:

| Sub-folder | Purpose |
|---|---|
| `AntiSpam/` | Anti-spam algorithms: SPF validation, SURBL lookups, DNS blacklists, greylisting, and score-based filtering |
| `AntiVirus/` | Anti-virus software integrations (Custom scanner, ClamAV scanner)|
| `Application/` | Application startup, configuration loading, scheduling, and logging |
| `BO/` | Business objects — domain-model classes for domains, accounts, aliases, distribution lists, rules, etc. This is the core domain layer |
| `Cache/` | In-memory caches that wrap the BO layer to reduce database round-trips |
| `Diagnostics/` | Diagnostic checks exposed through the Administrator GUI ("Run diagnostics") |
| `Mime/` | MIME encoding and decoding for message parsing and construction |
| `Persistence/` | ORM-like persistence layer — one class per business object, maps to DB columns |
| `Scripting/` | Server-side event hooks that fire VBScript/JScript event handlers |
| `SQL/` | Low-level database abstraction: connection management, parameterised queries; supports MySQL, MS SQL Server, PostgreSQL and SQL Server Compact |
| `TCPIP/` | Async networking using Boost.Asio: DNS resolution, connection management, TLS |
| `Threading/` | Thread pool, task queuing, and thread lifecycle management |
| `Tracking/` | Publish/subscribe notification bus between server components |
| `Util/` | Miscellaneous utilities; a mixed bag of helpers that don't fit elsewhere |

When adding a feature that persists new data, touch `BO/` for the domain object, `Persistence/` for database mapping, and `Cache/` if hot-path reads are expected.

### `Server/SMTP/`

Full SMTP server implementation: incoming message reception, relay decisions, delivery queue, bounce handling, DKIM signing and verification, and outbound delivery. This is the most complex protocol module. Key concepts: the delivery queue is disk-backed; outbound delivery is asynchronous via Boost.Asio.

### `Server/IMAP/`

IMAP4rev1 server implementation including IDLE, SORT, Quota, and ACL extensions. Each IMAP command has a corresponding command-handler class. Folder hierarchy and message flags are stored in the database via the Persistence layer.

### `Server/POP3/`

POP3 server implementation. Simpler than IMAP; messages are read from the same storage backend.

### `Server/ExternalFetcher/`

Implements the "fetch mail from external POP3 accounts" feature, where hMailServer connects as a POP3 *client* to external servers and downloads messages on behalf of local accounts.

### `Server/hMailServer/`

The Windows service shell: `WinMain`, service control handler, and the code that registers and starts the service. Does not contain protocol or business logic.

---

## `source/Tools/` — C# Administration Tools

Built by the separate solution `source/Tools/hMailServer Tools.sln`.

```
Tools/
  Administrator/                # The hMailServer Administrator desktop GUI (C#/WinForms)
                                # See hmailserver\source\Tools\Administrator\README.md for more information about Administrator.
  DataDirectorySynchronizer/    # Tool for synchronizing data directory with database.
  DBSetup/                      # Interactive DB creation tool (uses the COM API)
  DBSetupQuick/                 # Headless/scripted DB setup variant
  DBUpdater/                    # Schema migration tool for upgrading existing databases
  Shared/                       # Logic shared between different tools
```

`Administrator/` talks exclusively to the server through the COM API (`Server/COM/`). `DBSetup` and `DBUpdater` also go through the COM API. No tool accesses the database directly.

---

## `source/Addons/`

Various scripts, for example, default event scripts

---

## `source/DBScripts/`

SQL scripts that create the database schema from scratch (`CreateTables*.sql`), and upgrade scripts that move a database from one version to the next (`Upgrade<from>to<to><type>.sql`). They cover MySQL, MS SQL Server, PostgreSQL and SQL Server Compact. SQL Server Compact is created with `CreateTablesMSSQL.sql` but has its own upgrade scripts (`*MSSQLCE.sql`).

A schema change needs:
- upgrade scripts for all four database types, ending with `update hm_dbversion set value = <new version>`;
- the same change in the three `CreateTables*.sql` scripts, including the version they insert into `hm_dbversion`;
- the new version in `REQUIRED_DB_VERSION` in `Server/Common/Application/Constants.h`;
- the new script and version name in `Tools/DBUpdater/formMain.cs`.

---

## `test/`

The automated test suite.

```
test/
  RegressionTests/    # Integration test suite (C#, talks to a live running server via COM)
  VolumeTests/        # Long-running volume tests (200 000 messages, 100 MB messages, ...)
  VMTestRunner.Console/ # Runs the regression tests in Hyper-V virtual machines
```

`RegressionTests/` is the primary test suite — it executes against a real hMailServer instance and exercises it end-to-end over SMTP, IMAP, and POP3. The full suite covers 500+ scenarios.

`RegressionTests/Stress/` holds stress tests: concurrency and malformed input. They are part of
`RegressionTests.dll` and run when the test runner is asked to include stress tests.

`RegressionTests/Details/` holds detail tests: edge cases and RFC checks that go beyond what the
regression suite needs. They are `[Explicit]` and in the `Details` category, so no automated run
includes them. Run them by hand with `--where "cat == Details"`. A bug fix still needs its
regression test in the normal suite.

`VolumeTests/` is a separate assembly, built by `hMailServer Tests.sln`. Its tests push large
volumes through the server and take a long time to run, so they are never run automatically. Run
them by hand when needed:

```
nunit3-console.exe hmailserver\test\VolumeTests\bin\x64\Debug\VolumeTests.dll
```

`VMTestRunner.Console/` defines its runs in `TestEnvironments.json`. A run picks its suite with
`testSuite` (`RegressionTests` or `VolumeTests`), and `enablePageHeap` turns page heap on for
hMailServer.exe before the tests start, which needs the Debugging Tools for Windows feature of
the Windows SDK on the host. Runs with `"enabled": false` are left out of a normal run and only
execute when named:

```
VMTestRunner.Console.exe -i <installer> --test "Windows 10 - Page heap: Volume tests"
```

**Every bug fix and every new feature needs a regression test.** Add it to `RegressionTests/`,
next to the existing tests for the same protocol or area. For a bug fix, write the test first and
confirm it fails before the fix, so it is known to actually reproduce the issue.

---

## `libraries/`

Vendored third-party C++ libraries checked directly into the repository. Large external dependencies (OpenSSL, Boost, libpq, MariaDB Connector/C) are **not** included here and must be built separately using the `hMailServerLibs` environment variable; this folder holds the `build-*.ps1` scripts that build them.

---

## Key Architectural Patterns

**COM API as the seam.** All configuration and management goes through the COM API in `Server/COM/`. The GUI, test suite, and external scripts all use this interface. New features should expose configuration through COM.

**Layered persistence.** Data flows: `BO/` (domain object) → `Persistence/` (SQL mapping) → `SQL/` (connection/query execution). The `Cache/` layer sits in front of `Persistence/` for frequently-read objects.

**Boost.Asio for all networking.** The `TCPIP/` module wraps Boost.Asio. Protocol implementations (SMTP, IMAP, POP3) use async I/O through this layer.

**Event scripting.** `EventHandlers/` allows administrators to run VBScript/JScript at server-defined hook points (e.g., on message receive). This is exposed as an optional, sandboxed scripting layer.

**Database portability.** The SQL layer abstracts over MySQL, MS SQL Server, PostgreSQL and SQL Server Compact (the built-in database). Use parameterised queries exclusively; never construct SQL strings manually.

---

## Build Overview

| Artifact | Solution file |
|---|---|
| `hMailServer.exe` (the service) | `source/Server/hMailServer/hMailServer.sln` |
| Admin tools | `source/Tools/hMailServer Tools.sln` |
| Installer | `installation/hMailServer64.iss` (InnoSetup) |

**External dependencies** (not in repo): OpenSSL, Boost, PostgreSQL (libpq), MariaDB Connector/C (libmariadb). Set `%hMailServerLibs%` to the parent directory where these are built. See `README.md` for step-by-step build instructions.

**Branches:** `master` is the development branch for new features. Version branches (e.g., `5.6.2`) are used for bug fixes only.


# Running builds and tests

The below scripts will automatically locate prerequisites. They must be run using `powershell.exe` (not bash/sh). Use the `powershell.exe -NoProfile -ExecutionPolicy Bypass -File <script>` invocation from bash.

* Use `build/build.ps1` to build hMailServer server.
* Use `build/post-build.ps1` to copy DLLs and register the COM server after a successful build. It stops the
  service, copies the dependencies, registers the COM server if that is needed, and starts the service again.
  Only the registration needs elevation, and it is skipped when the build output is already registered and the
  type library is unchanged, so an ordinary rebuild does not prompt. Pass `-ForceRegister` to register anyway.
* Run `build/grant-service-control.ps1` once, elevated, to let your account start and stop the hMailServer
  service without a UAC prompt. Re-run it if the service is ever deleted and recreated.
* Use `build/build-tests.ps1` to build the regression test solution.
* Run the regression tests with the NUnit console runner from the restored packages, for example `hmailserver\test\RegressionTests\packages\NUnit.ConsoleRunner.<version>\tools\nunit3-console.exe hmailserver\test\RegressionTests\bin\x64\Debug\RegressionTests.dll`. They need an installed and running hMailServer, since they drive it through its COM API.


## PCS fork workspace rules

- Work on `pcs/main`; merge `origin/master` using `pcs/Update-Upstream.ps1`.
- `C:\Dev\Projekte\HmailServer` and everything below it is read-only. Never
  build, modify, delete, register services from, or write generated files there.
- Always override `hMailServerLibs` to this workspace's `out/libs` for builds;
  the machine-wide environment variable points into the read-only legacy tree.
- See `pcs/README.md` and `pcs/import-manifest.json` for the customization scope.
- Use `pcs/Prepare-Dependencies.ps1` and `pcs/Build.ps1` for release artifacts.
  These do not stop or register the installed hMailServer service.
- Live regression tests require an isolated disposable server/database. Do not
  run the destructive upstream setup against the existing installation.

### Required PCS extensions in future hMailServer versions

Preserve all extensions below whenever merging or porting a new upstream version.
They are permanent requirements of this fork, including their UI, COM properties,
persisted settings, server behavior and regression tests. Do not resolve merge
conflicts by dropping PCS code or replacing whole modified files with upstream
versions. Adapt the implementation to new upstream APIs while retaining these
behaviors. Remove or change them only on an explicit user request.

#### SMTP PickupDir

- Preserve the SMTP Pickup Directory tab in the Administrator, including enable
  and directory-path controls and their load/save behavior.
- Preserve `Settings.SMTPPickupDirEnabled` and `Settings.SMTPPickupDirPath`
  (IInterfaceSettings DISPIDs 10001 and 10002), and database settings
  `SmtpPickupDirEnable` and `SmtpPickupDirPath`. Preserve existing values when
  upgrading; initialize only missing settings and normalize legacy spelling.
- Keep importing completed `.eml` files with From, To and Cc parsing;
  `onlylocal.` files must remain limited to local recipients.
- Preserve non-overwriting `.work` claims, `.send`/`.error` archives, and
  collision-safe archive names. Never automatically requeue abandoned `.work`
  files: reconcile the delivery queue first to avoid duplicate delivery.
- Enable/disable and path changes must take effect without a service restart.
  Join the pickup worker before shutting down its server dependencies. A failed
  message-file write must not be reported as a successful queue insertion.
- Main implementation: `hmailserver/source/Server/ExternalPickup/`, Configuration,
  SMTPConfiguration, InterfaceSettings, and Administrator `ucProtocolSMTP`.
  Preserve `hmailserver/test/RegressionTests/SMTP/PcsPickup.cs`.

#### IMAP Log SEND FETCH

- Preserve the checkbox labelled exactly `Log SEND FETCH` under Settings > Logging,
  immediately to the right of IMAP. Default is false; persist its value and keep
  the UI load/save and enabled-state behavior.
- Preserve `Settings.Logging.LogSendFetch` (IInterfaceLogging DISPID 10001) and
  its current logging-mask bit 512. Check for upstream bit/DISPID collisions;
  if a migration becomes necessary, preserve saved values and document client
  compatibility. DISPIDs are scoped to their respective COM interfaces.
- When false, suppress sent data responses and continuation fragments produced
  by FETCH and UID FETCH, even with Debug enabled or LogLevel > 2. Continue to log
  received commands and tagged OK/NO/BAD completions when IMAP logging is enabled.
- When true, log these FETCH response lines even without Debug. Preserve the
  existing treatment of message literals and unsolicited STORE/IDLE updates.
  Logging must never alter the bytes delivered to the IMAP client.
- Classify FETCH response fragments at their producer, before asynchronous writes
  are queued. Do not infer a connection's FETCH state by scanning interleaved log
  lines; command completion and error paths must never leave suppression active.
- Main implementation: `IMAPSentLogPolicy.h`, `IMAPConnection`, `IMAPFetch`, Logger,
  Configuration, InterfaceLogging, the IDL and Administrator `ucLogging`.
  Preserve `pcs/tests/imap-sent-log-policy.cpp` and the LogSendFetch cases in
  `hmailserver/test/RegressionTests/IMAP/Fetch.cs`.

#### Required checks after upstream updates

- Review upstream changes affecting any PCS extension, even after a conflict-free
  merge. Keep the PCS Watchdog route-ID initialization, copying and 64-bit width
  from the original import as well.
- Run `python pcs/check-integration.py` to check upstream COM method order,
  extension DISPIDs and PickupDir SQL initialization. Extend the checks if the
  upstream interface or persistence model changes.
- Run `powershell.exe -NoProfile -ExecutionPolicy Bypass -File
  pcs/tests/Test-IMAPLogging.ps1` for the native log-filter regression tests.
- Build the server, Administrator and regression tests together using the PCS
  build workflow, so all binaries use the same generated COM type library.
- Run live PickupDir and FETCH logging tests only in an isolated disposable test
  installation. State explicitly when they were compiled but not executed.
- Keep `pcs/README.md` current with migrations or behavioral changes and retain
  `pcs/import-manifest.json` as the historical source record. The original legacy
  directory remains read-only throughout all updates.

#### IMAP METADATA (RFC 5464) and WebAdmin

- Preserve GETMETADATA/SETMETADATA, METADATA capability, server/mailbox scopes,
  /shared and per-account /private entries, DEPTH, MAXSIZE/LONGENTRIES, NIL deletion,
  empty values, UTF-8 and binary literal8. Do not announce ENABLE or send unsolicited
  METADATA notifications: these optional features are not implemented.
- Preserve the exact-byte TCP reader: consume only the advertised literal length,
  retain pipelined input, accept zero-length/multiple literals, and enforce bounds.
- Retain ACL lookup plus one content right, authenticated-only access, read-only
  /shared/admin over IMAP, and server-admin-only shared server writes. SET is atomic.
- Keep hm_pcs_metadata, binary-safe hex storage, owner isolation, 65536-byte value
  limits and 128 entries per shared/private scope. Follow folder IDs on rename;
  delete metadata transactionally with folders/accounts. Never drop stored values
  to resolve conflicts. INBOX rename remains unsupported by upstream.
- PCS schema 5714 extends upstream 5713. Retain all four 5713->5714 migrations,
  fresh schemas and DBUpdater entries. Run pcs/check-metadata-upstream.py before
  merging. Any upstream schema version change requires a designed migration for
  already-upgraded PCS installations; never reinterpret an existing 5714 database.
- Preserve Settings.IMAPMetadataEnabled, IMAPMetadataServerComment and
  IMAPMetadataServerAdmin (IInterfaceSettings DISPIDs 10003-10005), both Administrator
  and PHPWebAdmin controls, and server-admin authorization.
- Preserve Logging.LogMetadataValues (IInterfaceLogging DISPID 10002, mask 1024),
  default false and independent of Debug. Both logging UIs must expose exactly
  "Log METADATA values" beside IMAP. When off, omit values from input/output logs.
  When on, log at most 8 previews per command and 256 UTF-8 bytes per value;
  escape line breaks and mask binary/invalid UTF-8 data with length only.
- Preserve PHPWebAdmin PickupDir path-before-enable saving, Log SEND FETCH and
  METADATA settings; keep server-admin restrictions, CSRF fields and HTML escaping.
- Run native Test-IMAPMetadata.ps1, webadmin-pcs.php and compile PcsMetadata.cs.
  Live checks use Test-IsolatedMetadata.ps1 (with and without -LogValues), SQLCE,
  loopback port 11430 and the explicit /PCSIsolatedTest mode. NEVER use /Debug or
  /Test for isolation: normal lookup may select the installed server via registry.
  The test mode must validate its local INI and database/port before starting;
  stop through its .ini.stop marker and verify persistence after restart.
- The complete upstream NUnit suite still requires a separate disposable COM
  installation. Preserve native XML/7z backup and restore of METADATA, including
  binary/empty values and per-account private ownership. Store logical account
  addresses and individual folder path components, never numeric IDs. Remap only
  after domains/settings/folders have been restored. Validate the section before
  destructive restore; replace selected metadata transactionally. An absent legacy
  section is a no-op; an empty present section clears selected scopes.
- Shared server metadata follows Settings; private server metadata follows Domains.
  Mailbox metadata additionally requires Messages (upstream restores folders only
  with Messages): personal folders follow Domains, public folders follow Settings.
  Preserve unselected scopes and reject unresolved owner/folder references.
- Run pcs/tests/Test-MetadataBackup.ps1 against its disposable SQLCE fixture.
  Keep BackupRestore.MetadataSurvivesXmlBackupAndRestoreWithNewObjectIds in the
  normal NUnit suite. /PCSIsolatedTest backup actions must stay restricted to the
  validated local test INI/database, with no service registration or live migration.
- Official upstream remains origin. PCS publication target is remote pcs,
  https://github.com/PCSAGDev/hmailserver.git, branch PCSAGMods. Never force-push.
