#include "ws_client.hpp"
#include <QCryptographicHash>
#include <QRandomGenerator>

static constexpr quint64 MAX_FRAME = 64ull * 1024 * 1024;

WsClient::WsClient(QObject *parent) : QObject(parent)
{
	connect(&sock_, &QTcpSocket::connected, this, &WsClient::on_connected);
	connect(&sock_, &QTcpSocket::readyRead, this, &WsClient::on_ready_read);
	connect(&sock_, &QTcpSocket::disconnected, this, [this] { finish(QString()); });
	connect(&sock_, &QAbstractSocket::errorOccurred, this, [this] { finish(sock_.errorString()); });
}

WsClient::~WsClient()
{
	state_ = State::Idle; // no signals while being destroyed
	sock_.abort();
}

void WsClient::open(const QString &host, quint16 port, const QString &path)
{
	if (state_ != State::Idle) return;
	host_ = host;
	port_ = port;
	path_ = path.isEmpty() ? "/" : path;
	buf_.clear();
	msg_.clear();
	state_ = State::Connecting;
	sock_.connectToHost(host_, port_);
}

void WsClient::close()
{
	if (state_ == State::Open) send_frame(0x8, QByteArray()); // polite close frame
	finish(QString());
}

void WsClient::finish(const QString &error)
{
	if (state_ == State::Idle) return;
	state_ = State::Idle;
	sock_.abort();
	buf_.clear();
	if (!error.isEmpty()) emit failed(error);
	emit closed();
}

void WsClient::on_connected()
{
	QByteArray raw(16, 0);
	for (int i = 0; i < 16; ++i) raw[i] = char(QRandomGenerator::system()->bounded(256));
	key_ = raw.toBase64();
	state_ = State::Handshake;
	QByteArray req = "GET " + path_.toUtf8() + " HTTP/1.1\r\n";
	req += "Host: " + host_.toUtf8() + ":" + QByteArray::number(port_) + "\r\n";
	req += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
	req += "Sec-WebSocket-Key: " + key_ + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
	sock_.write(req);
}

void WsClient::on_ready_read()
{
	buf_ += sock_.readAll();
	if (state_ == State::Handshake && !parse_handshake()) return;
	if (state_ == State::Open) parse_frames();
}

// Returns true once the handshake is complete and accepted.
bool WsClient::parse_handshake()
{
	const int end = buf_.indexOf("\r\n\r\n");
	if (end < 0) return false;
	const QByteArray head = buf_.left(end);
	buf_.remove(0, end + 4);
	const QList<QByteArray> lines = head.split('\n');
	if (lines.isEmpty() || !lines[0].contains(" 101")) {
		finish("Server did not accept the WebSocket upgrade");
		return false;
	}
	const QByteArray want = QCryptographicHash::hash(key_ + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1).toBase64();
	bool ok = false;
	for (const QByteArray &l : lines) {
		const int c = l.indexOf(':');
		if (c < 0) continue;
		if (l.left(c).trimmed().toLower() == "sec-websocket-accept") ok = (l.mid(c + 1).trimmed() == want);
	}
	if (!ok) {
		finish("WebSocket handshake check failed");
		return false;
	}
	state_ = State::Open;
	emit opened();
	return state_ == State::Open;
}

void WsClient::parse_frames()
{
	while (state_ == State::Open) {
		if (buf_.size() < 2) return;
		const quint8 b0 = quint8(buf_[0]), b1 = quint8(buf_[1]);
		const bool fin = b0 & 0x80, masked = b1 & 0x80;
		const quint8 op = b0 & 0x0f;
		quint64 len = b1 & 0x7f;
		int pos = 2;
		if (len == 126) {
			if (buf_.size() < 4) return;
			len = (quint64(quint8(buf_[2])) << 8) | quint8(buf_[3]);
			pos = 4;
		} else if (len == 127) {
			if (buf_.size() < 10) return;
			len = 0;
			for (int i = 0; i < 8; ++i) len = (len << 8) | quint8(buf_[2 + i]);
			pos = 10;
		}
		if (len > MAX_FRAME) { finish("Frame too large"); return; }
		const int mask_at = pos;
		if (masked) pos += 4; // servers must not mask, but tolerate it
		if (quint64(buf_.size()) < quint64(pos) + len) return;

		QByteArray payload = buf_.mid(pos, int(len));
		if (masked)
			for (int i = 0; i < payload.size(); ++i) payload[i] = char(quint8(payload[i]) ^ quint8(buf_[mask_at + (i & 3)]));
		buf_.remove(0, pos + int(len));

		switch (op) {
		case 0x8: send_frame(0x8, QByteArray()); finish(QString()); return;
		case 0x9: send_frame(0xA, payload); break; // ping -> pong
		case 0xA: break;
		default: // 0x0 continuation, 0x1 text, 0x2 binary
			if (op != 0) { msg_op_ = op; msg_.clear(); }
			msg_ += payload;
			if (fin) {
				if (msg_op_ == 0x1) emit text_received(QString::fromUtf8(msg_));
				msg_.clear();
			}
		}
	}
}

void WsClient::send_text(const QString &text) { send_frame(0x1, text.toUtf8()); }

void WsClient::send_frame(quint8 opcode, const QByteArray &payload)
{
	if (state_ != State::Open) return;
	QByteArray f;
	f.append(char(0x80 | opcode));
	const quint64 n = quint64(payload.size());
	if (n < 126) f.append(char(0x80 | n));
	else if (n <= 0xFFFF) { f.append(char(0x80 | 126)); f.append(char(n >> 8)); f.append(char(n & 0xFF)); }
	else { f.append(char(0x80 | 127)); for (int i = 7; i >= 0; --i) f.append(char((n >> (8 * i)) & 0xFF)); }
	quint8 mask[4];
	for (auto &m : mask) m = quint8(QRandomGenerator::system()->bounded(256));
	for (quint8 m : mask) f.append(char(m));
	for (int i = 0; i < payload.size(); ++i) f.append(char(quint8(payload[i]) ^ mask[i & 3]));
	sock_.write(f);
}
