#include "widget.h"
#include "ui_widget.h"

#include <QHostAddress>
#include <QMessageBox>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTime>
#include <QUdpSocket>

#include <utility>

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
    , tcpServer(new QTcpServer(this))
    , tcpClient(new QTcpSocket(this))
    , udpSocket(new QUdpSocket(this))
{
    ui->setupUi(this);
    populateLocalAddresses();
    refreshClientList();

    // TCP 服务端：监听新连接与监听错误
    connect(tcpServer, &QTcpServer::newConnection,
            this, &Widget::handleNewConnection);
    connect(tcpServer, &QTcpServer::acceptError,
            this, [this](QAbstractSocket::SocketError) {
                appendLog(QStringLiteral("错误"),
                          QStringLiteral("监听错误：%1").arg(tcpServer->errorString()));
            });

    // TCP 客户端：连接、断开、收数据、出错
    connect(tcpClient, &QTcpSocket::connected,
            this, &Widget::handleTcpClientConnected);
    connect(tcpClient, &QTcpSocket::disconnected,
            this, &Widget::handleTcpClientDisconnected);
    connect(tcpClient, &QTcpSocket::readyRead,
            this, &Widget::handleTcpClientReadyRead);
    connect(tcpClient, &QTcpSocket::errorOccurred,
            this, &Widget::handleTcpClientError);

    // UDP：收数据报与套接字错误
    connect(udpSocket, &QUdpSocket::readyRead,
            this, &Widget::handleUdpReadyRead);
    connect(udpSocket, &QUdpSocket::errorOccurred,
            this, &Widget::handleUdpError);
    // HEX 发送时字节流无需换行，直接禁用该选项
    connect(ui->sendHexCheckBox, &QCheckBox::toggled,
            ui->appendNewlineCheckBox, &QWidget::setDisabled);

    updateModeUi();
    updateStatistics();
}

Widget::~Widget()
{
    delete ui;
}

Widget::Mode Widget::currentMode() const
{
    return static_cast<Mode>(ui->modeComboBox->currentIndex());
}

void Widget::populateLocalAddresses()
{
    // 0.0.0.0 表示监听全部网卡；再追加本机各 IPv4 地址
    ui->localAddressComboBox->addItem(QStringLiteral("0.0.0.0"));
    ui->localAddressComboBox->addItem(QStringLiteral("127.0.0.1"));

    const auto addresses = QNetworkInterface::allAddresses();
    for (const QHostAddress &address : addresses) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol
            && address != QHostAddress::LocalHost) {
            const QString text = address.toString();
            if (ui->localAddressComboBox->findText(text) < 0)
                ui->localAddressComboBox->addItem(text);
        }
    }
}

void Widget::updateModeUi()
{
    // 客户端只用目标地址；服务端只用本地地址；UDP 两者都用
    const Mode mode = currentMode();
    const bool isClient = mode == Mode::TcpClient;
    const bool isServer = mode == Mode::TcpServer;
    const bool isUdp = mode == Mode::Udp;

    ui->clientGroupBox->setVisible(isServer);
    ui->localAddressLabel->setEnabled(!isClient);
    ui->localAddressComboBox->setEnabled(!isClient && !running);
    ui->localPortLabel->setEnabled(!isClient);
    ui->localPortSpinBox->setEnabled(!isClient && !running);
    ui->remoteAddressLabel->setEnabled(!isServer);
    ui->remoteAddressEdit->setEnabled(!isServer && !running);
    ui->remotePortLabel->setEnabled(!isServer);
    ui->remotePortSpinBox->setEnabled(!isServer && !running);
    ui->appendNewlineCheckBox->setEnabled(!ui->sendHexCheckBox->isChecked());
    ui->remoteAddressEdit->setPlaceholderText(
        isUdp ? QStringLiteral("目标 IP 地址") : QStringLiteral("IP 地址或域名"));

    if (!running) {
        ui->connectionDetailsLabel->setText(
            isClient ? QStringLiteral("连接到指定的 TCP 服务端")
                     : isServer ? QStringLiteral("在本地地址和端口监听 TCP 客户端")
                                : QStringLiteral("绑定本地地址和端口后收发 UDP 数据报"));
    }

    updateConnectionUi();
}

void Widget::updateConnectionUi()
{
    // 依据当前模式的套接字状态，统一刷新状态灯、按钮文字与可编辑性
    const Mode mode = currentMode();
    bool canSend = false;
    QString statusText;
    QString statusColor = QStringLiteral("#64748b");
    QString openText;

    if (mode == Mode::TcpClient) {
        const auto state = tcpClient->state();
        canSend = running && state == QAbstractSocket::ConnectedState;
        if (running && state == QAbstractSocket::ConnectingState) {
            statusText = QStringLiteral("● 正在连接");
            statusColor = QStringLiteral("#d97706");
        } else if (running && canSend) {
            statusText = QStringLiteral("● 已连接");
            statusColor = QStringLiteral("#16a34a");
        } else {
            statusText = QStringLiteral("● 未连接");
        }
        openText = running ? QStringLiteral("取消 / 断开") : QStringLiteral("连接");
    } else if (mode == Mode::TcpServer) {
        canSend = running && !serverClients.isEmpty();
        statusText = running ? QStringLiteral("● 正在监听") : QStringLiteral("● 未监听");
        if (running)
            statusColor = QStringLiteral("#16a34a");
        openText = running ? QStringLiteral("停止监听") : QStringLiteral("启动监听");
    } else {
        canSend = running;
        statusText = running ? QStringLiteral("● 已绑定") : QStringLiteral("● 未绑定");
        if (running)
            statusColor = QStringLiteral("#16a34a");
        openText = running ? QStringLiteral("解绑") : QStringLiteral("绑定");
    }

    ui->statusLabel->setText(statusText);
    ui->statusLabel->setStyleSheet(
        QStringLiteral("color: %1; font-weight: 600;").arg(statusColor));
    ui->openButton->setText(openText);
    ui->sendButton->setEnabled(canSend);
    ui->modeComboBox->setEnabled(!running);
    ui->clientComboBox->setEnabled(mode == Mode::TcpServer && running
                                   && !serverClients.isEmpty());

    ui->localAddressComboBox->setEnabled(mode != Mode::TcpClient && !running);
    ui->localPortSpinBox->setEnabled(mode != Mode::TcpClient && !running);
    ui->remoteAddressEdit->setEnabled(mode != Mode::TcpServer && !running);
    ui->remotePortSpinBox->setEnabled(mode != Mode::TcpServer && !running);

    if (running) {
        if (mode == Mode::TcpClient) {
            ui->connectionDetailsLabel->setText(
                QStringLiteral("%1:%2 ← %3:%4")
                    .arg(tcpClient->localAddress().toString())
                    .arg(tcpClient->localPort())
                    .arg(tcpClient->peerAddress().toString())
                    .arg(tcpClient->peerPort()));
        } else if (mode == Mode::TcpServer) {
            ui->connectionDetailsLabel->setText(
                QStringLiteral("监听 %1:%2").arg(tcpServer->serverAddress().toString())
                    .arg(tcpServer->serverPort()));
        } else {
            ui->connectionDetailsLabel->setText(
                QStringLiteral("绑定 %1:%2 → %3:%4")
                    .arg(udpSocket->localAddress().toString())
                    .arg(udpSocket->localPort())
                    .arg(ui->remoteAddressEdit->text().trimmed())
                    .arg(ui->remotePortSpinBox->value()));
        }
    }
}

void Widget::startNetwork()
{
    // 按模式建立网络端点：客户端连接、服务端监听、UDP 绑定
    const Mode mode = currentMode();

    if (mode == Mode::TcpClient) {
        const QString host = ui->remoteAddressEdit->text().trimmed();
        if (host.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("参数错误"),
                                 QStringLiteral("请输入 TCP 服务端地址。"));
            return;
        }

        running = true;
        tcpClient->connectToHost(host, ui->remotePortSpinBox->value());
        appendLog(QStringLiteral("系统"),
                  QStringLiteral("正在连接 %1:%2……")
                      .arg(host)
                      .arg(ui->remotePortSpinBox->value()));
    } else if (mode == Mode::TcpServer) {
        QHostAddress address;
        if (!address.setAddress(ui->localAddressComboBox->currentText())) {
            QMessageBox::warning(this, QStringLiteral("参数错误"),
                                 QStringLiteral("本地地址无效。"));
            return;
        }

        const quint16 port = ui->localPortSpinBox->value();
        if (!tcpServer->listen(address, port)) {
            QMessageBox::warning(this, QStringLiteral("监听失败"),
                                 tcpServer->errorString());
            return;
        }

        running = true;
        appendLog(QStringLiteral("系统"),
                  QStringLiteral("开始监听 %1:%2")
                      .arg(tcpServer->serverAddress().toString())
                      .arg(tcpServer->serverPort()));
    } else {
        QHostAddress address;
        if (!address.setAddress(ui->localAddressComboBox->currentText())) {
            QMessageBox::warning(this, QStringLiteral("参数错误"),
                                 QStringLiteral("本地地址无效。"));
            return;
        }

        const quint16 port = ui->localPortSpinBox->value();
        if (!udpSocket->bind(address, port)) {
            QMessageBox::warning(this, QStringLiteral("绑定失败"),
                                 udpSocket->errorString());
            return;
        }

        running = true;
        appendLog(QStringLiteral("系统"),
                  QStringLiteral("UDP 已绑定 %1:%2")
                      .arg(udpSocket->localAddress().toString())
                      .arg(udpSocket->localPort()));
    }

    updateModeUi();
}

void Widget::stopNetwork()
{
    // 主动停止时不希望触发 disconnected/error 回调，先屏蔽信号再关闭
    const Mode mode = currentMode();

    if (mode == Mode::TcpClient) {
        tcpClient->blockSignals(true);
        tcpClient->abort();
        tcpClient->blockSignals(false);
        appendLog(QStringLiteral("系统"), QStringLiteral("TCP 连接已关闭"));
    } else if (mode == Mode::TcpServer) {
        for (QTcpSocket *client : std::as_const(serverClients)) {
            client->disconnect(this);
            client->close();
            client->deleteLater();
        }
        serverClients.clear();
        tcpServer->close();
        refreshClientList();
        appendLog(QStringLiteral("系统"), QStringLiteral("TCP 监听已停止"));
    } else {
        udpSocket->close();
        appendLog(QStringLiteral("系统"), QStringLiteral("UDP 已解绑"));
    }

    running = false;
    updateModeUi();
}

void Widget::refreshClientList()
{
    const QString previousKey = ui->clientComboBox->currentData().toString();
    ui->clientComboBox->blockSignals(true);
    ui->clientComboBox->clear();
    ui->clientComboBox->addItem(QStringLiteral("全部客户端"), QString());

    int previousIndex = 0;
    for (QTcpSocket *client : std::as_const(serverClients)) {
        const QString key = client->property("peerKey").toString();
        ui->clientComboBox->addItem(socketPeer(client), key);
        if (key == previousKey)
            previousIndex = ui->clientComboBox->count() - 1;
    }

    ui->clientComboBox->setCurrentIndex(previousIndex);
    ui->clientComboBox->blockSignals(false);
    ui->clientCountLabel->setText(QStringLiteral("已连接：%1").arg(serverClients.size()));
    updateConnectionUi();
}

QString Widget::socketPeer(QTcpSocket *socket) const
{
    return QStringLiteral("%1:%2").arg(socket->peerAddress().toString())
        .arg(socket->peerPort());
}

QByteArray Widget::encodeSendData(bool *ok) const
{
    // 文本按 UTF-8 编码；HEX 模式允许空格、逗号、分号、短横线作分隔符
    *ok = true;
    const QString text = ui->sendTextEdit->toPlainText();

    if (!ui->sendHexCheckBox->isChecked()) {
        QByteArray data = text.toUtf8();
        if (ui->appendNewlineCheckBox->isChecked())
            data.append('\n');
        return data;
    }

    QString compact = text;
    compact.remove(QRegularExpression(QStringLiteral("[\\s,;\\-]")));
    if (compact.size() % 2 != 0
        || compact.contains(QRegularExpression(QStringLiteral("[^0-9a-fA-F]")))) {
        *ok = false;
        return {};
    }

    return QByteArray::fromHex(compact.toLatin1());
}

QString Widget::formatData(const QByteArray &data, bool hex) const
{
    // HEX 显示时以空格分隔字节，便于核对报文
    if (hex)
        return QString::fromLatin1(data.toHex(' ').toUpper());
    return QString::fromUtf8(data);
}

void Widget::appendLog(const QString &type, const QString &message)
{
    ui->receiveTextEdit->appendPlainText(
        QStringLiteral("[%1] [%2] %3")
            .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")), type,
                 message));
}

void Widget::addReceivedBytes(qint64 count)
{
    if (count > 0)
        receivedBytes += static_cast<quint64>(count);
    updateStatistics();
}

void Widget::addSentBytes(qint64 count)
{
    if (count > 0)
        sentBytes += static_cast<quint64>(count);
    updateStatistics();
}

void Widget::updateStatistics()
{
    ui->statisticsLabel->setText(
        QStringLiteral("接收：%1 B　发送：%2 B").arg(receivedBytes).arg(sentBytes));
}

void Widget::on_modeComboBox_currentIndexChanged(int index)
{
    Q_UNUSED(index);
    updateModeUi();
}

void Widget::on_openButton_clicked()
{
    if (running)
        stopNetwork();
    else
        startNetwork();
}

void Widget::on_sendButton_clicked()
{
    // 校验并编码输入内容后，按模式发往对应目标
    bool ok = false;
    const QByteArray data = encodeSendData(&ok);
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("HEX 格式错误"),
                             QStringLiteral("请输入完整的十六进制字节，例如：48 65 6C 6C 6F。"));
        return;
    }
    if (data.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("无发送数据"),
                                 QStringLiteral("请输入要发送的内容。"));
        return;
    }

    qint64 written = 0;
    QString destination;

    if (currentMode() == Mode::TcpClient) {
        if (tcpClient->state() != QAbstractSocket::ConnectedState)
            return;
        written = tcpClient->write(data);
        destination = socketPeer(tcpClient);
    } else if (currentMode() == Mode::TcpServer) {
        if (serverClients.isEmpty())
            return;

        const QString selectedKey = ui->clientComboBox->currentData().toString();
        for (QTcpSocket *client : std::as_const(serverClients)) {
            if (selectedKey.isEmpty()
                || client->property("peerKey").toString() == selectedKey) {
                const qint64 result = client->write(data);
                if (result > 0)
                    written += result;
            }
        }
        destination = selectedKey.isEmpty()
                          ? QStringLiteral("全部客户端")
                          : ui->clientComboBox->currentText();
    } else {
        QHostAddress targetAddress;
        if (!targetAddress.setAddress(ui->remoteAddressEdit->text().trimmed())) {
            QMessageBox::warning(this, QStringLiteral("参数错误"),
                                 QStringLiteral("UDP 目标地址必须是有效的 IP 地址。"));
            return;
        }

        const quint16 targetPort = ui->remotePortSpinBox->value();
        written = udpSocket->writeDatagram(data, targetAddress, targetPort);
        destination = QStringLiteral("%1:%2").arg(targetAddress.toString()).arg(targetPort);
    }

    if (written < 0) {
        appendLog(QStringLiteral("错误"), QStringLiteral("数据发送失败。"));
        return;
    }

    addSentBytes(written);
    appendLog(QStringLiteral("发送"),
              QStringLiteral("%1 | %2")
                  .arg(destination, formatData(data, ui->receiveHexCheckBox->isChecked())));
}

void Widget::on_clearReceiveButton_clicked()
{
    ui->receiveTextEdit->clear();
}

void Widget::on_clearSendButton_clicked()
{
    ui->sendTextEdit->clear();
}

void Widget::on_resetStatsButton_clicked()
{
    receivedBytes = 0;
    sentBytes = 0;
    updateStatistics();
}

void Widget::handleNewConnection()
{
    // 逐个接入排队中的客户端，并各自绑定收数据/断开/出错处理
    while (tcpServer->hasPendingConnections()) {
        QTcpSocket *client = tcpServer->nextPendingConnection();
        const QString peer = socketPeer(client);
        client->setProperty("peerKey", peer);
        serverClients.append(client);

        connect(client, &QTcpSocket::readyRead,
                this, &Widget::handleServerClientReadyRead);
        connect(client, &QTcpSocket::disconnected,
                this, &Widget::handleServerClientDisconnected);
        connect(client, &QTcpSocket::errorOccurred,
                this, [this, client, peer](QAbstractSocket::SocketError) {
                    appendLog(QStringLiteral("客户端错误"),
                              QStringLiteral("%1 | %2").arg(peer, client->errorString()));
                });

        appendLog(QStringLiteral("系统"), QStringLiteral("客户端接入：%1").arg(peer));
    }

    refreshClientList();
}

void Widget::handleServerClientReadyRead()
{
    auto *client = qobject_cast<QTcpSocket *>(sender());
    if (!client)
        return;

    const QByteArray data = client->readAll();
    if (data.isEmpty())
        return;

    addReceivedBytes(data.size());
    appendLog(QStringLiteral("接收"),
              QStringLiteral("%1 | %2")
                  .arg(socketPeer(client),
                       formatData(data, ui->receiveHexCheckBox->isChecked())));
}

void Widget::handleServerClientDisconnected()
{
    auto *client = qobject_cast<QTcpSocket *>(sender());
    if (!client)
        return;

    const QString peer = client->property("peerKey").toString();
    serverClients.removeAll(client);
    client->deleteLater();
    refreshClientList();
    appendLog(QStringLiteral("系统"), QStringLiteral("客户端离开：%1").arg(peer));
}

void Widget::handleTcpClientConnected()
{
    appendLog(QStringLiteral("系统"),
              QStringLiteral("已连接到 %1").arg(socketPeer(tcpClient)));
    updateConnectionUi();
}

void Widget::handleTcpClientDisconnected()
{
    running = false;
    appendLog(QStringLiteral("系统"), QStringLiteral("与服务器的连接已断开"));
    updateModeUi();
}

void Widget::handleTcpClientReadyRead()
{
    const QByteArray data = tcpClient->readAll();
    if (data.isEmpty())
        return;

    addReceivedBytes(data.size());
    appendLog(QStringLiteral("接收"),
              QStringLiteral("%1 | %2")
                  .arg(socketPeer(tcpClient),
                       formatData(data, ui->receiveHexCheckBox->isChecked())));
}

void Widget::handleTcpClientError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error);
    appendLog(QStringLiteral("错误"), tcpClient->errorString());

    if (tcpClient->state() == QAbstractSocket::UnconnectedState) {
        running = false;
        updateModeUi();
    }
}

void Widget::handleUdpReadyRead()
{
    // 一次可能收到多个数据报，逐个读取并记录来源地址
    while (udpSocket->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = udpSocket->receiveDatagram();
        const QByteArray data = datagram.data();
        addReceivedBytes(data.size());
        appendLog(QStringLiteral("接收"),
                  QStringLiteral("%1:%2 | %3")
                      .arg(datagram.senderAddress().toString())
                      .arg(datagram.senderPort())
                      .arg(formatData(data, ui->receiveHexCheckBox->isChecked())));
    }
}

void Widget::handleUdpError(QAbstractSocket::SocketError error)
{
    Q_UNUSED(error);
    appendLog(QStringLiteral("错误"), udpSocket->errorString());
}
