#pragma once

#include <QLocalServer>
#include <QObject>
#include <QString>

#include <functional>

namespace ws {

//! 单实例与本地 IPC 控制通道（基于 QLocalServer / Unix domain socket）。
class SingleInstance : public QObject {
    Q_OBJECT
public:
    using CommandHandler = std::function<QString(const QString& command)>;

    explicit SingleInstance(QObject* parent = nullptr);
    ~SingleInstance() override;

    static QString defaultServerName();

    //! 向正在运行的实例发送命令（例如 "PING" / "SHOW" / "STOP" / "STATUS"）。
    static bool sendCommand(const QString& serverName, const QString& command,
                            QString* reply = nullptr, int timeoutMs = 1500);

    //! 尝试占用 serverName；若已有存活实例应答 PING 则返回 false，若仅残留坏掉的 socket 则自动清理并接管。
    bool listen(const QString& serverName = QString());
    void close();

    void setCommandHandler(CommandHandler handler);
    bool isListening() const;
    QString serverName() const;

private:
    void acceptPending();

    QLocalServer m_server;
    QString m_serverName;
    CommandHandler m_handler;
};

} // namespace ws
