/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;
class HistoryItem;
struct TextWithTags;

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Nano {

// One row of the settings page a plugin describes in plugin.settings.
struct PluginSetting {
	enum class Type {
		Header,
		Text,
		Switch,
		Input,
		Choice,
		Button,
	};
	Type type = Type::Text;
	QString key;
	QString title;
	QString subtitle;
	QStringList options;
	QString defaultValue;
};

// Lua plugins from the "plugins" folder next to tdata, see docs/PLUGINS.md.
struct PluginInfo {
	QString id;
	QString file;
	QString name;
	QString description;
	QString version;
	QString author;
	QString error;
	QString icon; // an emoji, or empty
	QString iconPath; // a picture next to the plugin, or empty
	QStringList permissions;
	std::vector<PluginSetting> settings;
	int commands = 0;
	int menuItems = 0;
	bool themes = false;
	bool networkAllowed = false;
	bool enabled = false;
};

void StartPlugins();
void ReloadPlugins();

// Safe mode: nanoGram runs without plugins. It is turned on for one start
// from the settings, by the -safemode argument, or after a start with
// plugins crashed in its first half a minute.
[[nodiscard]] bool SafeMode();
[[nodiscard]] QString SafeModeReason();
void RestartInSafeMode(bool safe);
void SetSafeModeArgument(bool safe);

[[nodiscard]] QString PluginsFolder();
[[nodiscard]] std::vector<PluginInfo> Plugins();
[[nodiscard]] std::optional<PluginInfo> FindPlugin(const QString &id);
[[nodiscard]] rpl::producer<> PluginsChanged();
void SetPluginEnabled(const QString &id, bool enabled);
void SetPluginNetworkAllowed(const QString &id, bool allowed);
void DeletePlugin(const QString &id);

// Reads what a plugin tells about itself before it is installed. The code
// runs in an empty Lua state: no messages, no network, no storage, "nano" is
// a dummy that does nothing.
[[nodiscard]] PluginInfo InspectPlugin(
	const QByteArray &code,
	const QString &fileName);

// Puts the plugin to the plugins folder (over the old one with the same id)
// and runs it. Returns an error to show, or an empty string.
[[nodiscard]] QString InstallPlugin(
	const QByteArray &code,
	const QString &fileName,
	bool allowNetwork);

// Values of the plugin.settings rows, kept in the plugin storage.
[[nodiscard]] QString PluginSettingValue(
	const QString &id,
	const QString &key);
void SetPluginSettingValue(
	const QString &id,
	const QString &key,
	const QString &value);
void PluginSettingClicked(const QString &id, int index);

// Runs commands and on_send handlers, returns false to cancel sending.
[[nodiscard]] bool ProcessOutgoing(
	not_null<PeerData*> peer,
	TextWithTags &text);

// Items plugins add with nano.menu.message.
void AddPluginMessageActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

// Colours plugins set with nano.theme.set, applied over every theme.
void ApplyPluginColors();

} // namespace Nano
