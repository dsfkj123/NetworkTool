#ifndef WIDGET_H
#define WIDGET_H

#include <QAbstractSocket>
#include <QList>
#include <QWidget>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;

QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

class Widget : public QWidget
{
    Q_OBJECT

public:
    explicit Widget(QWidget *parent = nullptr);
    ~Widget() override;

private:
    // 工作模式，顺序与 modeComboBox 的索引一致
    enum class Mode {
        TcpClient,
        TcpServer,
        Udp
    };

    Mode currentMode() const;
    void populateLocalAddresses();                          // 枚举本机 IPv4 地址填入下拉框
    void updateModeUi();                                    // 按模式显隐/启用相关控件
    void updateConnectionUi();                              // 刷新状态文字、按钮与连接详情
    void startNetwork();                                    // 按模式执行连接 / 监听 / 绑定
    void stopNetwork();                                     // 按模式执行断开 / 停止 / 解绑
    void refreshClientList();                               // 刷新服务端已连接客户端列表
    QString socketPeer(QTcpSocket *socket) const;           // 格式化为 ip:port
    QByteArray encodeSendData(bool *ok) const;              // 文本或 HEX 编码待发送数据
    QString formatData(const QByteArray &data, bool hex) const;  // 日志显示用格式化
    void appendLog(const QString &type, const QString &message); // 带时间戳写入接收区
    void addReceivedBytes(qint64 count);                    // 累计接收字节
    void addSentBytes(qint64 count);                        // 累计发送字节
    void updateStatistics();                                // 刷新字节统计文字

private slots:
    void on_modeComboBox_currentIndexChanged(int index);
    void on_openButton_clicked();
    void on_sendButton_clicked();
    void on_clearReceiveButton_clicked();
    void on_clearSendButton_clicked();
    void on_resetStatsButton_clicked();

    void handleNewConnection();
    void handleServerClientReadyRead();
    void handleServerClientDisconnected();
    void handleTcpClientConnected();
    void handleTcpClientDisconnected();
    void handleTcpClientReadyRead();
    void handleTcpClientError(QAbstractSocket::SocketError error);
    void handleUdpReadyRead();
    void handleUdpError(QAbstractSocket::SocketError error);

private:
    Ui::Widget *ui;
    QTcpServer *tcpServer;              // TCP 服务端（监听 + 接入的客户端）
    QTcpSocket *tcpClient;              // TCP 客户端连接
    QUdpSocket *udpSocket;              // UDP 收发套接字
    QList<QTcpSocket *> serverClients;  // 服务端当前接入的客户端集合
    bool running = false;               // 是否处于连接 / 监听 / 绑定状态
    quint64 receivedBytes = 0;          // 接收字节数
    quint64 sentBytes = 0;              // 发送字节数
};
#endif // WIDGET_H
