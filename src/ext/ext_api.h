/*
 * OBS Overlay - extension API (version 1)
 *
 * An extension is a separate DLL dropped into
 *     %APPDATA%\obs-studio\plugin_config\obs-overlay\extensions\
 * (or <obs-overlay data folder>\extensions\). On start, OBS Overlay loads every library in those folders that exports
 *     ovl_extension_init
 * and adds one row for it at the bottom of the panel. Clicking the row opens the extension's page inside the overlay.
 *
 * The interface is plain C on purpose: widgets are passed as void* (really QWidget*), strings are UTF-8. Both sides run
 * inside OBS and share OBS's Qt6 DLLs, so a QWidget created by an extension can live inside the overlay. Everything is
 * called on the Qt UI thread (= OBS main thread).
 */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define OVL_EXT_API_VERSION 1

#if defined(_WIN32)
#define OVL_EXT_EXPORT __declspec(dllexport)
#else
#define OVL_EXT_EXPORT __attribute__((visibility("default")))
#endif

/* Services the overlay offers to extensions. Any field may be called after ovl_extension_init() returns. */
typedef struct OvlHostApi {
	int version; /* OVL_EXT_API_VERSION the host was built with */

	/* Overlay-styled rows (same look as Record / Gallery / Widgets). Returns a QWidget*; connect to its clicked() signal
	 * with SIGNAL(clicked()). icon: one of the overlay's built-in icon names ("play", "folder", "settings", ...).
	 * color: "#rrggbb" or NULL for the default text color. */
	void *(*create_row)(const char *icon, const char *title, const char *subtitle, int chevron, const char *tooltip);
	void (*row_set_texts)(void *row, const char *title /*NULL = keep*/, const char *subtitle /*NULL = keep*/);
	void (*row_set_icon)(void *row, const char *icon, const char *color);
	void (*row_set_right_icon)(void *row, const char *icon, const char *color);
	void *(*create_separator)(void); /* thin QFrame line between sections */

	/* Fills *qicon_out (a QIcon*) with one of the overlay's icons. */
	void (*get_icon)(const char *icon, const char *color, void *qicon_out);

	/* Centered, click-through notification. level: "info" | "success" | "warn" | "error". */
	void (*say)(const char *level, const char *text);

	const char *(*accent_color)(void); /* current accent as "#rrggbb" (pointer valid until the next call) */
	const char *(*config_dir)(void);   /* folder where the extension may keep its own files (UTF-8, valid forever) */
} OvlHostApi;

/* What an extension tells the overlay about itself. All strings must stay valid for the life of the process. */
typedef struct OvlExtension {
	int version;          /* OVL_EXT_API_VERSION the extension was built with */
	const char *id;       /* unique, e.g. "streamerbot" */
	const char *title;    /* row title and page title, e.g. "Streamer.bot" */
	const char *subtitle; /* dim line under the row title */
	const char *icon;     /* built-in icon name for the row */

	/* Called the first time the user opens the page (never at startup). Return a QWidget* (or NULL on failure).
	 * The overlay owns the widget afterwards and deletes it when OBS closes. */
	void *(*create_page)(void *parent_qwidget);

	/* Called once, after the overlay and all pages have been destroyed. May be NULL. */
	void (*shutdown)(void);
} OvlExtension;

typedef const OvlExtension *(*OvlExtensionInitFn)(const OvlHostApi *host);

#ifdef __cplusplus
}
#endif
