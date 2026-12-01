#include "ext_host.hpp"
#include "../core/service.hpp"
#include "../ui/common.hpp"
#include "../ui/overlay.hpp"
#include <QDir>
#include <QLibrary>
#include <QSet>
#include <obs-module.h>

namespace ovl {

// The C function table has no `this`, so the host services it needs are file-local.
static Service *g_svc = nullptr;
static QByteArray g_dir_utf8;
static QByteArray g_accent;

static QString qs(const char *s) { return s ? QString::fromUtf8(s) : QString(); }
static QString color_or_fg(const char *c) { return c && *c ? QString::fromUtf8(c) : ui::FG; }
static ui::Row *as_row(void *p) { return static_cast<ui::Row *>(static_cast<QWidget *>(p)); }

static void *api_create_row(const char *icon, const char *title, const char *sub, int chevron, const char *tip)
{
	QWidget *w = new ui::Row(qs(icon), qs(title), qs(sub), chevron != 0, qs(tip));
	return w;
}
static void api_row_set_texts(void *row, const char *title, const char *sub)
{
	if (row) as_row(row)->set_texts(qs(title), qs(sub), title != nullptr, sub != nullptr);
}
static void api_row_set_icon(void *row, const char *icon, const char *color)
{
	if (row) as_row(row)->set_icon(qs(icon), color_or_fg(color));
}
static void api_row_set_right_icon(void *row, const char *icon, const char *color)
{
	if (row) as_row(row)->set_right_icon(qs(icon), color_or_fg(color));
}
static void *api_create_separator()
{
	QWidget *w = ui::separator();
	return w;
}
static void api_get_icon(const char *icon, const char *color, void *out)
{
	if (out) *static_cast<QIcon *>(out) = ui::icon(qs(icon), color_or_fg(color));
}
static void api_say(const char *level, const char *text)
{
	if (g_svc) g_svc->say(level && *level ? qs(level) : QString("info"), qs(text));
}
static const char *api_accent()
{
	g_accent = g_svc ? g_svc->cfg.s("accent").toUtf8() : QByteArray("#4cc38a");
	return g_accent.constData();
}
static const char *api_config_dir() { return g_dir_utf8.constData(); }

static const OvlHostApi g_api = {
	OVL_EXT_API_VERSION, api_create_row,  api_row_set_texts, api_row_set_icon, api_row_set_right_icon,
	api_create_separator, api_get_icon, api_say,           api_accent,       api_config_dir,
};

// ---------------------------------------------------------------------------------------------------------------------
ExtensionHost::ExtensionHost(ui::Overlay &overlay, Service &svc, const QString &config_dir) : overlay_(overlay), dir_(config_dir + "/extensions")
{
	g_svc = &svc;
	g_dir_utf8 = config_dir.toUtf8();
	QDir().mkpath(dir_); // so the user can see where to drop extension DLLs
}

ExtensionHost::~ExtensionHost()
{
	for (const OvlExtension *e : exts_)
		if (e->shutdown) e->shutdown();
	g_svc = nullptr;
}

void ExtensionHost::load_all()
{
	QStringList dirs{dir_};
	if (char *p = obs_module_file("extensions")) { // <plugin data>/extensions, optional
		dirs << QString::fromUtf8(p);
		bfree(p);
	}
	for (const QString &d : dirs) {
		const QDir dir(d);
		for (const QString &fn : dir.entryList(QDir::Files, QDir::Name))
			if (QLibrary::isLibrary(fn)) load_one(dir.filePath(fn)); // "x.dll.disabled" is not a library: rename to disable
	}
}

void ExtensionHost::load_one(const QString &path)
{
	auto lib = std::make_unique<QLibrary>(path);
	if (!lib->load()) {
		blog(LOG_WARNING, "[obs-overlay] extension %s: cannot load (%s)", qUtf8Printable(path), qUtf8Printable(lib->errorString()));
		return;
	}
	auto init = reinterpret_cast<OvlExtensionInitFn>(lib->resolve("ovl_extension_init"));
	if (!init) { // an ordinary DLL that is not an extension: ignore silently
		lib->unload();
		return;
	}
	const OvlExtension *e = init(&g_api);
	if (!e || e->version != OVL_EXT_API_VERSION || !e->id || !e->title || !e->create_page) {
		blog(LOG_WARNING, "[obs-overlay] extension %s: incompatible API version or incomplete, skipped", qUtf8Printable(path));
		return; // keep the library loaded: it may already have registered Qt types
	}
	for (const OvlExtension *o : exts_)
		if (QString::fromUtf8(o->id) == QString::fromUtf8(e->id)) {
			blog(LOG_WARNING, "[obs-overlay] extension id '%s' already loaded, skipping %s", e->id, qUtf8Printable(path));
			return;
		}
	exts_.push_back(e);
	libs_.push_back(std::move(lib));
	overlay_.add_extension(QString::fromUtf8(e->id), QString::fromUtf8(e->title), qs(e->subtitle), qs(e->icon && *e->icon ? e->icon : "play"),
			       [e](QWidget *parent) { return static_cast<QWidget *>(e->create_page(parent)); });
	blog(LOG_INFO, "[obs-overlay] extension loaded: %s (%s)", e->title, qUtf8Printable(path));
}

} // namespace ovl
