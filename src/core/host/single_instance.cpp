#include "single_instance.h"

#include <QLocalSocket>

namespace ws {

SingleInstance::SingleInstance(QObject* parent)
    : QObject(parent)
{
    connect(&m_server, &QLocalServer::newConnection, this, &SingleInstance::acceptPending);
}

SingleInstance::~SingleInstance()
{
    close();
}

QString SingleInstance::defaultServerName()
{
    QString user = qEnvironmentVariable("USER").trimmed();
    if (user.isEmpty()) {
        user = QStringLiteral("default");
    }
    QString sanitized;
    sanitized.reserve(user.size());
    for (const QChar ch : user) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            sanitized.append(ch);
        } else {
            sanitized.append(QLatin1Char('_'));
        }
    }
    return QStringLiteral("windowScaling-%1").arg(sanitized);
}

bool SingleInstance::sendCommand(const QString& serverName, const QString& command, QString* reply,
                                 int timeoutMs)
{
    if (serverName.trimmed().isEmpty()) {
        return false;
    }
    QLocalSocket socket;
    socket.connectToServer(serverName);
    if (!socket.waitForConnected(qMax(50, timeoutMs))) {
        return false;
    }
    const QByteArray payload = command.trimmed().toUtf8() + '\n';
    socket.write(payload);
    if (!socket.waitForBytesWritten(qMax(50, timeoutMs))) {
        return false;
    }
    if (!socket.waitForReadyRead(qMax(50, timeoutMs))) {
        return false;
    }
    QByteArray response = socket.readAll();
    while (socket.state() == QLocalSocket::ConnectedState && !response.contains('\n')
           && socket.waitForReadyRead(100)) {
        response.append(socket.readAll());
    }
    if (reply) {
        *reply = QString::fromUtf8(response).trimmed();
    }
    socket.disconnectFromServer();
    return true;
}

bool SingleInstance::listen(const QString& serverName)
{
    close();
    const QString target = serverName.trimmed().isEmpty() ? defaultServerName() : serverName.trimmed();
    QString pong;
    if (sendCommand(target, QStringLiteral("PING"), &pong, 250) && pong == QLatin1String("PONG")) {
        return false;
    }
    // 未响应 PING 说明是崩溃遗留的陈旧 socket，清理后再监听。
    QLocalServer::removeServer(target);
    if (!m_server.listen(target)) {
        return false;
    }
    m_serverName = target;
    return true;
}

void SingleInstance::close()
{
    if (m_server.isListening()) {
        m_server.close();
    }
    if (!m_serverName.isEmpty()) {
        QLocalServer::removeServer(m_serverName);
        m_serverName.clear();
    }
}

void SingleInstance::setCommandHandler(CommandHandler handler)
{
    m_handler = std::move(handler);
}

bool SingleInstance::isListening() const
{
    return m_server.isListening();
}

QString SingleInstance::serverName() const
{
    return m_serverName;
}

void SingleInstance::acceptPending()
{
    while (QLocalSocket* client = m_server.nextPendingConnection()) {
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        connect(client, &QLocalSocket::readyRead, this, [this, client] {
            if (!client->canReadLine() && client->bytesAvailable() == 0) {
                return;
            }
            const QByteArray raw = client->canReadLine() ? client->readLine() : client->readAll();
            const QString cmd = QString::fromUtf8(raw).trimmed();
            QString resp;
            if (cmd.compare(QLatin1String("PING"), Qt::CaseInsensitive) == 0) {
                resp = QStringLiteral("PONG");
            } else if (m_handler) {
                resp = m_handler(cmd);
            } else {
                resp = QStringLiteral("OK");
            }
            client->write(resp.toUtf8() + '\n');
            client->flush();
            client->disconnectFromServer();
        });
    }
}

} // namespace ws
