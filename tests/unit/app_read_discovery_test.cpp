#include "read_discovery.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <sys/stat.h>
using namespace hn::app;
class DiscoveryTest : public QObject {
    Q_OBJECT
private slots:
    void publishesPrivateAndRemovesOwnedDescriptor() {
        QTemporaryDir dir;
        const QString parent=dir.filePath("private");
        const QString descriptor=parent+"/connection.json", endpoint=parent+"/read.sock";
        ReadDiscovery discovery;
        QString error;
        QVERIFY2(discovery.prepare(descriptor,endpoint,&error),qPrintable(error));
        QVERIFY(discovery.publish(endpoint,QString(64,'a'),&error));
        QFile file(descriptor); QVERIFY(file.open(QIODevice::ReadOnly));
        auto obj=QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(obj.value("version").toInt(),1);
        QCOMPARE(obj.value("endpoint").toString(),endpoint);
        struct stat st{}; QVERIFY(::stat(QFile::encodeName(descriptor).constData(),&st)==0);
        QCOMPARE(st.st_mode & 0777,0600u);
        discovery.clear(); QVERIFY(!QFile::exists(descriptor));
    }
    void refusesUnknownExistingFileAndSymlink() {
        QTemporaryDir dir;
        const QString descriptor=dir.filePath("connection.json"), endpoint=dir.filePath("read.sock");
        QFile file(descriptor); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("private unrelated file"); file.close();
        ReadDiscovery discovery; QString error;
        QVERIFY(!discovery.prepare(descriptor,endpoint,&error));
        QVERIFY(file.open(QIODevice::ReadOnly)); QCOMPARE(file.readAll(),QByteArray("private unrelated file")); file.close();
        QVERIFY(QFile::rename(descriptor,dir.filePath("original")));
        QVERIFY(QFile::link(dir.filePath("original"),descriptor));
        QVERIFY(!discovery.prepare(descriptor,endpoint,&error));
        QVERIFY(QFileInfo(descriptor).isSymLink());
    }
    void preservesReplacementAndRejectsUnsafeParent() {
        QTemporaryDir dir;
        const QString parent=dir.filePath("private");
        const QString descriptor=parent+"/connection.json", endpoint=parent+"/read.sock";
        ReadDiscovery discovery; QString error;
        QVERIFY(discovery.prepare(descriptor,endpoint,&error));
        QVERIFY(discovery.publish(endpoint,QString(64,'a'),&error));
        QVERIFY(QFile::remove(descriptor));
        QFile replacement(descriptor); QVERIFY(replacement.open(QIODevice::WriteOnly));
        replacement.write("replacement"); replacement.close();
        discovery.clear(); QVERIFY(QFile::exists(descriptor));
        QVERIFY(QFile::setPermissions(parent,QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner|QFileDevice::ReadOther));
        QVERIFY(!discovery.prepare(descriptor,endpoint,&error));
    }
};
QTEST_GUILESS_MAIN(DiscoveryTest)
#include "app_read_discovery_test.moc"
