#include "doctest/doctest.h"
#include "fixtures.hpp"
#include "ss/persist/session.hpp"

using namespace ss;
using namespace ss::persist;

static const char* kPath = "/shows/set.show";

namespace {
struct Env {
    MemFileSystem fs;
    FakeClock clock;
    ShowSession session{fs, clock, kPath};
    int snapshots = 0;
    Env() { fs.createDirs("/shows"); }
    bool tick(const std::string& name = "edited") {
        return session.tickAutosave([&](model::ShowDocument& d, JsonWriteOptions&) { ++snapshots; d = fx::sampleDoc(name); });
    }
};

// Schedule a second writer between the restore copy's readback and its publication.
struct ConcurrentCopyFs final : IFileSystem {
    MemFileSystem files;
    std::string destination;
    bool inserted = false;
    bool supportsPublication = true;

    Result<std::string> readFile(const std::string& path, std::uint64_t limit) override {
        auto result = files.readFile(path, limit);
        if (result && !destination.empty() && !inserted && path == destination + ".tmp") {
            files.put(destination, "other writer");
            inserted = true;
        }
        return result;
    }
    Status writeFile(const std::string& p, const std::string& data, bool flush) override { return files.writeFile(p, data, flush); }
    Result<bool> writeNewFile(const std::string& p, const std::string& data, bool flush) override { return files.writeNewFile(p, data, flush); }
    Status rename(const std::string& a, const std::string& b) override { return files.rename(a, b); }
    Status publishNewFile(const std::string& staged, const std::string& target) override {
        return supportsPublication ? files.publishNewFile(staged, target) : IFileSystem::publishNewFile(staged, target);
    }
    Status remove(const std::string& p) override { return files.remove(p); }
    bool exists(const std::string& p) override { return files.exists(p); }
    Result<std::vector<std::string>> listDir(const std::string& p) override { return files.listDir(p); }
    Status createDirs(const std::string& p) override { return files.createDirs(p); }
};
}  // namespace

TEST_CASE("REQ-X01: autosave waits 30 s after the first change and then writes only the recovery file") {
    Env e;
    CHECK_FALSE(e.tick());                         // clean: nothing to do
    e.session.noteChanged();
    e.clock.advance(secToNs(29));
    CHECK_FALSE(e.tick());
    CHECK(e.snapshots == 0);                       // snapshot is only taken when due
    e.clock.advance(secToNs(1));
    CHECK(e.tick("autosaved"));
    CHECK(e.snapshots == 1);
    CHECK(e.fs.exists(e.session.store().recoveryPath()));
    CHECK_FALSE(e.fs.exists(kPath));               // the user's file is never touched by autosave
    CHECK(e.session.dirty());                      // still unsaved relative to the user's file
    CHECK_FALSE(e.session.autosavePending());
    CHECK_FALSE(e.tick());
}

TEST_CASE("REQ-X01: more edits do not push the autosave deadline out (at most one write per 30 s)") {
    Env e;
    e.session.noteChanged();
    for (int i = 0; i < 29; ++i) { e.clock.advance(secToNs(1)); e.session.noteChanged(); CHECK_FALSE(e.tick()); }
    e.clock.advance(secToNs(1));
    CHECK(e.tick());
    e.session.noteChanged();
    e.clock.advance(secToNs(10));
    CHECK_FALSE(e.tick());                         // new window starts at the next change
    e.clock.advance(secToNs(20));
    CHECK(e.tick());
}

TEST_CASE("REQ-X01: failed autosave keeps the document dirty, keeps the recovery file, and retries after another window") {
    Env e;
    e.session.noteChanged();
    e.clock.advance(secToNs(30));
    REQUIRE(e.tick("first"));
    const std::string firstRecovery = e.fs.get(e.session.store().recoveryPath());
    e.session.noteChanged();
    e.clock.advance(secToNs(30));
    e.fs.resetOpCount();
    MemFileSystem::Fault f; f.atOp = 1; f.kind = MemFileSystem::FaultKind::DiskFull;
    e.fs.setFault(f);
    REQUIRE(e.tick("second"));
    REQUIRE(e.session.lastError().has_value());
    CHECK(e.session.lastError()->category == ErrorCategory::DiskFull);
    CHECK(e.session.autosavePending());
    CHECK(e.fs.get(e.session.store().recoveryPath()) == firstRecovery);   // old recovery file preserved
    e.fs.clearFault();
    CHECK_FALSE(e.tick());                          // not before the next window
    e.clock.advance(secToNs(30));
    CHECK(e.tick("second"));
    CHECK_FALSE(e.session.lastError().has_value());
    CHECK_FALSE(e.session.autosavePending());
}

TEST_CASE("REQ-X01: explicit save failure preserves dirty state and the old file, with a visible error") {
    Env e;
    REQUIRE(e.session.saveNow(fx::sampleDoc("v1")).ok());
    e.session.noteChanged();
    CHECK(e.session.dirty());
    e.fs.resetOpCount();
    MemFileSystem::Fault f; f.atOp = 4; f.kind = MemFileSystem::FaultKind::DiskFull;   // the fourth operation publishes the backup temporary file
    e.fs.setFault(f);
    const auto st = e.session.saveNow(fx::sampleDoc("v2"));
    REQUIRE_FALSE(st.ok());
    CHECK(e.session.dirty());
    REQUIRE(e.session.lastError().has_value());
    CHECK(e.session.lastError()->category == ErrorCategory::DiskFull);
    e.fs.clearFault();
    CHECK(e.session.store().load().value().parsed.doc.name == "v1");
    REQUIRE(e.session.saveNow(fx::sampleDoc("v2")).ok());
    CHECK_FALSE(e.session.dirty());
    CHECK_FALSE(e.session.lastError().has_value());
    CHECK(e.session.store().load().value().parsed.doc.name == "v2");
}

TEST_CASE("REQ-X01: crash recovery proposes a disarmed restored copy and never applies it automatically") {
    Env e;
    REQUIRE(e.session.saveNow(fx::sampleDoc("saved")).ok());
    REQUIRE(e.session.open().ok());
    e.session.noteChanged();
    e.clock.advance(secToNs(30));
    REQUIRE(e.tick("unsaved work"));
    // --- crash: new process, same files ---
    ShowSession next(e.fs, e.clock, kPath);
    auto prop = next.detectRecovery();
    REQUIRE(prop.ok());
    REQUIRE(prop.value().has_value());
    const auto& p = *prop.value();
    CHECK(p.showName == "unsaved work");
    CHECK(p.uncleanShutdown);
    CHECK(p.newerThanSavedFile);
    CHECK(p.startDisarmed);
    CHECK_FALSE(p.lightingArmed);
    CHECK_FALSE(p.broadcastLive);
    CHECK_FALSE(p.recordingActive);
    CHECK(p.restoredCopyPath != kPath);
    // the user's file is untouched until they decide
    CHECK(next.store().load().value().parsed.doc.name == "saved");
    auto restored = next.acceptRestore(p);
    REQUIRE(restored.ok());
    CHECK(restored.value().doc.name == "unsaved work");
    ShowStore copy(e.fs, e.clock, p.restoredCopyPath);
    CHECK(copy.load().value().parsed.doc.name == "unsaved work");
    CHECK(next.store().load().value().parsed.doc.name == "saved");   // original still not overwritten
    CHECK_FALSE(e.fs.exists(next.store().recoveryPath()));
    CHECK_FALSE(e.fs.exists(next.store().sessionLockPath()));
    // nothing left to propose
    CHECK_FALSE(next.detectRecovery().value().has_value());
}

TEST_CASE("REQ-X01: restore preserves a copy path occupied after the proposal") {
    Env e;
    REQUIRE(e.session.store().writeRecovery(fx::sampleDoc("recovered")).ok());
    const auto proposal = e.session.detectRecovery();
    REQUIRE(proposal.ok());
    REQUIRE(proposal.value().has_value());
    auto forged = *proposal.value();
    forged.restoredCopyPath = kPath;
    CHECK_FALSE(e.session.acceptRestore(forged).ok());
    CHECK_FALSE(e.fs.exists(kPath));
    const auto path = proposal.value()->restoredCopyPath;
    const auto existing = makeEnvelope(showToJson(fx::sampleDoc("existing copy")).value(), "save", 1);
    e.fs.put(path, existing);

    CHECK_FALSE(e.session.acceptRestore(*proposal.value()).ok());
    CHECK(e.fs.get(path) == existing);
    REQUIRE(e.fs.exists(e.session.store().recoveryPath()));
    const auto retry = e.session.detectRecovery();
    REQUIRE(retry.ok());
    REQUIRE(retry.value().has_value());
    CHECK(retry.value()->restoredCopyPath != path);
    REQUIRE(e.session.acceptRestore(*retry.value()).ok());
    CHECK(e.fs.get(path) == existing);
}

TEST_CASE("REQ-X01: restore preserves a competing file published during readback") {
    ConcurrentCopyFs fs;
    REQUIRE(fs.createDirs("/shows").ok());
    FakeClock clock;
    ShowSession session(fs, clock, kPath);
    REQUIRE(session.saveNow(fx::sampleDoc("original")).ok());
    REQUIRE(session.open().ok());
    REQUIRE(session.store().writeRecovery(fx::sampleDoc("unsaved work")).ok());
    const auto proposal = session.detectRecovery();
    REQUIRE(proposal.ok());
    REQUIRE(proposal.value().has_value());
    fs.destination = proposal.value()->restoredCopyPath;
    const auto primary = fs.files.get(kPath);
    const auto recovery = fs.files.get(session.store().recoveryPath());
    const auto marker = fs.files.get(session.store().sessionLockPath());
    fs.files.put(fs.destination + ".recovery", "other recovery");

    const auto restored = session.acceptRestore(*proposal.value());
    REQUIRE(fs.inserted);
    CHECK_FALSE(restored.ok());
    CHECK(fs.files.get(fs.destination) == "other writer");
    CHECK(fs.files.get(fs.destination + ".recovery") == "other recovery");
    CHECK_FALSE(fs.exists(fs.destination + ".tmp"));
    CHECK(fs.files.get(kPath) == primary);
    CHECK(fs.files.get(session.store().recoveryPath()) == recovery);
    CHECK(fs.files.get(session.store().sessionLockPath()) == marker);
}

TEST_CASE("REQ-X01: a backend without exclusive publication preserves the recovery") {
    ConcurrentCopyFs fs;
    fs.supportsPublication = false;
    REQUIRE(fs.createDirs("/shows").ok());
    FakeClock clock;
    ShowSession session(fs, clock, kPath);
    REQUIRE(session.open().ok());
    REQUIRE(session.store().writeRecovery(fx::sampleDoc()).ok());
    const auto proposal = session.detectRecovery();
    REQUIRE(proposal.ok());
    REQUIRE(proposal.value().has_value());
    const auto failed = session.acceptRestore(*proposal.value());
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().category == ErrorCategory::UnsupportedCapability);
    CHECK_FALSE(fs.exists(proposal.value()->restoredCopyPath));
    CHECK_FALSE(fs.exists(proposal.value()->restoredCopyPath + ".tmp"));
    CHECK(fs.exists(session.store().sessionLockPath()));
    CHECK(fs.exists(session.store().recoveryPath()));
}

TEST_CASE("REQ-X01: failed restore publication leaves recovery available for retry") {
    Env e;
    REQUIRE(e.session.open().ok());
    JsonWriteOptions options;
    options.extras.metadataJson = R"({"note":"preserved"})";
    options.extras.migrationHistory = {"1->2"};
    REQUIRE(e.session.store().writeRecovery(fx::sampleDoc("unsaved work"), options).ok());
    const auto proposal = e.session.detectRecovery();
    REQUIRE(proposal.ok());
    REQUIRE(proposal.value().has_value());
    const auto& copy = proposal.value()->restoredCopyPath;
    const auto recovery = e.fs.get(e.session.store().recoveryPath());
    const auto marker = e.fs.get(e.session.store().sessionLockPath());
    e.fs.put(copy + ".recovery", "separate autosave");

    e.fs.resetOpCount();
    e.fs.setFault({2, MemFileSystem::FaultKind::DiskFull}); // temp creation succeeds, publication fails
    const auto failed = e.session.acceptRestore(*proposal.value());
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().category == ErrorCategory::DiskFull);
    CHECK_FALSE(e.fs.exists(copy));
    CHECK_FALSE(e.fs.exists(copy + ".tmp"));
    CHECK(e.fs.get(e.session.store().sessionLockPath()) == marker);
    CHECK(e.fs.get(e.session.store().recoveryPath()) == recovery);
    e.fs.clearFault();
    REQUIRE(e.session.acceptRestore(*proposal.value()).ok());
    const auto saved = e.session.store().loadFile(copy);
    REQUIRE(saved.ok());
    CHECK(saved.value().parsed.doc.name == "unsaved work");
    CHECK(saved.value().parsed.extras.metadataJson == options.extras.metadataJson);
    CHECK(saved.value().parsed.extras.migrationHistory == options.extras.migrationHistory);
    CHECK(e.fs.get(copy + ".recovery") == "separate autosave");
}

TEST_CASE("REQ-X01: invalid autosave extras leave the previous recovery intact") {
    Env e;
    auto& store = e.session.store();
    REQUIRE(store.writeRecovery(fx::sampleDoc("recoverable")).ok());
    const auto previous = e.fs.get(store.recoveryPath());
    JsonWriteOptions options;
    options.extras.metadataJson = R"({"nested":{"exec":"ignored"}})";
    CHECK_FALSE(store.writeRecovery(fx::sampleDoc("invalid"), options).ok());
    CHECK(e.fs.get(store.recoveryPath()) == previous);
}

TEST_CASE("REQ-X01: recovery only accepts valid autosave envelopes") {
    Env e;
    REQUIRE(e.session.open().ok());
    const auto body = showToJson(fx::sampleDoc()).value();
    const auto path = e.session.store().recoveryPath();
    e.fs.put(path, makeEnvelope(body, "save", 1));
    CHECK_FALSE(e.session.detectRecovery().value().has_value());

    auto malformed = makeEnvelope(body, "autosave", 1);
    malformed.replace(malformed.find("saved=1"), 7, "saved=1oops");
    e.fs.put(path, malformed);
    CHECK_FALSE(e.session.detectRecovery().value().has_value());
}

TEST_CASE("REQ-X01: discarding a recovery proposal removes the autosave") {
    Env e;
    REQUIRE(e.session.open().ok());
    e.session.noteChanged();
    e.clock.advance(secToNs(30));
    REQUIRE(e.tick("lost"));
    ShowSession next(e.fs, e.clock, kPath);
    auto prop = next.detectRecovery();
    REQUIRE(prop.value().has_value());
    CHECK(prop.value()->savedWallUnixMs == 0);     // no saved file at all
    REQUIRE(next.discardRestore().ok());
    CHECK_FALSE(next.detectRecovery().value().has_value());
}

TEST_CASE("REQ-X01: torn or damaged autosave files are ignored, the saved file stays authoritative") {
    Env e;
    REQUIRE(e.session.saveNow(fx::sampleDoc("saved")).ok());
    REQUIRE(e.session.open().ok());
    e.fs.put(e.session.store().recoveryPath(), "STAGESIGNAL-SAVE 1 kind=autosave saved=99 bytes=999 sha256=00\n{");
    ShowSession next(e.fs, e.clock, kPath);
    CHECK_FALSE(next.detectRecovery().value().has_value());
    CHECK(next.store().load().value().parsed.doc.name == "saved");
}

TEST_CASE("REQ-X01: explicit save supersedes the autosave; clean exit leaves nothing to recover") {
    Env e;
    REQUIRE(e.session.open().ok());
    e.session.noteChanged();
    e.clock.advance(secToNs(30));
    REQUIRE(e.tick("auto"));
    REQUIRE(e.fs.exists(e.session.store().recoveryPath()));
    REQUIRE(e.session.saveNow(fx::sampleDoc("final")).ok());
    CHECK_FALSE(e.fs.exists(e.session.store().recoveryPath()));
    REQUIRE(e.session.closeClean().ok());
    ShowSession next(e.fs, e.clock, kPath);
    CHECK_FALSE(next.detectRecovery().value().has_value());
}

TEST_CASE("REQ-X01: a stale recovery older than the saved file is not offered after a clean session") {
    Env e;
    e.clock.advance(secToNs(5));
    REQUIRE(e.session.store().writeRecovery(fx::sampleDoc("old auto")).ok());
    e.clock.advance(secToNs(60));
    REQUIRE(e.session.store().save(fx::sampleDoc("saved later")).ok());
    // simulate a recovery file that somehow survived (older than the save)
    e.fs.put(e.session.store().recoveryPath(), makeEnvelope(showToJson(fx::sampleDoc("old auto")).value(), "autosave", 1));
    ShowSession next(e.fs, e.clock, kPath);
    CHECK_FALSE(next.detectRecovery().value().has_value());
}
