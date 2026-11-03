#include "read_discovery.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

namespace hn::app {
namespace {
bool replaceableDescriptor(const QString &path, const QString &endpoint) {
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st)!=0) return errno==ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_uid!=::getuid() || (st.st_mode & 0777)!=0600
        || st.st_size<0 || st.st_size>8192) return false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QByteArray bytes=file.read(8193);
    if(bytes.size()>8192) return false;
    const auto document=QJsonDocument::fromJson(bytes);
    if(!document.isObject()) return false;
    const auto obj=document.object();
    static const QRegularExpression cap(QStringLiteral("^[0-9a-f]{64}$"));
    const auto pid=obj.value("pid");
    return obj.size()==4 && obj.value("version").toDouble()==1 && pid.isDouble()
        && pid.toDouble()>0 && pid.toDouble()==double(pid.toInteger(-1))
        && obj.value("endpoint").toString()==endpoint
        && cap.match(obj.value("capability").toString()).hasMatch();
}
bool privateDirectory(const QString &path) {
    struct stat st{};
    return ::lstat(QFile::encodeName(path).constData(), &st)==0 && S_ISDIR(st.st_mode)
        && st.st_uid==::getuid() && (st.st_mode & 0777)==0700
        && QFileInfo(path).canonicalFilePath()==path;
}
}
QString defaultReadDescriptorPath() {
    const QString runtime=qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QString display=qEnvironmentVariable("WAYLAND_DISPLAY");
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z0-9_.-]{1,48}$"));
    if (!QDir::isAbsolutePath(runtime) || !privateDirectory(runtime) || !valid.match(display).hasMatch()
        || display==QLatin1String(".") || display==QLatin1String("..")) return {};
    const QString parent=runtime+QStringLiteral("/hyprnotes-read-%1-%2").arg(display).arg(::getuid());
    if (QFile::encodeName(parent+"/read.sock").size()>107) return {};
    return parent+QStringLiteral("/connection.json");
}
ReadDiscovery::~ReadDiscovery() { clear(); }
bool ReadDiscovery::prepare(const QString &path,const QString &endpoint,QString *error) {
    clear();
    const QString parent=QFileInfo(path).absolutePath();
    const auto fail=[&] { if(error) *error=QStringLiteral("The assistant runtime directory must be a private, owner-only directory."); return false; };
    if (!QDir::isAbsolutePath(path) || QFileInfo(endpoint).absolutePath()!=parent
        || QFile::encodeName(endpoint).size()>107) return fail();
    if (::mkdir(QFile::encodeName(parent).constData(),0700)!=0 && errno!=EEXIST) return fail();
    if (!privateDirectory(parent) || !replaceableDescriptor(path, endpoint)) return fail();
    m_path=path;
    return true;
}
bool ReadDiscovery::publish(const QString &endpoint,const QString &capability,QString *error) {
    if (m_path.isEmpty() || !privateDirectory(QFileInfo(m_path).absolutePath())
        || !replaceableDescriptor(m_path, endpoint)) {
        if (error) *error=QStringLiteral("The assistant connection path is occupied by an unknown file.");
        return false;
    }
    const QByteArray bytes=QJsonDocument(QJsonObject{{"version",1},{"pid",double(QCoreApplication::applicationPid())},
        {"endpoint",endpoint},{"capability",capability}}).toJson(QJsonDocument::Compact);
    QSaveFile file(m_path); file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)
        || file.write(bytes)!=bytes.size() || !file.commit()) {
        if(error) *error=QStringLiteral("Could not publish the private assistant connection.");
        return false;
    }
    struct stat st{};
    if (::lstat(QFile::encodeName(m_path).constData(),&st)!=0) return false;
    m_bytes=bytes; m_device=quint64(st.st_dev); m_inode=quint64(st.st_ino);
    return true;
}
void ReadDiscovery::clear() {
    if (!m_bytes.isEmpty()) {
        struct stat st{};
        const QByteArray path=QFile::encodeName(m_path);
        if (::lstat(path.constData(),&st)==0 && S_ISREG(st.st_mode) && st.st_uid==::getuid()
            && quint64(st.st_dev)==m_device && quint64(st.st_ino)==m_inode && st.st_size==m_bytes.size()) {
            QFile file(m_path);
            if(file.open(QIODevice::ReadOnly) && file.read(m_bytes.size()+1)==m_bytes) QFile::remove(m_path);
        }
    }
    m_path.clear(); m_bytes.clear(); m_device=0; m_inode=0;
}
}
