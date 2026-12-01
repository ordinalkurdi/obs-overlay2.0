// Minimal RFC 6455 WebSocket client (ws:// only) on top of QTcpSocket. Written so the extension needs nothing beyond
// Qt6Network (Qt6WebSockets is not shipped with OBS). Text frames, ping/pong, close and fragmentation are handled.
#pragma once
#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTcpSocket>

class WsClient : public QObject {
	Q_OBJECT
public:
	explicit WsClient(QObject *parent = nullptr);
	~WsClient() override;

	void open(const QString &host, quint16 port, const QString &path = "/");
	void close();
	bool is_open() const { return state_ == State::Open; }
	bool is_busy() const { return state_ != State::Idle; }
	void send_text(const QString &text);

signals:
	void opened();
	void closed();                         // always emitted once after a successful or failed open
	void failed(const QString &reason);    // emitted before closed() when something went wrong
	void text_received(const QString &text);

private:
	enum class State { Idle, Connecting, Handshake, Open };

	void on_connected();
	void on_ready_read();
	bool parse_handshake();
	void parse_frames();
	void send_frame(quint8 opcode, const QByteArray &payload);
	void finish(const QString &error);

	QTcpSocket sock_;
	State state_ = State::Idle;
	QByteArray buf_, key_, msg_;
	QString host_, path_;
	quint16 port_ = 0;
	quint8 msg_op_ = 0;
};
