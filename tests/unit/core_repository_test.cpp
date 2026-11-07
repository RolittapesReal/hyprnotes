#include "hn/core/note_repository.h"
#include <QtTest>
#include <QCryptographicHash>
#include <algorithm>
#include <unistd.h>
using namespace hn::core;

static void writeFile(const QString &p, const QByteArray &b) {
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(b);
}
static QByteArray readFile(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>"); }
static QByteArray sha256(const QByteArray &b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256); }
static void replaceAtomically(const QString &p, const QByteArray &b) {
    QSaveFile f(p);
    f.setDirectWriteFallback(false);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(b);
    QVERIFY(f.commit());
}

class RepositoryTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_root, m_state;
    std::unique_ptr<NoteRepository> repo;
    QString abs(const QString &r) { return m_root.path() + "/" + r; }
private slots:
    void init() {
        QDir(m_root.path()).removeRecursively();
        QDir().mkpath(m_root.path());
        QDir(m_state.path()).removeRecursively();
        repo = std::make_unique<NoteRepository>(m_root.path(), m_state.path());
        repo->setDebounceMs(30);
    }
    void cleanup() {
        QFile::setPermissions(m_root.path(), QFile::Permissions(0x7755));
        repo.reset();
    }

    void createUniqueNames() {
        QCOMPARE(repo->create("", "Idea", "a"), QString("Idea.md"));
        QCOMPARE(repo->create("", "Idea", "b"), QString("Idea 2.md"));
        QCOMPARE(repo->create("", "Idea", "c"), QString("Idea 3.md"));
        QCOMPARE(readFile(abs("Idea.md")), QByteArray("a"));
        QCOMPARE(repo->create("", "", ""), QString("Untitled.md"));
        QCOMPARE(repo->create("", "../evil/x", ""), QString("evil x.md"));
    }
    void createInFolderAndTraversal() {
        QCOMPARE(repo->create("work/2026", "Plan", ""), QString("work/2026/Plan.md"));
        QVERIFY(QFileInfo::exists(abs("work/2026/Plan.md")));
        QString err;
        QVERIFY(repo->create("../outside", "x", "", &err).isEmpty());
        QVERIFY(!err.isEmpty());
        QVERIFY(!QFileInfo::exists(m_root.path() + "/../outside"));
        QVERIFY(repo->absolutePath("../x.md").isEmpty());
        QVERIFY(repo->absolutePath("/etc/passwd").isEmpty());
        QVERIFY(!repo->read("../x.md").ok);
    }
    void listAndRead() {
        writeFile(abs("a.md"), "alpha");
        writeFile(abs("sub/b.MD"), "beta");
        writeFile(abs("sub/deep/c.md"), "gamma");
        writeFile(abs("note.txt"), "skip");
        writeFile(abs(".hidden/d.md"), "skip");
        QDir().mkpath(abs("empty"));
        QStringList rels;
        for (auto &e : repo->list()) rels << e.relPath;
        rels.sort();
        QCOMPARE(rels, (QStringList{"a.md", "sub/b.MD", "sub/deep/c.md"}));
        QStringList f = repo->folders();
        f.sort();
        QCOMPARE(f, (QStringList{"empty", "sub", "sub/deep"}));
        auto s = repo->read("a.md");
        QVERIFY(s.ok);
        QCOMPARE(s.bytes, QByteArray("alpha"));
        QVERIFY(s.revision > 0);
        QVERIFY(!s.fileId.isEmpty());
        QVERIFY(s.mtime.isValid());
        QVERIFY(repo->read("a.md").revision > s.revision);
        QVERIFY(!repo->read("missing.md").ok);
    }
    void saveBasic() {
        writeFile(abs("n.md"), "v0");
        auto s = repo->read("n.md");
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        quint64 rev = repo->save("n.md", "v1", s.revision);
        QVERIFY(repo->isSaving("n.md"));
        QVERIFY(saved.wait(5000));
        QCOMPARE(saved.at(0).at(0).toString(), QString("n.md"));
        QCOMPARE(saved.at(0).at(1).toULongLong(), rev);
        QCOMPARE(readFile(abs("n.md")), QByteArray("v1"));
        QVERIFY(!repo->isSaving("n.md"));
        // a second save uses the new baseline without a re-read
        repo->save("n.md", "v2", rev);
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("v2"));
        // resolved recovery only
        QVERIFY(repo->recoverableDrafts().isEmpty());
    }
    void saveIsAtomicReplace() {
        writeFile(abs("n.md"), "v0");
        auto s = repo->read("n.md");
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("n.md", "v1", s.revision);
        QVERIFY(saved.wait(5000));
        QVERIFY(fileIdOf(abs("n.md")) != s.fileId); // new inode: written via temp + rename
        QCOMPARE(QDir(m_root.path()).entryList(QDir::Files | QDir::Hidden).size(), 1); // no temp leftovers
    }
    void coalescesPending() {
        writeFile(abs("n.md"), "v0");
        repo->read("n.md");
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        quint64 r1 = repo->save("n.md", "v1");
        repo->save("n.md", "v2");
        quint64 r3 = repo->save("n.md", "v3");
        QVERIFY(repo->hasPending("n.md"));
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() >= 2, 5000);
        QCOMPARE(saved.size(), 2); // r1 in flight, r2 replaced by r3
        QCOMPARE(saved.at(0).at(1).toULongLong(), r1);
        QCOMPARE(saved.at(1).at(1).toULongLong(), r3);
        QCOMPARE(readFile(abs("n.md")), QByteArray("v3"));
        QVERIFY(!repo->isSaving("n.md"));
    }
    void saveFailureReadOnlyDir() {
        if (geteuid() == 0) QSKIP("root ignores permissions");
        writeFile(abs("n.md"), "v0");
        repo->read("n.md");
        QVERIFY(QFile::setPermissions(m_root.path(), QFile::ReadOwner | QFile::ExeOwner));
        QSignalSpy failed(repo.get(), &NoteRepository::saveFailed);
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        quint64 rev = repo->save("n.md", "local edits");
        QVERIFY(failed.wait(5000));
        QCOMPARE(failed.at(0).at(0).toString(), QString("n.md"));
        QVERIFY(!failed.at(0).at(1).toString().isEmpty());
        QCOMPARE(failed.at(0).at(2).toULongLong(), rev);
        QCOMPARE(saved.size(), 0);
        // the file is writable itself; a direct-write fallback would have changed it
        QCOMPARE(readFile(abs("n.md")), QByteArray("v0"));
        // recovery copy survives, unresolved
        auto drafts = repo->recoverableDrafts();
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts[0].local, QByteArray("local edits"));
        QCOMPARE(drafts[0].previousDisk, QByteArray("v0"));
        // fix the problem and retry
        QVERIFY(QFile::setPermissions(m_root.path(), QFile::Permissions(0x7755)));
        repo->retry("n.md");
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("local edits"));
        QVERIFY(repo->recoverableDrafts().isEmpty());
    }
    void failedSaveThenNewerPendingRuns() {
        if (geteuid() == 0) QSKIP("root ignores permissions");
        writeFile(abs("n.md"), "v0");
        repo->read("n.md");
        QFile::setPermissions(m_root.path(), QFile::ReadOwner | QFile::ExeOwner);
        QSignalSpy failed(repo.get(), &NoteRepository::saveFailed);
        repo->save("n.md", "v1");
        repo->save("n.md", "v2");
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 2, 5000);
        QCOMPARE(repo->recoverableDrafts().first().local, QByteArray("v2"));
    }
    void conflictPreservesExternal() {
        writeFile(abs("n.md"), "base");
        auto s = repo->read("n.md");
        writeFile(abs("n.md"), "external edit");
        QSignalSpy conflict(repo.get(), &NoteRepository::conflict);
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        quint64 rev = repo->save("n.md", "my edit", s.revision);
        QVERIFY(conflict.wait(5000));
        QCOMPARE(conflict.at(0).at(0).toString(), QString("n.md"));
        QCOMPARE(conflict.at(0).at(1).toByteArray(), QByteArray("external edit"));
        QCOMPARE(conflict.at(0).at(2).toByteArray(), QByteArray("my edit"));
        QCOMPARE(conflict.at(0).at(3).toULongLong(), rev);
        QCOMPARE(saved.size(), 0);
        QCOMPARE(readFile(abs("n.md")), QByteArray("external edit")); // never overwritten
        auto drafts = repo->recoverableDrafts();
        QCOMPARE(drafts.size(), 1);
        QVERIFY(drafts[0].conflict);
        QCOMPARE(drafts[0].external, QByteArray("external edit"));
        QCOMPARE(drafts[0].local, QByteArray("my edit"));
        // explicit replace-disk
        repo->save("n.md", "my edit", s.revision, true);
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("my edit"));
        QVERIFY(repo->recoverableDrafts().isEmpty());
    }
    void conflictAfterReadResolved() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        writeFile(abs("n.md"), "external");
        auto s2 = repo->read("n.md"); // user reloads external version: new baseline
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("n.md", "merged", s2.revision);
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("merged"));
    }
    void conflictWhenNeverRead() {
        writeFile(abs("n.md"), "exists");
        QSignalSpy conflict(repo.get(), &NoteRepository::conflict);
        repo->save("n.md", "blind");
        QVERIFY(conflict.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("exists"));
    }
    void deletedNoteNotRecreated() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        QFile::remove(abs("n.md"));
        QSignalSpy removed(repo.get(), &NoteRepository::fileRemoved);
        QSignalSpy failed(repo.get(), &NoteRepository::saveFailed);
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("n.md", "dirty");
        QVERIFY(failed.wait(5000));
        QCOMPARE(removed.size(), 1);
        QVERIFY(!QFileInfo::exists(abs("n.md")));
        QCOMPARE(repo->recoverableDrafts().first().local, QByteArray("dirty"));
        repo->save("n.md", "dirty", 0, true); // explicit re-create
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("n.md")), QByteArray("dirty"));
    }

    void externalChangeDetected() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        repo->watch("n.md");
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        for (int i = 0; i < 5; ++i) writeFile(abs("n.md"), QByteArray("edit ") + QByteArray::number(i)); // burst
        QVERIFY(ext.wait(3000));
        QTest::qWait(200);
        QCOMPARE(ext.size(), 1); // coalesced
        QCOMPARE(ext.at(0).at(0).toString(), QString("n.md"));
    }
    void ownSaveIsNotExternal() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        repo->watch("n.md");
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("n.md", "mine");
        QVERIFY(saved.wait(5000));
        QTest::qWait(300);
        QCOMPARE(ext.size(), 0);
        QVERIFY(repo->isArmed("n.md"));
    }
    void atomicReplaceRearmsWatcher() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        repo->watch("n.md");
        QVERIFY(repo->isArmed("n.md"));
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        replaceAtomically(abs("n.md"), "one");
        QVERIFY(ext.wait(3000));
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("n.md"), 2000); // re-armed on the new inode
        replaceAtomically(abs("n.md"), "two");
        QTRY_COMPARE_WITH_TIMEOUT(ext.size(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("n.md"), 2000);
        // and a plain in-place write after two replacements is still seen
        writeFile(abs("n.md"), "three");
        QTRY_COMPARE_WITH_TIMEOUT(ext.size(), 3, 3000);
    }
    void watchedFileRemoved() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        repo->watch("n.md");
        QSignalSpy gone(repo.get(), &NoteRepository::fileRemoved);
        QFile::remove(abs("n.md"));
        QVERIFY(gone.wait(3000));
        QTest::qWait(150);
        QCOMPARE(gone.size(), 1);
        // reappears (e.g. sync tool): re-armed and compared again
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        writeFile(abs("n.md"), "back");
        QVERIFY(ext.wait(3000));
        QVERIFY(repo->isArmed("n.md"));
    }
    void libraryWatch() {
        QDir().mkpath(abs("sub"));
        repo->watchLibrary();
        QVERIFY(repo->libraryWatchComplete());
        QSignalSpy lib(repo.get(), &NoteRepository::libraryChanged);
        writeFile(abs("new.md"), "x");
        QVERIFY(lib.wait(3000));
        QCOMPARE(lib.at(0).at(0).toString(), QString());
        lib.clear();
        writeFile(abs("sub/inner.md"), "y");
        QVERIFY(lib.wait(3000));
        QCOMPARE(lib.at(0).at(0).toString(), QString("sub"));
        // newly created subfolders get watched too
        lib.clear();
        QDir().mkpath(abs("fresh"));
        QVERIFY(lib.wait(3000));
        QTest::qWait(100);
        lib.clear();
        writeFile(abs("fresh/z.md"), "z");
        QVERIFY(lib.wait(3000));
        QCOMPARE(lib.at(0).at(0).toString(), QString("fresh"));
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("fresh/z.md"), 2000);
    }
    void libraryWatchTracksClosedFileEditsAndRearmsAfterReplacement() {
        writeFile(abs("page.md"), "base");
        repo->watchLibrary();
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("page.md"), 2000);
        QSignalSpy changed(repo.get(), &NoteRepository::libraryChanged);

        writeFile(abs("page.md"), "in-place edit");
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 3000);
        QCOMPARE(changed.last().at(0).toString(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("page.md"), 2000);

        changed.clear();
        replaceAtomically(abs("page.md"), "atomic replacement");
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(repo->isArmed("page.md"), 2000);

        changed.clear();
        writeFile(abs("page.md"), "edit after atomic replacement");
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 3000);
    }
    void libraryWatchReportsChangedFilePathForTargetedIndexRefresh() {
        writeFile(abs("page.md"), "original text");
        repo->watchLibrary();
        QSignalSpy filesChanged(repo.get(), &NoteRepository::libraryFileChanged);

        writeFile(abs("page.md"), "modified text");
        QTRY_COMPARE_WITH_TIMEOUT(filesChanged.size(), 1, 3000);
        QCOMPARE(filesChanged.first().at(0).toString(), QString("page.md"));
    }
    void sessionUnwatchPreservesLibraryWatchAndLibraryDisablePreservesSessionWatch() {
        writeFile(abs("closed.md"), "closed baseline");
        writeFile(abs("open.md"), "open baseline");
        repo->read("open.md");
        repo->watchLibrary();
        repo->watch("open.md");
        repo->unwatch("open.md");
        QVERIFY(repo->isArmed("open.md")); // library tracking survives session teardown

        repo->read("open.md"); // restore the session's baseline after unwatch dropped idle state
        repo->watch("open.md");
        repo->watchLibrary(false);
        QVERIFY(!repo->libraryWatchComplete());
        QVERIFY(repo->isArmed("open.md")); // session tracking survives library-watch disable
        QVERIFY(!repo->isArmed("closed.md"));

        QSignalSpy libraryChanged(repo.get(), &NoteRepository::libraryChanged);
        QSignalSpy externalChanged(repo.get(), &NoteRepository::externalChange);
        writeFile(abs("closed.md"), "closed changed with library watch disabled");
        QTest::qWait(120);
        QCOMPARE(libraryChanged.size(), 0);

        writeFile(abs("open.md"), "open changed with session watch enabled");
        QTRY_COMPARE_WITH_TIMEOUT(externalChanged.size(), 1, 3000);
        QCOMPARE(libraryChanged.size(), 0);
    }
    void libraryWatchCanWatchTheSelectedRootThroughAnAlias() {
        writeFile(abs("inside.md"), "inside");
        QVERIFY(QDir().mkpath(m_state.path()));
        const QString alias = m_state.filePath("notes-alias");
        QVERIFY(QFile::link(m_root.path(), alias));
        NoteRepository aliasRepo(alias, m_state.filePath("alias-recovery"));
        aliasRepo.watchLibrary();
        QVERIFY(aliasRepo.libraryWatchComplete());
        QVERIFY(aliasRepo.isArmed("inside.md"));
    }
    void libraryWatchOfMissingRootIsIncomplete() {
        const QString missing = m_state.filePath("missing-library");
        NoteRepository missingRepo(missing, m_state.filePath("missing-recovery"));
        missingRepo.watchLibrary();
        QVERIFY(!missingRepo.libraryWatchComplete());
    }
    void renameAndRemove() {
        QString a = repo->create("", "A", "text");
        repo->read(a);
        repo->watch(a);
        QSignalSpy ren(repo.get(), &NoteRepository::renamed);
        QString err;
        QVERIFY(repo->rename(a, "moved/B.md", &err));
        QCOMPARE(ren.size(), 1);
        QVERIFY(!QFileInfo::exists(abs(a)));
        QCOMPARE(readFile(abs("moved/B.md")), QByteArray("text"));
        QVERIFY(repo->isArmed("moved/B.md"));
        // baseline moved with the note: saving works without conflict
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("moved/B.md", "new");
        QVERIFY(saved.wait(5000));
        QString c = repo->create("", "C", "");
        QVERIFY(!repo->rename(c, "moved/B.md", &err)); // never clobbers
        QVERIFY(QFileInfo::exists(abs(c)));
        QVERIFY(!repo->rename(c, "../x.md", &err));
        QVERIFY(repo->remove("moved/B.md"));
        QVERIFY(!QFileInfo::exists(abs("moved/B.md")));
        QVERIFY(!repo->remove("moved/B.md", &err));
        // no silent recreation on later events
        repo->reconcileNow();
        QTest::qWait(100);
        QVERIFY(!QFileInfo::exists(abs("moved/B.md")));
    }
    void reconcileNowFindsChangesWithoutEvents() {
        writeFile(abs("n.md"), "base");
        repo->read("n.md");
        repo->watch("n.md");
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        writeFile(abs("n.md"), "changed");
        repo->reconcileNow();
        QCOMPARE(ext.size(), 1);
        repo->reconcileNow();
        QCOMPARE(ext.size(), 1); // same content is not re-announced
    }

    void conditionalWriteExactSnapshotAndStaleSnapshot() {
        const QString rel = repo->create("", "conditional", "before");
        const QString id = fileIdOf(abs(rel));
        ConditionalWrite write{rel, id.toUtf8(), sha256("before"), "after", {}};
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::Saved);
        QVERIFY(result->revision > 0);
        QCOMPARE(readFile(abs(rel)), QByteArray("after"));
        const auto files = QDir(m_root.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        QVERIFY(std::none_of(files.cbegin(), files.cend(), [](const QString &n) { return n.contains(".hn-tmp."); }));

        write.expectedFileId = id.toUtf8();
        write.expectedSha256 = sha256("before");
        write.bytes = "stale must not replace";
        result.reset();
        repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::Conflict);
        QCOMPARE(readFile(abs(rel)), QByteArray("after"));
    }

    void secureSnapshotReturnsBoundedIdentityAndHash() {
        const QString rel = repo->create("", "snapshot", "snapshot bytes");
        ConditionalSnapshot snapshot;
        QString error;
        QVERIFY2(repo->readConditionalSnapshot(rel, &snapshot, &error), qPrintable(error));
        QCOMPARE(snapshot.bytes, QByteArray("snapshot bytes"));
        QCOMPARE(snapshot.fileId, fileIdOf(abs(rel)).toUtf8());
        QCOMPARE(snapshot.sha256, sha256(snapshot.bytes));

        QVERIFY(QFile::link(abs(rel), abs("snapshot-link.md")));
        QVERIFY(!repo->readConditionalSnapshot("snapshot-link.md", &snapshot, &error));

        writeFile(abs("large.md"), QByteArray(1024 * 1024 + 1, 'x'));
        QVERIFY(!repo->readConditionalSnapshot("large.md", &snapshot, &error));
        QVERIFY(!error.isEmpty());
    }

    void conditionalWriteMissingTargetAndUnsafeParents() {
        ConditionalWrite missing{"gone.md", "expected-device:expected-inode", sha256("previous"), "new", {}};
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(missing, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::Missing);

        QVERIFY(QDir().mkpath(abs("real")));
        QVERIFY(QFile::link(abs("real"), abs("alias")));
        ConditionalWrite symlinked{"alias/n.md", "expected-device:expected-inode", sha256("prior"), "new", {}};
        result.reset();
        repo->writeConditional(symlinked, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::UnsafePath);
        QVERIFY(!QFileInfo::exists(abs("real/n.md")));
    }

    void conditionalWriteRemovedTargetAndRootSwap() {
        const QString rel = repo->create("", "removed", "before");
        ConditionalWrite gone{rel, fileIdOf(abs(rel)).toUtf8(), sha256("before"), "after", {}};
        QVERIFY(QFile::remove(abs(rel)));
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(gone, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QVERIFY(result->kind == ConditionalWriteKind::Missing || result->kind == ConditionalWriteKind::Conflict);
        QVERIFY(!QFileInfo::exists(abs(rel)));

        const QString current = repo->create("", "root-swap", "before");
        ConditionalWrite swap{current, fileIdOf(abs(current)).toUtf8(), sha256("before"), "after", {}};
        const QString moved = m_state.filePath("old-root");
        bool hookRan = false;
        beforeRenameHook() = [&](const QString &p) {
            if (p != abs(current)) return;
            hookRan = true;
            QVERIFY(QDir().rename(m_root.path(), moved));
            QVERIFY(QDir().mkpath(m_root.path()));
            writeFile(abs(current), "replacement-root");
        };
        result.reset();
        repo->writeConditional(swap, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        beforeRenameHook() = nullptr;
        QVERIFY(hookRan);
        QVERIFY(result->kind != ConditionalWriteKind::Saved);
        QCOMPARE(readFile(abs(current)), QByteArray("replacement-root"));
    }

    void exclusiveCreateRequiresExistingFolderAndNeverOverwrites() {
        std::optional<ConditionalWriteResult> result;
        repo->createExclusive("missing", "Title", "one", [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QVERIFY(result->kind != ConditionalWriteKind::Saved);
        QVERIFY(!QFileInfo::exists(abs("missing/Title.md")));

        QVERIFY(QDir().mkpath(abs("existing")));
        result.reset();
        repo->createExclusive("existing", "Title", "one", [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::Saved);
        QCOMPARE(result->path, QString("existing/Title.md"));
        QCOMPARE(readFile(abs(result->path)), QByteArray("one"));
        result.reset();
        repo->createExclusive("existing", "Title", "two", [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::Saved);
        QVERIFY(result->path != QString("existing/Title.md"));
        QCOMPARE(readFile(abs("existing/Title.md")), QByteArray("one"));
    }

    void conditionalWriteRejectsFinalSymlinkAndCommitSwap() {
        writeFile(abs("target.md"), "external");
        QVERIFY(QFile::link(abs("target.md"), abs("link.md")));
        ConditionalWrite link{"link.md", "expected-device:expected-inode", sha256("prior"), "bad", {}};
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(link, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::UnsafePath);
        QCOMPARE(readFile(abs("target.md")), QByteArray("external"));

        const QString rel = repo->create("", "swap-content", "baseline");
        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "ours", {}};
        bool hookRan = false;
        beforeRenameHook() = [&](const QString &p) {
            if (p == abs(rel)) { hookRan = true; replaceAtomically(p, "racing external"); }
        };
        result.reset();
        repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        beforeRenameHook() = {};
        QVERIFY(hookRan);
        QVERIFY(result->kind != ConditionalWriteKind::Saved);
        QCOMPARE(readFile(abs(rel)), QByteArray("racing external"));
        const auto files = QDir(m_root.path()).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
        QVERIFY(std::none_of(files.cbegin(), files.cend(), [](const QString &n) { return n.contains(".hn-tmp."); }));
    }

    void conditionalWriteRejectsReplacedSiblingTemp() {
        for (bool replaceWithSymlink : {false, true}) {
            const QString rel = repo->create("", replaceWithSymlink ? "temp-link" : "temp-bytes", "baseline");
            const QString target = abs(rel);
            writeFile(abs("temp-attacker.md"), "attacker");
            bool hookRan = false;
            beforeRenameHook() = [&](const QString &p) {
                if (p != target) return;
                const QString prefix = "." + QFileInfo(target).fileName() + ".hn-tmp." + QString::number(getpid()) + ".";
                const auto entries = QDir(QFileInfo(target).absolutePath()).entryList({prefix + "*"}, QDir::Files | QDir::Hidden | QDir::System);
                if (entries.isEmpty()) return;
                hookRan = true;
                const QString temp = QFileInfo(target).absolutePath() + '/' + entries.first();
                QVERIFY(QFile::remove(temp));
                if (replaceWithSymlink) QVERIFY(QFile::link(abs("temp-attacker.md"), temp));
                else writeFile(temp, "forged temp");
            };
            ConditionalWrite write{rel, fileIdOf(target).toUtf8(), sha256("baseline"), "intended", {}};
            std::optional<ConditionalWriteResult> result;
            repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
            QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
            beforeRenameHook() = {};
            QVERIFY(hookRan);
            QVERIFY(result->kind != ConditionalWriteKind::Saved);
            QCOMPARE(readFile(target), QByteArray("baseline"));
        }
    }

    void conditionalExchangeRollbackPreservesLaterExternalVersion() {
        const QString rel = repo->create("", "post-exchange-race", "baseline");
        const QString target = abs(rel);
        bool hookRan = false;
        afterExchangeHook() = [&](const QString &p) {
            if (p == target) { hookRan = true; replaceAtomically(target, "external Y"); }
        };
        ConditionalWrite write{rel, fileIdOf(target).toUtf8(), sha256("baseline"), "intended", {}};
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        afterExchangeHook() = {};
        QVERIFY(hookRan);
        QCOMPARE(result->kind, ConditionalWriteKind::Conflict);
        QCOMPARE(readFile(target), QByteArray("external Y"));
        const auto drafts = repo->recovery().unresolved(m_root.path());
        auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
        QVERIFY(found != drafts.cend());
        QCOMPARE(found->external, QByteArray("external Y"));
    }

    void revokedPermitBlocksCommit() {
        const QString rel = repo->create("", "permit", "baseline");
        auto permit = std::make_shared<std::atomic_bool>(true);
        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "must not commit", permit};
        bool hookRan = false;
        beforeRenameHook() = [&](const QString &p) {
            if (p == abs(rel)) { hookRan = true; permit->store(false); }
        };
        std::optional<ConditionalWriteResult> result;
        repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        beforeRenameHook() = {};
        QVERIFY(hookRan);
        QVERIFY(result->kind != ConditionalWriteKind::Saved);
        QCOMPARE(readFile(abs(rel)), QByteArray("baseline"));
    }

    void recoveryFailureLeavesConditionalTargetUntouched() {
        const QString rel = repo->create("", "recovery-first", "baseline");
        const QString recoveryBlocker = m_state.filePath("recovery-is-a-file");
        writeFile(recoveryBlocker, "block");
        NoteRepository failingRecovery(m_root.path(), recoveryBlocker);
        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "must remain local", {}};
        std::optional<ConditionalWriteResult> result;
        failingRecovery.writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
        QCOMPARE(result->kind, ConditionalWriteKind::IoError);
        QCOMPARE(readFile(abs(rel)), QByteArray("baseline"));
    }

    void conditionalWriteRefusesToOverwriteUnresolvedRecovery() {
        for (bool removeTarget : {false, true}) {
            const QString rel = repo->create("", removeTarget ? "draft-removed" : "draft-present", "baseline");
            const QByteArray expectedFileId = fileIdOf(abs(rel)).toUtf8();
            const QByteArray previous = "baseline";
            QString err;
            QVERIFY(repo->recovery().writePending(m_root.path(), rel, "preserved draft", &previous, 17, &err));
            QVERIFY(repo->recovery().writeExternal(m_root.path(), rel, "preserved external", &err));
            if (removeTarget) QVERIFY(QFile::remove(abs(rel)));
            else writeFile(abs(rel), "disk changed");
            const QString metaPath = m_state.path() + "/unresolved/"
                + QString::fromLatin1(contentHash((m_root.path() + QChar(0) + rel).toUtf8()).toHex()) + "/meta.json";
            QFile beforeMeta(metaPath);
            QVERIFY(beforeMeta.open(QIODevice::ReadOnly));
            const QByteArray metadata = beforeMeta.readAll();

            ConditionalWrite write{rel, expectedFileId, sha256("baseline"), "new assistant bytes", {}};
            std::optional<ConditionalWriteResult> result;
            repo->writeConditional(write, [&](ConditionalWriteResult r) { result = r; });
            QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 5000);
            QCOMPARE(result->kind, ConditionalWriteKind::Refused);
            QFile afterMeta(metaPath);
            QVERIFY(afterMeta.open(QIODevice::ReadOnly));
            QCOMPARE(afterMeta.readAll(), metadata);
            const auto drafts = repo->recovery().unresolved(m_root.path());
            auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
            QVERIFY(found != drafts.cend());
            QCOMPARE(found->local, QByteArray("preserved draft"));
            QCOMPARE(found->external, QByteArray("preserved external"));
            if (removeTarget) QVERIFY(!QFileInfo::exists(abs(rel)));
            else QCOMPARE(readFile(abs(rel)), QByteArray("disk changed"));
        }
    }

    void ordinarySaveQueuedBehindConditionalKeepsItsOldBaseline() {
        Worker worker;
        NoteRepository queuedRepo(m_root.path(), m_state.path(), nullptr, &worker);
        const QString rel = queuedRepo.create("", "queued-draft", "baseline");
        const NoteSnapshot base = queuedRepo.read(rel);
        std::promise<void> entered;
        std::promise<void> release;
        auto releaseFuture = release.get_future().share();
        worker.setBeforeDequeueHookForTest(Worker::Save, QString(), [&] {
            entered.set_value();
            releaseFuture.wait();
        });
        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "conditional bytes", {}};
        std::optional<ConditionalWriteResult> conditional;
        queuedRepo.writeConditional(write, [&](ConditionalWriteResult r) { conditional = r; });
        if (entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
            release.set_value();
            QFAIL("worker did not reach the deterministic save gate");
        }
        QSignalSpy conflicts(&queuedRepo, &NoteRepository::conflict);
        queuedRepo.save(rel, "editor draft", base.revision);
        QVERIFY(queuedRepo.hasPending(rel));
        release.set_value();
        QTRY_VERIFY_WITH_TIMEOUT(conditional.has_value(), 5000);
        QCOMPARE(conditional->kind, ConditionalWriteKind::Saved);
        QTRY_COMPARE_WITH_TIMEOUT(conflicts.size(), 1, 5000);
        QCOMPARE(readFile(abs(rel)), QByteArray("conditional bytes"));
        const auto drafts = queuedRepo.recovery().unresolved(m_root.path());
        auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
        QVERIFY(found != drafts.cend());
        QCOMPARE(found->local, QByteArray("editor draft"));
        QCOMPARE(found->external, QByteArray("conditional bytes"));
    }

    void savedSignalSaveCoalescesOverAnOlderPendingSave() {
        for (bool hasOlderPending : {false, true}) {
            Worker worker;
            NoteRepository queuedRepo(m_root.path(), m_state.path(), nullptr, &worker);
            const QString rel = queuedRepo.create("", hasOlderPending ? "signal-pending" : "signal-alone", "baseline");
            const NoteSnapshot base = queuedRepo.read(rel);
            std::promise<void> entered;
            std::promise<void> release;
            auto releaseFuture = release.get_future().share();
            worker.setBeforeDequeueHookForTest(Worker::Save, QString(), [&] { entered.set_value(); releaseFuture.wait(); });
            ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "conditional B", {}};
            std::optional<ConditionalWriteResult> conditional;
            queuedRepo.writeConditional(write, [&](ConditionalWriteResult r) { conditional = r; });
            if (entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
                release.set_value();
                QFAIL("worker did not reach the deterministic save gate");
            }
            QSignalSpy saved(&queuedRepo, &NoteRepository::saved);
            QSignalSpy conflicts(&queuedRepo, &NoteRepository::conflict);
            bool submittedNewer = false;
            connect(&queuedRepo, &NoteRepository::saved, &queuedRepo, [&](const QString &path, quint64) {
                if (path == rel && !submittedNewer) { submittedNewer = true; queuedRepo.save(rel, "newer D", base.revision); }
            });
            if (hasOlderPending) {
                queuedRepo.save(rel, "older C", base.revision);
                QVERIFY(queuedRepo.hasPending(rel));
            }
            release.set_value();
            QTRY_VERIFY_WITH_TIMEOUT(conditional.has_value(), 5000);
            QCOMPARE(conditional->kind, ConditionalWriteKind::Saved);
            QTRY_COMPARE_WITH_TIMEOUT(conflicts.size(), 1, 5000);
            QCOMPARE(saved.size(), 1); // only conditional B was saved
            QCOMPARE(readFile(abs(rel)), QByteArray("conditional B"));
            const auto drafts = queuedRepo.recovery().unresolved(m_root.path());
            auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
            QVERIFY(found != drafts.cend());
            QCOMPARE(found->local, QByteArray("newer D"));
            QCOMPARE(found->external, QByteArray("conditional B"));
        }
    }

    void conditionalCompletionDoesNotDrainWhileReentrantSaveIsInflight() {
        Worker worker;
        NoteRepository queuedRepo(m_root.path(), m_state.path(), nullptr, &worker);
        const QString rel = queuedRepo.create("", "signal-drain", "baseline");
        const NoteSnapshot base = queuedRepo.read(rel);
        std::promise<void> entered;
        std::promise<void> release;
        auto releaseFuture = release.get_future().share();
        struct ReleaseOnExit {
            std::promise<void> &promise;
            ~ReleaseOnExit() { try { promise.set_value(); } catch (...) {} }
        } releaseOnExit{release};

        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "conditional B", {}};
        std::optional<ConditionalWriteResult> conditional;
        QSignalSpy conflicts(&queuedRepo, &NoteRepository::conflict);
        bool submitted = false;
        connect(&queuedRepo, &NoteRepository::saved, &queuedRepo, [&](const QString &path, quint64) {
            if (path != rel || submitted) return;
            submitted = true;
            worker.setBeforeDequeueHookForTest(Worker::Save, QString(), [&] {
                entered.set_value();
                releaseFuture.wait();
            });
            queuedRepo.save(rel, "newer D", base.revision);
            queuedRepo.save(rel, "latest E", base.revision);
            QVERIFY(queuedRepo.hasPending(rel));
        });
        queuedRepo.writeConditional(write, [&](ConditionalWriteResult r) { conditional = r; });

        QTRY_VERIFY_WITH_TIMEOUT(conditional.has_value(), 5000);
        QCOMPARE(conditional->kind, ConditionalWriteKind::Saved);
        QCOMPARE(entered.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);
        QVERIFY(queuedRepo.hasPending(rel));
        QCOMPARE(readFile(abs(rel)), QByteArray("conditional B"));
        release.set_value();
        QTRY_COMPARE_WITH_TIMEOUT(conflicts.size(), 2, 5000);
        QCOMPARE(readFile(abs(rel)), QByteArray("conditional B"));
        const auto drafts = queuedRepo.recovery().unresolved(m_root.path());
        auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
        QVERIFY(found != drafts.cend());
        QCOMPARE(found->local, QByteArray("latest E"));
        QCOMPARE(found->external, QByteArray("conditional B"));
    }

    void staleReentrantSaveCannotRecreateDeletedTarget() {
        Worker worker;
        NoteRepository queuedRepo(m_root.path(), m_state.path(), nullptr, &worker);
        const QString rel = queuedRepo.create("", "signal-deleted", "baseline");
        const NoteSnapshot base = queuedRepo.read(rel);
        std::promise<void> entered;
        std::promise<void> release;
        auto releaseFuture = release.get_future().share();
        worker.setBeforeDequeueHookForTest(Worker::Save, QString(), [&] { entered.set_value(); releaseFuture.wait(); });
        ConditionalWrite write{rel, fileIdOf(abs(rel)).toUtf8(), sha256("baseline"), "conditional B", {}};
        std::optional<ConditionalWriteResult> conditional;
        queuedRepo.writeConditional(write, [&](ConditionalWriteResult r) { conditional = r; });
        if (entered.get_future().wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
            release.set_value();
            QFAIL("worker did not reach the deterministic save gate");
        }
        QSignalSpy saved(&queuedRepo, &NoteRepository::saved);
        QSignalSpy failed(&queuedRepo, &NoteRepository::saveFailed);
        queuedRepo.save(rel, "older C", base.revision);
        bool submittedNewer = false;
        connect(&queuedRepo, &NoteRepository::saved, &queuedRepo, [&](const QString &path, quint64) {
            if (path == rel && !submittedNewer) {
                submittedNewer = true;
                QFile::remove(abs(rel));
                queuedRepo.save(rel, "newer D", base.revision);
            }
        });
        release.set_value();
        QTRY_VERIFY_WITH_TIMEOUT(conditional.has_value(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QCOMPARE(saved.size(), 1);
        QVERIFY(!QFileInfo::exists(abs(rel)));
        const auto drafts = queuedRepo.recovery().unresolved(m_root.path());
        auto found = std::find_if(drafts.cbegin(), drafts.cend(), [&](const RecoveryEntry &e) { return e.relPath == rel; });
        QVERIFY(found != drafts.cend());
        QCOMPARE(found->local, QByteArray("newer D"));
    }

    // D1: an external atomic replace landing between the conflict check and the rename must not be lost.
    void externalWriteBetweenCheckAndRenameIsKept() {
        QString rel = repo->create("", "race", "base\n");
        repo->read(rel);
        QSignalSpy conflict(repo.get(), &NoteRepository::conflict), saved(repo.get(), &NoteRepository::saved);
        const QString target = abs(rel); // the hook also fires for recovery-file writes
        beforeRenameHook() = [&](const QString &p) { if (p == target) replaceAtomically(p, "EXT\n"); };
        repo->save(rel, "LOCAL\n");
        QTRY_COMPARE(conflict.size(), 1);
        beforeRenameHook() = nullptr;
        QCOMPARE(saved.size(), 0);
        QCOMPARE(conflict[0][1].toByteArray(), QByteArray("EXT\n"));
        QCOMPARE(readFile(abs(rel)), QByteArray("EXT\n")); // disk untouched: external version stays
        bool localKept = false;
        for (const auto &e : repo->recovery().unresolved()) localKept |= e.local == "LOCAL\n" && e.external == "EXT\n";
        QVERIFY(localKept);
    }
    // D2: temp files of dead writers are swept on open; live ones are not.
    void staleTempsSweptOnOpen() {
        writeFile(abs("a.md"), "x");
        writeFile(abs(".a.md.hn-tmp.2147483646.0"), "orphan");
        writeFile(abs(QString(".a.md.hn-tmp.%1.0").arg(getpid())), "live");
        NoteRepository again(m_root.path(), m_state.path());
        QVERIFY(!QFileInfo::exists(abs(".a.md.hn-tmp.2147483646.0")));
        QVERIFY(QFileInfo::exists(abs(QString(".a.md.hn-tmp.%1.0").arg(getpid()))));
        QVERIFY(QFileInfo::exists(abs("a.md")));
    }
    // D3: pruning tracks the running total instead of re-walking history.
    void pruneEvictsOldestPastCap() {
        RecoveryStore rs(m_state.path() + "/cap", 2500);
        for (int i = 0; i < 5; ++i) { QString e; QVERIFY(rs.writePending("r", "n" + QString::number(i), QByteArray(1000, 'a'), nullptr, 0, &e)); rs.resolve("r", "n" + QString::number(i)); QTest::qWait(2); }
        QVERIFY(rs.resolvedBytes() <= 2500 + 400);
        QVERIFY(QDir(m_state.path() + "/cap/resolved").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() < 5);
    }
    // D4: a continuous writer is reported within the max wait, not only when it pauses.
    void continuousWriterReportedWithinMaxWait() {
        QString rel = repo->create("", "busy", "0");
        repo->read(rel);
        repo->watch(rel);
        repo->setDebounceMs(200);
        QSignalSpy ext(repo.get(), &NoteRepository::externalChange);
        QElapsedTimer t; t.start();
        int i = 0;
        while (t.elapsed() < 1500 && ext.isEmpty()) { replaceAtomically(abs(rel), QByteArray::number(++i)); QTest::qWait(50); }
        QVERIFY2(!ext.isEmpty() && t.elapsed() < 1200, qPrintable(QString::number(t.elapsed())));
    }

    // Secure-save admission binds the live repository baseline to the exact disk snapshot.
    void secureSaveAdmissionRequiresExactBaselineAndDoesNotResetIt() {
        const QString rel = repo->create("", "guarded", "baseline");
        const auto disk = repo->read(rel);
        ConditionalSnapshot expected;
        QVERIFY(repo->readConditionalSnapshot(rel, &expected));
        QString error;
        QVERIFY(repo->enableSecureSaves(rel, disk.revision, expected, &error));

        const QString other = repo->create("", "other", "different");
        const auto otherDisk = repo->read(other);
        ConditionalSnapshot wrong;
        QVERIFY(repo->readConditionalSnapshot(other, &wrong));
        QVERIFY(!repo->enableSecureSaves(rel, otherDisk.revision, wrong, &error));
        QVERIFY(!error.isEmpty());
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        const auto rev = repo->save(rel, "first guarded write", disk.revision);
        QVERIFY(saved.wait(5000));
        QCOMPARE(saved.first().at(1).toULongLong(), rev);
        QCOMPARE(readFile(abs(rel)), QByteArray("first guarded write"));
    }

    // Core guarding survives watcher State deletion and blocks parent-symlink redirection.
    void secureSaveGuardSurvivesUnwatchRewatchAndParentSwap() {
        QDir().mkpath(abs("folder"));
        writeFile(abs("folder/n.md"), "base");
        const auto disk = repo->read("folder/n.md");
        ConditionalSnapshot expected;
        QVERIFY(repo->readConditionalSnapshot("folder/n.md", &expected));
        QString error;
        QVERIFY(repo->enableSecureSaves("folder/n.md", disk.revision, expected, &error));
        repo->unwatch("folder/n.md");
        repo->watch("folder/n.md");

        const QString outside = m_root.path() + "-outside";
        QDir().mkpath(outside);
        writeFile(outside + "/n.md", "outside sentinel");
        QVERIFY(QDir(abs("folder")).rename(abs("folder"), abs("folder.saved")));
        QVERIFY(::symlink(QFile::encodeName(outside).constData(), QFile::encodeName(abs("folder")).constData()) == 0);

        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        QSignalSpy failed(repo.get(), &NoteRepository::saveFailed);
        repo->save("folder/n.md", "assisted bytes", disk.revision);
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() + failed.size() == 1, 5000);
        QCOMPARE(readFile(outside + "/n.md"), QByteArray("outside sentinel"));
        QString copyError;
        QVERIFY(repo->createSecureCopy("folder", "guarded copy", "assisted copy", &copyError).isEmpty());
        QVERIFY(!copyError.isEmpty());
        QCOMPARE(readFile(outside + "/guarded copy.md"), QByteArray("<missing>"));

        QVERIFY(QFile::remove(abs("folder")));
        QVERIFY(QDir().rename(abs("folder.saved"), abs("folder")));
        repo->retry("folder/n.md");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000);
        QCOMPARE(readFile(abs("folder/n.md")), QByteArray("assisted bytes"));
        QCOMPARE(readFile(outside + "/n.md"), QByteArray("outside sentinel"));
    }

    void secureSaveReleaseIsExplicitAndRequiresSettledRepository() {
        const QString rel = repo->create("", "lifecycle", "base");
        const auto disk = repo->read(rel);
        ConditionalSnapshot expected;
        QVERIFY(repo->readConditionalSnapshot(rel, &expected));
        QVERIFY(repo->enableSecureSaves(rel, disk.revision, expected));
        repo->watch(rel);
        repo->save(rel, "pending");
        QVERIFY(!repo->releaseSecureSaves(rel));
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() == 1, 5000);
        QVERIFY(!repo->releaseSecureSaves(rel));
        repo->unwatch(rel);
        QVERIFY(repo->releaseSecureSaves(rel));
    }

    void sequentialGuardedAutosavesUseAuthenticatedPredecessorIdentity() {
        const QString rel = repo->create("", "sequence", "base");
        const auto disk = repo->read(rel);
        ConditionalSnapshot expected;
        QVERIFY(repo->readConditionalSnapshot(rel, &expected));
        QVERIFY(repo->enableSecureSaves(rel, disk.revision, expected));
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        const quint64 first = repo->save(rel, "first", disk.revision);
        const quint64 second = repo->save(rel, "second", first);
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, 5000);
        QCOMPARE(saved.at(0).at(1).toULongLong(), first);
        QCOMPARE(saved.at(1).at(1).toULongLong(), second);
        QCOMPARE(readFile(abs(rel)), QByteArray("second"));
    }

    void guardedForceAndRecreateStayOnSecurePrimitive() {
        const QString rel = repo->create("", "force", "base");
        const auto disk = repo->read(rel);
        ConditionalSnapshot expected;
        QVERIFY(repo->readConditionalSnapshot(rel, &expected));
        QVERIFY(repo->enableSecureSaves(rel, disk.revision, expected));
        QSignalSpy saved(repo.get(), &NoteRepository::saved);

        writeFile(abs(rel), "external");
        repo->save(rel, "replace disk", disk.revision, true);
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 5000);
        QCOMPARE(readFile(abs(rel)), QByteArray("replace disk"));

        QFile::remove(abs(rel));
        repo->save(rel, "recreated", saved.last().at(1).toULongLong(), true);
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, 5000);
        QCOMPARE(readFile(abs(rel)), QByteArray("recreated"));
    }

    void guardedAdmissionRejectsMissingOldRevisionAndCapacityWithoutEviction() {
        const QString rel = repo->create("", "cap-first", "base");
        auto first = repo->read(rel);
        ConditionalSnapshot firstDisk;
        QVERIFY(repo->readConditionalSnapshot(rel, &firstDisk));
        QVERIFY(!repo->enableSecureSaves(rel, first.revision + 1, firstDisk));
        QVERIFY(repo->enableSecureSaves(rel, first.revision, firstDisk));

        const QString neverRead = repo->create("", "never-read", "bytes");
        ConditionalSnapshot absentBaseline;
        QVERIFY(repo->readConditionalSnapshot(neverRead, &absentBaseline));
        QVERIFY(!repo->enableSecureSaves(neverRead, 0, absentBaseline));

        for (int i = 0; i < 256; ++i) {
            const QString path = QString("cap-%1.md").arg(i);
            writeFile(abs(path), "x");
            const auto snapshot = repo->read(path);
            ConditionalSnapshot secure;
            QVERIFY(repo->readConditionalSnapshot(path, &secure));
            if (i == 255) QVERIFY(!repo->enableSecureSaves(path, snapshot.revision, secure));
            else QVERIFY(repo->enableSecureSaves(path, snapshot.revision, secure));
        }
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save(rel, "still guarded", first.revision);
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs(rel)), QByteArray("still guarded"));
    }

    void secureRootPinsOnFirstUseAfterNormalCreationAndRejectsLaterSwap() {
        QTemporaryDir parent;
        const QString library = parent.path() + "/late-library";
        const QString state = parent.path() + "/state";
        NoteRepository late(library, state);
        const QString rel = late.create("", "first", "base");
        QVERIFY(!rel.isEmpty());
        const auto baseline = late.read(rel);
        ConditionalSnapshot disk;
        QVERIFY(late.readConditionalSnapshot(rel, &disk));
        QVERIFY(late.enableSecureSaves(rel, baseline.revision, disk));

        const QString moved = parent.path() + "/moved-library";
        QVERIFY(QDir().rename(library, moved));
        const QString outside = parent.path() + "/outside";
        QDir().mkpath(outside);
        writeFile(outside + "/first.md", "outside sentinel");
        QVERIFY(::symlink(QFile::encodeName(outside).constData(), QFile::encodeName(library).constData()) == 0);

        QSignalSpy saved(&late, &NoteRepository::saved);
        QSignalSpy failed(&late, &NoteRepository::saveFailed);
        late.save(rel, "must stay pinned", baseline.revision);
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() + failed.size() == 1, 5000);
        QCOMPARE(readFile(outside + "/first.md"), QByteArray("outside sentinel"));
    }

    void secureSaveGuardTransfersAcrossSafeRename() {
        QDir().mkpath(abs("renamed"));
        writeFile(abs("source.md"), "base");
        const auto baseline = repo->read("source.md");
        ConditionalSnapshot disk;
        QVERIFY(repo->readConditionalSnapshot("source.md", &disk));
        QVERIFY(repo->enableSecureSaves("source.md", baseline.revision, disk));
        QString error;
        QVERIFY2(repo->rename("source.md", "renamed/destination.md", &error), qPrintable(error));
        QSignalSpy saved(repo.get(), &NoteRepository::saved);
        repo->save("renamed/destination.md", "guard stayed with inode");
        QVERIFY(saved.wait(5000));
        QCOMPARE(readFile(abs("renamed/destination.md")), QByteArray("guard stayed with inode"));
    }

    void onlyClaimedLiveSessionMayAdmitItsOwnRecoveryDraft() {
        const QString owned = repo->create("", "owned-draft", "base");
        const auto baseline = repo->read(owned);
        ConditionalSnapshot disk;
        QVERIFY(repo->readConditionalSnapshot(owned, &disk));
        QString error;
        QVERIFY(repo->recovery().writePending(m_root.path(), owned, "restored local", &baseline.bytes,
                                              baseline.revision, &error));
        repo->watch(owned);
        repo->claimLiveRecoveryDraft(owned, "wrong restored local", baseline.revision);
        QVERIFY(!repo->enableSecureSaves(owned, baseline.revision, disk, &error));
        repo->claimLiveRecoveryDraft(owned, "restored local", baseline.revision + 1);
        QVERIFY(!repo->enableSecureSaves(owned, baseline.revision, disk, &error));
        repo->claimLiveRecoveryDraft(owned, "restored local", baseline.revision);
        QVERIFY(repo->recovery().writePending(m_root.path(), owned, "changed after claim", &baseline.bytes,
                                              baseline.revision, &error));
        QVERIFY(!repo->enableSecureSaves(owned, baseline.revision, disk, &error));
        QVERIFY(repo->recovery().writePending(m_root.path(), owned, "restored local", &baseline.bytes,
                                              baseline.revision, &error));
        repo->claimLiveRecoveryDraft(owned, "restored local", baseline.revision);
        repo->claimLiveRecoveryDraft(owned, "different editor payload", baseline.revision);
        QVERIFY(!repo->enableSecureSaves(owned, baseline.revision, disk, &error));
        repo->claimLiveRecoveryDraft(owned, "restored local", baseline.revision);
        QVERIFY2(repo->enableSecureSaves(owned, baseline.revision, disk, &error), qPrintable(error));
        repo->resolveRecovery(owned);

        const QString unrelated = repo->create("", "unrelated-draft", "base");
        const auto otherBaseline = repo->read(unrelated);
        ConditionalSnapshot otherDisk;
        QVERIFY(repo->readConditionalSnapshot(unrelated, &otherDisk));
        QVERIFY(repo->recovery().writePending(m_root.path(), unrelated, "crashed local", &otherBaseline.bytes,
                                              otherBaseline.revision, &error));
        QVERIFY(!repo->enableSecureSaves(unrelated, otherBaseline.revision, otherDisk, &error));
        QVERIFY(!error.isEmpty());

        const QString externallyChanged = repo->create("", "external-draft", "base");
        const auto externalBaseline = repo->read(externallyChanged);
        ConditionalSnapshot externalDisk;
        QVERIFY(repo->readConditionalSnapshot(externallyChanged, &externalDisk));
        QVERIFY(repo->recovery().writePending(m_root.path(), externallyChanged, "local draft",
                                              &externalBaseline.bytes, externalBaseline.revision, &error));
        repo->watch(externallyChanged);
        repo->claimLiveRecoveryDraft(externallyChanged, "local draft", externalBaseline.revision);
        QVERIFY(repo->recovery().writeExternal(m_root.path(), externallyChanged, "new external version", &error));
        QVERIFY(!repo->enableSecureSaves(externallyChanged, externalBaseline.revision, externalDisk, &error));
        QVERIFY(!error.isEmpty());
    }

    void secureCopyPreservesExistingUnresolvedDestinationDraft() {
        const QString target = "copy.md";
        QString error;
        QVERIFY(repo->recovery().writePending(m_root.path(), target, "prior local draft", nullptr, 0, &error));
        const QString created = repo->createSecureCopy("", "copy", "new assisted copy", &error);
        if (!created.isEmpty()) QVERIFY(created != target); // safe collision handling may choose the next name
        else QVERIFY(!error.isEmpty());
        bool preserved = false;
        for (const auto &draft : repo->recovery().unresolved(m_root.path())) {
            if (draft.relPath == target) preserved = draft.local == QByteArray("prior local draft") && !draft.hadDisk;
        }
        QVERIFY(preserved);
    }
};
QTEST_MAIN(RepositoryTest)
#include "core_repository_test.moc"
