/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_app_icon.h"

#include "core/application.h"
#include "mainwindow.h"
#include "tray.h"
#include "window/main_window.h"
#include "window/window_controller.h"
#include "settings.h"

#include <QtCore/QFile>
#include <QtCore/QSaveFile>

#include <array>

#ifdef Q_OS_LINUX
#include <QtCore/QDir>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtGui/QGuiApplication>
#endif // Q_OS_LINUX

namespace Nano {
namespace {

constexpr auto kNames = std::array<const char*, kAppIconsCount>{
	"classic",
	"glass",
	"blue",
	"green",
	"extera",
	"liquid",
	"nanocord",
};

[[nodiscard]] QString StoragePath() {
	return cWorkingDir() + u"tdata/nanogram_icon"_q;
}

[[nodiscard]] AppIcon Read() {
	auto file = QFile(StoragePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return AppIcon::Classic;
	}
	const auto name = file.readAll().trimmed();
	for (auto i = 0; i != kAppIconsCount; ++i) {
		if (name == kNames[i]) {
			return AppIcon(i);
		}
	}
	return AppIcon::Classic;
}

[[nodiscard]] AppIcon &Current() {
	static auto result = Read();
	return result;
}

[[nodiscard]] QImage Load(int index, const QString &suffix) {
	return QImage(u":/gui/art/nano/"_q
		+ QString::fromLatin1(kNames[index])
		+ suffix
		+ u".png"_q);
}

#ifdef Q_OS_LINUX
// On Wayland the taskbar takes the icon from the launcher (.desktop file),
// not from the window, so point our launcher at the chosen icon.
void ApplyLauncherIcon(AppIcon icon) {
	const auto data = QStandardPaths::writableLocation(
		QStandardPaths::GenericDataLocation);
	const auto appId = QGuiApplication::desktopFileName().section('.', 0, 0);
	const auto name = appId + u"-"_q + QString::fromLatin1(kNames[int(icon)]);
	const auto iconsDir = data + u"/icons/hicolor/256x256/apps/"_q;
	QDir().mkpath(iconsDir);
	const auto path = iconsDir + name + u".png"_q;
	if (!QFile::exists(path)) {
		const auto image = Load(int(icon), QString());
		if (!image.isNull()) {
			image.scaled(
				256,
				256,
				Qt::KeepAspectRatio,
				Qt::SmoothTransformation).save(path);
		}
	}
	const auto desktop = data + u"/applications/"_q + appId + u".desktop"_q;
	auto file = QFile(desktop);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto was = QString::fromUtf8(file.readAll());
	file.close();
	auto now = was;
	now.replace(
		QRegularExpression(u"^Icon=.*$"_q, QRegularExpression::MultilineOption),
		u"Icon="_q + name);
	if (now == was) {
		return;
	}
	auto out = QSaveFile(desktop);
	if (out.open(QIODevice::WriteOnly)) {
		out.write(now.toUtf8());
		if (out.commit()) {
			QProcess::startDetached(u"kbuildsycoca6"_q, {});
		}
	}
}
#endif // Q_OS_LINUX

} // namespace

AppIcon CurrentAppIcon() {
#ifdef Q_OS_LINUX
	static const auto applied = [] {
		ApplyLauncherIcon(Current());
		return true;
	}();
	(void)applied;
#endif // Q_OS_LINUX
	return Current();
}

const QImage &AppIconImage(AppIcon icon) {
	static auto cache = std::array<QImage, kAppIconsCount>();
	auto &result = cache[int(icon)];
	if (result.isNull()) {
		result = Load(int(icon), QString());
	}
	return result;
}

const QImage &AppIconImageSmall(AppIcon icon) {
	static auto cache = std::array<QImage, kAppIconsCount>();
	auto &result = cache[int(icon)];
	if (result.isNull()) {
		result = Load(int(icon), u"_small"_q);
	}
	return result;
}

void SetAppIcon(AppIcon icon) {
	if (Current() == icon) {
		return;
	}
	Current() = icon;

	auto file = QSaveFile(StoragePath());
	if (file.open(QIODevice::WriteOnly)) {
		file.write(kNames[int(icon)]);
		if (!file.commit()) {
			LOG(("nanoGram Error: could not save the app icon."));
		}
	}

#ifdef Q_OS_LINUX
	ApplyLauncherIcon(icon);
#endif // Q_OS_LINUX
	Core::App().refreshApplicationIcon();
	Core::App().enumerateWindows([](not_null<Window::Controller*> window) {
		window->widget()->updateWindowIcon();
	});
	Core::App().tray().updateIconCounters();
}

} // namespace Nano
