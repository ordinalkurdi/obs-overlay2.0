// OBS Overlay extension: Streamer.bot control page.
//
// Talks to a running Streamer.bot over its built-in WebSocket server (Servers/Clients > WebSocket Server, default
// ws://127.0.0.1:8080/). It lists your actions and runs them with one click. Streamer.bot itself keeps doing all the
// work (Twitch/YouTube/Kick, commands, rewards...); this page is only a remote, styled like the rest of the overlay.
#include "ext_api.h"
#include "ws_client.hpp"
#include <QCheckBox>
#include <QCryptographicHash>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <vector>

static const OvlHostApi *H = nullptr;

// ---- thin wrappers over the host's row factory -----------------------------------------------------------------------
static QWidget *make_row(const char *icon, const QString &title, const QString &sub = {}, bool chevron = false, const QString &tip = {})
{
	return static_cast<QWidget *>(H->create_row(icon, title.toUtf8().constData(), sub.toUtf8().constData(), chevron ? 1 : 0, tip.toUtf8().constData()));
}
static void row_texts(QWidget *r, const QString &title, const QString &sub)
{
	H->row_set_texts(r, title.isNull() ? nullptr : title.toUtf8().constData(), sub.isNull() ? nullptr : sub.toUtf8().constData());
}
static void say(const char *level, const QString &text) { H->say(level, text.toUtf8().constData()); }

// The host's Row emits clicked(); an extension cannot see that class, so a tiny proxy turns the signal into a callback.
class Click : public QObject {
	Q_OBJECT
public:
	Click(QWidget *row, std::function<void()> fn) : QObject(row), fn_(std::move(fn)) { connect(row, SIGNAL(clicked()), this, SLOT(fire())); }
public slots:
	void fire() { if (fn_) fn_(); }
private:
	std::function<void()> fn_;
};
static void on_click(QWidget *row, std::function<void()> fn) { new Click(row, std::move(fn)); }

// ---- page ------------------------------------------------------------------------------------------------------------
class SbPage : public QWidget {
	Q_OBJECT
public:
	explicit SbPage(QWidget *parent) : QWidget(parent)
	{
		load_cfg();
		build();
		ws_ = new WsClient(this);
		connect(ws_, &WsClient::opened, this, [this] { set_status(tr("Connected, waiting for Streamer.bot..."), true); });
		connect(ws_, &WsClient::text_received, this, &SbPage::on_text);
		connect(ws_, &WsClient::failed, this, [this](const QString &r) { last_error_ = r; });
		connect(ws_, &WsClient::closed, this, &SbPage::on_closed);
		retry_.setInterval(5000);
		connect(&retry_, &QTimer::timeout, this, [this] { if (auto_ && !ws_->is_busy()) connect_now(); });
	}

protected:
	void showEvent(QShowEvent *e) override
	{
		QWidget::showEvent(e);
		if (!started_) {
			started_ = true;
			if (auto_) connect_now();
		}
	}

private:
	struct Act {
		QWidget *row;
		QString id, name, group;
		bool enabled;
	};

	// -- settings (own json file next to the overlay's settings; the password is only written if "remember" is ticked) --
	QString cfg_path() const { return QString::fromUtf8(H->config_dir()) + "/streamerbot.json"; }
	void load_cfg()
	{
		QFile f(cfg_path());
		QJsonObject o;
		if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
		host_ = o.value("host").toString("127.0.0.1");
		port_ = o.value("port").toInt(8080);
		remember_ = o.value("remember").toBool(false);
		password_ = remember_ ? o.value("password").toString() : QString();
		auto_ = o.value("auto_connect").toBool(true);
		exe_ = o.value("exe").toString();
	}
	void save_cfg()
	{
		QJsonObject o{{"host", host_}, {"port", port_}, {"remember", remember_}, {"auto_connect", auto_}, {"exe", exe_}};
		if (remember_) o["password"] = password_;
		QFile f(cfg_path());
		if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QJsonDocument(o).toJson());
	}

	// -- UI ---------------------------------------------------------------------------------------------------------------
	void build()
	{
		setObjectName("plain"); // same flat background as the overlay's own pages
		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(0, 0, 0, 0);
		outer->setSpacing(0);

		conn_row_ = make_row("radio-off", tr("Connection"), tr("Not connected"), false, tr("Connect / disconnect from Streamer.bot"));
		on_click(conn_row_, [this] { ws_->is_busy() ? disconnect_now(true) : connect_now(); });
		outer->addWidget(conn_row_);

		auto *launch = make_row("external", tr("Open Streamer.bot"), exe_.isEmpty() ? tr("Choose Streamer.bot.exe once") : QFileInfo(exe_).fileName(), false);
		launch_row_ = launch;
		on_click(launch, [this] { launch_app(); });
		outer->addWidget(launch);

		auto *refresh = make_row("restore", tr("Refresh actions"), {}, false);
		on_click(refresh, [this] { request_actions(); });
		outer->addWidget(refresh);

		auto *cfg = make_row("settings", tr("Connection settings"), tr("Address, port, password"), true);
		on_click(cfg, [this] { settings_card_->setVisible(!settings_card_->isVisible()); });
		outer->addWidget(cfg);
		build_settings_card();
		outer->addWidget(settings_card_);

		outer->addWidget(static_cast<QWidget *>(H->create_separator()));

		search_ = new QLineEdit;
		search_->setPlaceholderText(tr("Search actions"));
		search_->setClearButtonEnabled(true);
		search_->setContentsMargins(0, 0, 0, 0);
		auto *sbox = new QWidget;
		auto *sl = new QHBoxLayout(sbox);
		sl->setContentsMargins(12, 8, 12, 6);
		sl->addWidget(search_);
		outer->addWidget(sbox);
		connect(search_, &QLineEdit::textChanged, this, [this] { apply_filter(); });

		empty_ = new QLabel(tr("Connect to Streamer.bot to see your actions."));
		empty_->setObjectName("dim");
		empty_->setWordWrap(true);
		empty_->setContentsMargins(16, 6, 16, 6);
		outer->addWidget(empty_);

		list_host_ = new QWidget;
		list_lay_ = new QVBoxLayout(list_host_);
		list_lay_->setContentsMargins(0, 0, 0, 0);
		list_lay_->setSpacing(0);
		list_lay_->addStretch(1);
		auto *sc = new QScrollArea;
		sc->setWidgetResizable(true);
		sc->setFrameShape(QFrame::NoFrame);
		sc->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		sc->setWidget(list_host_);
		outer->addWidget(sc, 1);
	}

	void build_settings_card()
	{
		settings_card_ = new QFrame;
		settings_card_->setObjectName("card");
		settings_card_->setVisible(false);
		auto *g = new QGridLayout(settings_card_);
		g->setContentsMargins(12, 10, 12, 12);
		g->setHorizontalSpacing(8);
		g->setVerticalSpacing(6);

		auto label = [](const QString &t) {
			auto *l = new QLabel(t);
			l->setObjectName("dim");
			return l;
		};
		host_in_ = new QLineEdit(host_);
		port_in_ = new QSpinBox;
		port_in_->setRange(1, 65535);
		port_in_->setValue(port_);
		pass_in_ = new QLineEdit(password_);
		pass_in_->setEchoMode(QLineEdit::Password);
		pass_in_->setPlaceholderText(tr("Only if the server asks for one"));
		remember_in_ = new QCheckBox(tr("Remember password on this PC"));
		remember_in_->setChecked(remember_);
		auto_in_ = new QCheckBox(tr("Connect automatically"));
		auto_in_->setChecked(auto_);
		exe_in_ = new QLineEdit(exe_);
		exe_in_->setPlaceholderText(tr("Path to Streamer.bot.exe"));
		auto *browse = new QPushButton(tr("Browse..."));
		auto *save = new QPushButton(tr("Save and reconnect"));
		save->setObjectName("primary");

		int r = 0;
		g->addWidget(label(tr("Address")), r, 0);
		g->addWidget(host_in_, r++, 1, 1, 2);
		g->addWidget(label(tr("Port")), r, 0);
		g->addWidget(port_in_, r++, 1, 1, 2);
		g->addWidget(label(tr("Password")), r, 0);
		g->addWidget(pass_in_, r++, 1, 1, 2);
		g->addWidget(remember_in_, r++, 1, 1, 2);
		g->addWidget(auto_in_, r++, 1, 1, 2);
		g->addWidget(label(tr("Program")), r, 0);
		g->addWidget(exe_in_, r, 1);
		g->addWidget(browse, r++, 2);
		g->addWidget(save, r++, 1, 1, 2);
		g->setColumnStretch(1, 1);

		connect(browse, &QPushButton::clicked, this, [this] {
			const QString f = QFileDialog::getOpenFileName(this, tr("Streamer.bot"), exe_in_->text(), tr("Programs (*.exe);;All files (*)"));
			if (!f.isEmpty()) exe_in_->setText(f);
		});
		connect(save, &QPushButton::clicked, this, [this] {
			host_ = host_in_->text().trimmed().isEmpty() ? QString("127.0.0.1") : host_in_->text().trimmed();
			port_ = port_in_->value();
			password_ = pass_in_->text();
			remember_ = remember_in_->isChecked();
			auto_ = auto_in_->isChecked();
			exe_ = exe_in_->text().trimmed();
			save_cfg();
			row_texts(launch_row_, {}, exe_.isEmpty() ? tr("Choose Streamer.bot.exe once") : QFileInfo(exe_).fileName());
			disconnect_now(false);
			connect_now();
			say("success", tr("Streamer.bot settings saved"));
		});
	}

	void set_status(const QString &sub, bool on)
	{
		H->row_set_icon(conn_row_, on ? "radio-on" : "radio-off", on ? H->accent_color() : nullptr);
		row_texts(conn_row_, {}, sub);
	}

	// -- connection -------------------------------------------------------------------------------------------------------
	void connect_now()
	{
		if (ws_->is_busy()) return;
		manual_stop_ = false;
		no_retry_ = false;
		last_error_.clear();
		set_status(tr("Connecting to %1:%2...").arg(host_).arg(port_), false);
		ws_->open(host_, quint16(port_), "/");
	}
	void disconnect_now(bool manual)
	{
		manual_stop_ = manual;
		retry_.stop();
		ws_->close();
	}
	void on_closed()
	{
		clear_actions();
		empty_->setVisible(true);
		empty_->setText(tr("Connect to Streamer.bot to see your actions."));
		version_.clear();
		if (manual_stop_) {
			set_status(tr("Disconnected"), false);
			return;
		}
		QString why = last_error_.isEmpty() ? tr("Not connected") : last_error_;
		if (last_error_.contains("refused", Qt::CaseInsensitive))
			why = tr("Streamer.bot is not running, or its WebSocket Server is off (Servers/Clients > WebSocket Server)");
		set_status(why, false);
		if (auto_ && !no_retry_) retry_.start();
	}

	void request(const QString &name, const QString &id, const QJsonObject &extra = {})
	{
		QJsonObject o = extra;
		o["request"] = name;
		o["id"] = id;
		ws_->send_text(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
	}
	void request_actions()
	{
		if (ws_->is_open() && authed_) request("GetActions", "actions");
		else say("warn", tr("Not connected to Streamer.bot"));
	}

	// Streamer.bot's login: secret = base64(sha256(password + salt)); answer = base64(sha256(secret + challenge)).
	static QString auth_answer(const QString &password, const QString &salt, const QString &challenge)
	{
		const QByteArray secret = QCryptographicHash::hash((password + salt).toUtf8(), QCryptographicHash::Sha256).toBase64();
		return QString::fromLatin1(QCryptographicHash::hash(secret + challenge.toUtf8(), QCryptographicHash::Sha256).toBase64());
	}

	void on_text(const QString &text)
	{
		const QJsonObject o = QJsonDocument::fromJson(text.toUtf8()).object();
		if (o.isEmpty()) return;
		const QString id = o.value("id").toString();

		if (o.value("request").toString() == "Hello") {
			version_ = o.value("info").toObject().value("version").toString();
			const QJsonObject a = o.value("authentication").toObject();
			authed_ = false;
			if (!a.isEmpty()) {
				if (password_.isEmpty()) {
					last_error_ = tr("Streamer.bot needs a password (Connection settings)");
					no_retry_ = true; // retrying cannot fix this
					ws_->close();
					return;
				}
				request("Authenticate", "auth", {{"authentication", auth_answer(password_, a.value("salt").toString(), a.value("challenge").toString())}});
			} else {
				authed_ = true;
				request("GetActions", "actions");
			}
			return;
		}
		if (id == "auth") {
			if (o.value("status").toString() == "ok") {
				authed_ = true;
				request("GetActions", "actions");
			} else {
				last_error_ = tr("Wrong password (Connection settings)");
				no_retry_ = true; // do not hammer the server with a wrong login
				ws_->close();
			}
			return;
		}
		if (id == "actions") {
			if (o.value("status").toString() == "ok") fill_actions(o.value("actions").toArray());
			else say("error", tr("Could not read the action list"));
			return;
		}
		if (id.startsWith("do-")) {
			const QString name = pending_.take(id);
			if (o.value("status").toString() == "ok") say("success", tr("Ran: %1").arg(name));
			else say("error", tr("%1 failed: %2").arg(name, o.value("error").toString(tr("unknown error"))));
		}
	}

	// -- actions ----------------------------------------------------------------------------------------------------------
	void clear_actions()
	{
		for (auto &a : acts_) a.row->deleteLater();
		acts_.clear();
	}

	void fill_actions(const QJsonArray &arr)
	{
		clear_actions();
		for (const QJsonValue &v : arr) {
			const QJsonObject a = v.toObject();
			Act act;
			act.id = a.value("id").toString();
			act.name = a.value("name").toString();
			act.group = a.value("group").toString();
			act.enabled = a.value("enabled").toBool(true);
			act.row = nullptr;
			if (!act.id.isEmpty()) acts_.push_back(act);
		}
		std::sort(acts_.begin(), acts_.end(), [](const Act &x, const Act &y) {
			const int g = QString::compare(x.group, y.group, Qt::CaseInsensitive);
			return g != 0 ? g < 0 : QString::compare(x.name, y.name, Qt::CaseInsensitive) < 0;
		});
		int pos = 0;
		for (auto &a : acts_) {
			QString sub = a.group;
			if (!a.enabled) sub = sub.isEmpty() ? tr("disabled") : sub + " - " + tr("disabled");
			a.row = make_row("play", a.name, sub, false, a.enabled ? tr("Run this action") : tr("This action is disabled in Streamer.bot"));
			H->row_set_right_icon(a.row, "play", "#9a9a9a");
			a.row->setEnabled(a.enabled);
			const QString id = a.id, name = a.name;
			on_click(a.row, [this, id, name] { run_action(id, name); });
			list_lay_->insertWidget(pos++, a.row);
		}
		set_status(tr("Connected %1- %2 actions").arg(version_.isEmpty() ? QString() : "(" + version_ + ") ").arg(acts_.size()), true);
		empty_->setVisible(acts_.empty());
		if (acts_.empty()) empty_->setText(tr("No actions found. Create some in Streamer.bot first."));
		apply_filter();
	}

	void apply_filter()
	{
		const QString q = search_->text().trimmed();
		for (auto &a : acts_)
			a.row->setVisible(q.isEmpty() || a.name.contains(q, Qt::CaseInsensitive) || a.group.contains(q, Qt::CaseInsensitive));
	}

	void run_action(const QString &id, const QString &name)
	{
		if (!ws_->is_open() || !authed_) { say("warn", tr("Not connected to Streamer.bot")); return; }
		const QString rid = QString("do-%1").arg(++counter_);
		pending_[rid] = name;
		request("DoAction", rid, {{"action", QJsonObject{{"id", id}}}});
	}

	void launch_app()
	{
		if (exe_.isEmpty() || !QFileInfo::exists(exe_)) {
			const QString f = QFileDialog::getOpenFileName(this, tr("Select Streamer.bot.exe"), QString(), tr("Programs (*.exe);;All files (*)"));
			if (f.isEmpty()) return;
			exe_ = f;
			exe_in_->setText(f);
			save_cfg();
			row_texts(launch_row_, {}, QFileInfo(exe_).fileName());
		}
		// Streamer.bot loads its dlls/settings relative to its own folder.
		if (!QProcess::startDetached(exe_, {}, QFileInfo(exe_).absolutePath())) say("error", tr("Could not start Streamer.bot"));
		else say("info", tr("Starting Streamer.bot..."));
	}

	WsClient *ws_ = nullptr;
	QTimer retry_;
	bool started_ = false, authed_ = false, manual_stop_ = false, no_retry_ = false;
	QString host_, password_, exe_, version_, last_error_;
	int port_ = 8080;
	bool remember_ = false, auto_ = true;
	int counter_ = 0;
	QHash<QString, QString> pending_;
	std::vector<Act> acts_;

	QWidget *conn_row_ = nullptr, *launch_row_ = nullptr, *list_host_ = nullptr;
	QVBoxLayout *list_lay_ = nullptr;
	QFrame *settings_card_ = nullptr;
	QLineEdit *search_ = nullptr, *host_in_ = nullptr, *pass_in_ = nullptr, *exe_in_ = nullptr;
	QSpinBox *port_in_ = nullptr;
	QCheckBox *remember_in_ = nullptr, *auto_in_ = nullptr;
	QLabel *empty_ = nullptr;
};

// ---- extension entry point ------------------------------------------------------------------------------------------
static void *create_page(void *parent) { return new SbPage(static_cast<QWidget *>(parent)); }

static const OvlExtension EXT = {
	OVL_EXT_API_VERSION, "streamerbot", "Streamer.bot", "Run your Streamer.bot actions", "play", create_page, nullptr,
};

extern "C" OVL_EXT_EXPORT const OvlExtension *ovl_extension_init(const OvlHostApi *host)
{
	if (!host || host->version != OVL_EXT_API_VERSION) return nullptr;
	H = host;
	return &EXT;
}

#include "streamerbot.moc"
