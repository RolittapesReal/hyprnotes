#include "read_discovery.h"
// Test-only process for the two-tool MCP experiment. Never installed or started by the app.
#include "controller.h"
#include "settings_dialog.h"
#include <QCheckBox>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSocketNotifier>
#include <QTimer>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>

namespace {
bool writeReply(const QJsonObject &object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    return std::fwrite(line.constData(), 1, size_t(line.size()), stdout) == size_t(line.size())
        && std::fflush(stdout) == 0;
}
bool privateDirectory(const QString &path) {
    struct stat value{};
    const QByteArray encoded = QFile::encodeName(path);
    return ::lstat(encoded.constData(), &value) == 0 && S_ISDIR(value.st_mode)
        && value.st_uid == ::getuid() && (value.st_mode & 0077) == 0;
}
}

int main(int argc, char **argv) {
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen")) return 2;
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    const QStringList args = app.arguments();
    if (args.size() != 3 || args.at(1) != QLatin1String("--profile")) return 2;
    const QString root = QDir::cleanPath(args.at(2));
    if (!QDir::isAbsolutePath(root) || QFileInfo(root).canonicalFilePath() != root
        || !privateDirectory(root)) return 2;
    QFile marker(root + "/.hyprnotes-read-probe");
    if (!marker.open(QIODevice::ReadOnly) || marker.read(128) != "private-read-probe-v1\n") return 2;
    const auto fixtureMatches = [&](const QString &name, const QByteArray &expected) {
        QFile file(root + "/notes/" + name);
        return file.open(QIODevice::ReadOnly) && file.read(1024) == expected;
    };
    if (!fixtureMatches("closed.md", "# Closed bridge note\n\nSaved marker: disk-only.\n")
        || !fixtureMatches("draft.md", "# Draft on disk\n\nOriginal disk body.\n")) return 2;
    for (const QString &name : {QStringLiteral("runtime"), QStringLiteral("state"),
                               QStringLiteral("cache"), QStringLiteral("cfg"),
                               QStringLiteral("plugins")}) {
        const QString path = root + '/' + name;
        if (!QDir().mkpath(path)
            || !QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)
            || !privateDirectory(path)) return 2;
    }
    hn::app::ControllerOptions options;
    options.notesDir = root + "/notes";
    options.stateDir = root + "/state";
    options.cacheDir = root + "/cache";
    options.configPath = root + "/cfg/config.json";
    options.modsDir = root + "/mods";
    options.modsEnabledPath = root + "/cfg/mods-enabled.json";
    options.pluginsDir = root + "/plugins";
    options.readServiceDescriptor = hn::app::defaultReadDescriptorPath();
    if (options.readServiceDescriptor.isEmpty()) options.readServiceDescriptor = root + "/runtime/connection.json";
    options.readServiceEndpoint = QFileInfo(options.readServiceDescriptor).absolutePath() + "/read.sock";
    options.useTray = false;
    options.useHyprland = false;
    options.background = true;
    options.pluginHooks.consent = [](const hn::app::ConsentRequest &) { return false; };
    options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return hn::app::RecoveryChoice::Later; };
    hn::app::AppController controller(options);
    auto *session = controller.openSticky("draft.md", false);
    if (!session) return 3;
    session->setTiming({60000, 60000});
    if (!session->editor()->setMode(hn::editor::Mode::Source)) return 3;
    session->editor()->sourceEdit()->setPlainText("# Open draft\n\nUnsaved marker: buffer-only.\n");
    if (controller.setReadAccessEnabled(true) != hn::app::ReadError::None) return 3;
    if (!writeReply({{"event", "ready"}, {"endpoint", controller.readServiceEndpoint()},
                     {"capability", controller.readServiceCapability()}})) return 3;

    const int flags = ::fcntl(STDIN_FILENO, F_GETFL);
    if (flags < 0 || ::fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) < 0) return 3;
    QByteArray incoming;
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&input, &QSocketNotifier::activated, &app, [&] {
        char buffer[1024];
        for (;;) {
            const ssize_t count = ::read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count == 0) { app.exit(0); return; }
            if (count < 0) {
                if (errno == EINTR) continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK) app.exit(4);
                break;
            }
            incoming.append(buffer, qsizetype(count));
            if (incoming.size() > 4096) { app.exit(4); return; }
        }
        for (;;) {
            const qsizetype newline = incoming.indexOf('\n');
            if (newline < 0) break;
            QJsonParseError parse{};
            const auto document = QJsonDocument::fromJson(incoming.left(newline), &parse);
            incoming.remove(0, newline + 1);
            if (parse.error != QJsonParseError::NoError || !document.isObject()) { app.exit(4); return; }
            const auto command = document.object();
            if (!command.value("id").isDouble() || !command.value("command").isString()) { app.exit(4); return; }
            const QString name = command.value("command").toString();
            QJsonObject reply{{"id", command.value("id")}, {"ok", false}};
            if (name == QLatin1String("enable") || name == QLatin1String("revoke")) {
                const bool enabled = name == QLatin1String("enable");
                reply["ok"] = controller.setReadAccessEnabled(enabled) == hn::app::ReadError::None;
                if (enabled) {
                    reply["endpoint"] = controller.readServiceEndpoint();
                    reply["capability"] = controller.readServiceCapability();
                }
            } else if (name == QLatin1String("enable_writes") || name == QLatin1String("revoke_writes")) {
                const bool enabled = name == QLatin1String("enable_writes");
                reply["ok"] = controller.setWriteAccessEnabled(enabled) == hn::app::ReadError::None;
                const auto status = controller.writeAccessStatus();
                reply["writeEnabled"] = status.accessEnabled;
                if (status.accessEnabled) reply["writeEpoch"] = status.epoch;
            } else if (name == QLatin1String("undo_draft")) {
                reply["ok"] = session->editor()->undo();
            } else if (name == QLatin1String("revoke_ui")) {
                hn::app::SettingsDialog settings(&controller);
                settings.showTab(hn::app::SettingsDialog::kAssistantsTab);
                if (settings.assistantsReadBox()->isChecked()) settings.assistantsReadBox()->click();
                settings.applyButton()->click();
                reply["ok"] = !controller.readAccessStatus().accessEnabled;
                reply["descriptorPresent"] = QFile::exists(options.readServiceDescriptor);
            } else if (name == QLatin1String("quit")) {
                reply["ok"] = true;
                writeReply(reply);
                // Bypass QApplication's save-aware window-close negotiation: this
                // test process must leave the original disk fixtures unchanged.
                app.exit(0);
                return;
            }
            if (!writeReply(reply)) { app.exit(4); return; }
        }
    });
    QTimer::singleShot(30000, &app, [&app] { app.exit(4); });
    return app.exec();
}
