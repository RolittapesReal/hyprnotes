#pragma once
#include <QByteArray>
#include <QString>

namespace hn::app {
QString defaultReadDescriptorPath();
// Owns only this process's descriptor. The transport owns the adjacent socket/lock.
class ReadDiscovery final {
public:
    ~ReadDiscovery();
    bool prepare(const QString &path, const QString &endpoint, QString *error);
    bool publish(const QString &endpoint, const QString &capability, QString *error);
    void clear();
private:
    QString m_path;
    QByteArray m_bytes;
    quint64 m_device = 0, m_inode = 0;
};
}
