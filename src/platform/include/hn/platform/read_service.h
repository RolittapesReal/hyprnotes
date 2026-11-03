#pragma once

#include <QObject>
#include <QJsonObject>
#include <QString>
#include <functional>
#include <memory>
#include <optional>

namespace hn::platform {

struct ReadServiceLimits final {
  static constexpr qsizetype MaxRequestBytes = 65536;
  static constexpr qsizetype MaxResponseBytes = 8388608;
  static constexpr qsizetype MaxNoteBytes = 1048576;
  static constexpr int MaxConnections = 4;
  static constexpr int FrameDeadlineMs = 2000;
  static constexpr int ClientDeadlineMs = 5000;
  static constexpr int OperationDeadlineMs = 5000;
};

class ReadService final : public QObject {
  Q_OBJECT
public:
  using Handler = std::function<QJsonObject(const QJsonObject &request)>;
  using Reply = std::function<void(QJsonObject)>;
  using AsyncHandler = std::function<void(const QJsonObject &request, Reply reply)>;
  using AccessState = std::function<std::optional<quint64>()>;

  explicit ReadService(QObject *parent = nullptr);
  ~ReadService() override;

  bool listen(const QString &endpointPath, Handler handler,
              AccessState accessState, QString *error = nullptr);
  bool listenAsync(const QString &endpointPath, AsyncHandler handler,
                   AccessState accessState, QString *error = nullptr);
  void stop();
  bool isListening() const;
  QString endpointPath() const;
  QString capability() const;

private:
  struct State;
  std::unique_ptr<State> m_state;
};

} // namespace hn::platform
