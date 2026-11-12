#include "app_test_util.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFileInfo>
#include <sys/stat.h>

using namespace apptest;
using namespace hn::app;

namespace {
QByteArray sha256(const QByteArray &value) {
    return QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex();
}

quint64 inode(const QString &path) {
    struct stat st{};
    const QByteArray encoded = QFile::encodeName(path);
    return ::stat(encoded.constData(), &st) == 0 ? quint64(st.st_ino) : 0;
}

void writePrivate(const QString &path, const QJsonObject &value) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile::setPermissions(QFileInfo(path).absolutePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Compact);
    QCOMPARE(file.write(bytes), qint64(bytes.size()));
    file.close();
    QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
}

void seed05Profile(const Lib &lib, bool enabled) {
    struct stat st{};
    const QByteArray configured = QFile::encodeName(QDir::cleanPath(QFileInfo(lib.notes).absoluteFilePath()));
    const QByteArray canonical = QFile::encodeName(QFileInfo(lib.notes).canonicalFilePath());
    QVERIFY(::stat(canonical.constData(), &st) == 0);
    const QString rootKey = QString::fromLocal8Bit(canonical) + QLatin1Char('#')
        + QString::number(quint64(st.st_dev)) + QLatin1Char(':') + QString::number(quint64(st.st_ino));
    const QString configuredPath = QString::fromLocal8Bit(configured);
    const QString libraryId = QString::fromLatin1(sha256((configuredPath + rootKey).toUtf8()));
    const QString configPath = lib.cfg;

    // 0.5's persisted config.json and assistant grants (store version 1).
    writePrivate(configPath, {{"version", 1}, {"theme", "default"}, {"colorScheme", "dark"},
                              {"notesFolder", configuredPath}, {"trayEnabled", false}, {"fontSize", 17},
                              {"reduceMotion", true}, {"keybindings", QJsonObject{}},
                              {"toolbar", QJsonArray{"bold", "italic"}},
                              {"windows", QJsonObject{{"stickySize", QJsonArray{420, 360}},
                                                       {"stickyMin", QJsonArray{240, 180}},
                                                       {"organizerSize", QJsonArray{900, 700}},
                                                       {"organizerFloating", true}}}});
    writePrivate(lib.state + "/notes-state.json",
                 {{"version", 1}, {"notes", QJsonObject{{"nested/legacy.md",
                     QJsonObject{{"color", 4}, {"cursor", 13}, {"scroll", 7}}}}}});
    writePrivate(lib.state + "/mcp-read-grant.json",
                 {{"version", 1}, {"enabled", enabled}, {"configuredPath", configuredPath}, {"rootKey", rootKey}});
    writePrivate(lib.state + "/mcp-write-grant.json",
                 {{"version", 1}, {"enabled", enabled}, {"libraryId", libraryId}});
}
}

class AppUpgradeTest final : public QObject {
    Q_OBJECT
private slots:
    void version05ProfileLoadsWithoutChangingNotesAndRevokesBothGrants() {
        Lib lib;
        const QByteArray bytes("# Preserved exactly\r\n\r\nbytes: \xE2\x9C\x93\r\n");
        lib.write("nested/legacy.md", bytes);
        seed05Profile(lib, true);
        const auto originalInode = inode(lib.notes + "/nested/legacy.md");
        QVERIFY(originalInode != 0);
        auto options = lib.opts();
        options.notesDir.clear();

        {
            AppController controller(options);
            const auto settings = controller.settings();
            QCOMPARE(settings.fontSize, 17);
            QCOMPARE(settings.colorScheme, QStringLiteral("dark"));
            QCOMPARE(settings.notesFolder, QDir::cleanPath(QFileInfo(lib.notes).absoluteFilePath()));
            QCOMPARE(settings.stickySize, QSize(420, 360));
            QCOMPARE(settings.organizerFloating, true);
            QVERIFY(settings.reduceMotion);
            QCOMPARE(settings.toolbar, QStringList({QStringLiteral("bold"), QStringLiteral("italic")}));
            QCOMPARE(controller.noteColor(QStringLiteral("nested/legacy.md")), 4);
            const auto view = controller.noteState().get(QStringLiteral("nested/legacy.md"));
            QCOMPARE(view.cursor, 13);
            QCOMPARE(view.scroll, 7);
            QVERIFY(controller.readAccessStatus().accessEnabled);
            QVERIFY(controller.writeAccessStatus().accessEnabled);

            const auto read = controller.readNoteForAssistant(QStringLiteral("nested/legacy.md"));
            QVERIFY(read.ok);
            QCOMPARE(read.snapshot.bytes, bytes);
            QCOMPARE(lib.read("nested/legacy.md"), bytes);
            QCOMPARE(inode(lib.notes + "/nested/legacy.md"), originalInode);

            auto permit = controller.writeFacade().commitPermit();
            QVERIFY(permit && permit->load());
            QCOMPARE(controller.setReadAccessEnabled(false), ReadError::None);
            QVERIFY(!permit->load());
            QVERIFY(!controller.readAccessStatus().accessEnabled);
            QVERIFY(!controller.writeAccessStatus().accessEnabled);
            QVERIFY(!controller.readNoteForAssistant(QStringLiteral("nested/legacy.md")).ok);
            QCOMPARE(lib.read("nested/legacy.md"), bytes);
            QCOMPARE(inode(lib.notes + "/nested/legacy.md"), originalInode);
        }

        AppController restarted(options);
        QVERIFY(!restarted.readAccessStatus().accessEnabled);
        QVERIFY(!restarted.writeAccessStatus().accessEnabled);
        QVERIFY(!restarted.readNoteForAssistant(QStringLiteral("nested/legacy.md")).ok);
        QVERIFY(!restarted.writeFacade().commitPermit());
        QCOMPARE(restarted.settings().fontSize, 17);
        QCOMPARE(restarted.noteColor(QStringLiteral("nested/legacy.md")), 4);
        QCOMPARE(restarted.noteState().get(QStringLiteral("nested/legacy.md")).cursor, 13);
        QCOMPARE(restarted.noteState().get(QStringLiteral("nested/legacy.md")).scroll, 7);
        QCOMPARE(lib.read("nested/legacy.md"), bytes);
        QCOMPARE(inode(lib.notes + "/nested/legacy.md"), originalInode);
    }

    void disabled05ProfileStaysDisabledAndKeepsPreferences() {
        Lib lib;
        lib.write("note.md", "leave me\n");
        seed05Profile(lib, false);
        auto options = lib.opts();
        options.notesDir.clear();
        AppController controller(options);

        QCOMPARE(controller.settings().fontSize, 17);
        QCOMPARE(controller.settings().colorScheme, QStringLiteral("dark"));
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(!controller.writeAccessStatus().accessEnabled);
        QVERIFY(!controller.readNoteForAssistant(QStringLiteral("note.md")).ok);
        QVERIFY(!controller.writeFacade().commitPermit());
        QCOMPARE(lib.read("note.md"), QByteArray("leave me\n"));
    }
};

QTEST_MAIN(AppUpgradeTest)
#include "app_upgrade_test.moc"
