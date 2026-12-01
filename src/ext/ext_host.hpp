// Loads extension DLLs (see ext_api.h) and plugs their pages into the overlay.
#pragma once
#include "ext_api.h"
#include <QString>
#include <memory>
#include <vector>

class QLibrary;

namespace ovl {

class Service;
namespace ui { class Overlay; }

class ExtensionHost {
public:
	ExtensionHost(ui::Overlay &overlay, Service &svc, const QString &config_dir);
	~ExtensionHost(); // calls every extension's shutdown(); destroy only AFTER the overlay (it owns the pages)
	void load_all();

private:
	void load_one(const QString &path);

	ui::Overlay &overlay_;
	std::vector<std::unique_ptr<QLibrary>> libs_; // deliberately never unloaded: Qt meta-objects live in these DLLs
	std::vector<const OvlExtension *> exts_;
	QString dir_;
};

} // namespace ovl
