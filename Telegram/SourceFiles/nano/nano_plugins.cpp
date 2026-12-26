/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_plugins.h"

#include "api/api_common.h"
#include "api/api_editing.h"
#include "apiwrap.h"
#include "base/unixtime.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/version.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/data_web_page.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "nano/nano_options.h"
#include "ui/basic_click_handlers.h"
#include "ui/style/style_core_palette.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "settings.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QCoreApplication>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <lua.hpp>

namespace Nano {
namespace {

bool SafeModeArgument = false;

constexpr auto kMaxMemory = size_t(32) * 1024 * 1024;
constexpr auto kLoadTimeout = crl::time(1000);
constexpr auto kCallTimeout = crl::time(250);
constexpr auto kSendInterval = crl::time(1500);
constexpr auto kMaxStorageSize = 256 * 1024;
constexpr auto kMaxTextSize = 4096;
constexpr auto kMaxTimers = 64;
constexpr auto kMinTimeout = crl::time(50);
constexpr auto kMinInterval = crl::time(1000);
constexpr auto kMaxRequests = 4;
constexpr auto kMaxResponse = qint64(2) * 1024 * 1024;
constexpr auto kRequestTimeout = 15000;
constexpr auto kMaxJsonDepth = 32;

struct LuaTimer {
	std::unique_ptr<base::Timer> timer;
	int ref = LUA_NOREF;
	bool repeat = false;
};

struct MenuItem {
	QString title;
	int ref = LUA_NOREF;
};

struct Plugin {
	PluginInfo info;
	lua_State *state = nullptr;
	size_t memory = 0;
	crl::time deadline = 0;
	base::flat_map<QString, int> commands;
	std::vector<int> onSend;
	std::vector<int> onMessage;
	std::vector<int> onUnload;
	std::vector<MenuItem> messageMenu;
	std::vector<int> settingRefs; // on_click / on_change for each row
	base::flat_map<QString, QColor> colors;
	std::map<int, LuaTimer> timers;
	int nextTimer = 1;
	int requests = 0;
	QJsonObject storage;
	crl::time lastSend = 0;
	std::shared_ptr<bool> alive = std::make_shared<bool>(true);

	~Plugin() {
		timers.clear();
		alive = nullptr;
		if (state) {
			lua_close(state);
		}
	}
};

using Alive = std::weak_ptr<bool>;

struct State {
	std::vector<std::unique_ptr<Plugin>> list;
	rpl::event_stream<> changes;
	rpl::lifetime sessionLifetime;
	rpl::lifetime lifetime;
	bool started = false;
	bool safeMode = false;
	QString safeReason;
	std::unique_ptr<base::Timer> crashGuard;
	bool sendingFromPlugin = false;
	base::flat_map<QString, QColor> originalColors;
	bool paletteNotifyQueued = false;
	std::unique_ptr<QNetworkAccessManager> network;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

[[nodiscard]] QString DisabledPath() {
	return PluginsFolder() + u"disabled.json"_q;
}

[[nodiscard]] QString NetworkPath() {
	return PluginsFolder() + u"network.json"_q;
}

[[nodiscard]] QString SafeModeRequestPath() {
	return PluginsFolder() + u"safe_mode"_q;
}

[[nodiscard]] QString CrashMarkerPath() {
	return PluginsFolder() + u".starting"_q;
}

[[nodiscard]] QString StoragePath(const QString &id) {
	return PluginsFolder() + u"data/"_q + id + u".json"_q;
}

[[nodiscard]] QStringList ReadList(const QString &path) {
	auto file = QFile(path);
	auto result = QStringList();
	if (file.open(QIODevice::ReadOnly)) {
		for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
			result.push_back(value.toString());
		}
	}
	return result;
}

void WriteList(const QString &path, const QStringList &list) {
	auto array = QJsonArray();
	for (const auto &id : list) {
		array.push_back(id);
	}
	auto file = QSaveFile(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(array).toJson());
		file.commit();
	}
}

[[nodiscard]] Plugin *Self(lua_State *L) {
	return static_cast<Plugin*>(lua_touserdata(L, lua_upvalueindex(1)));
}

[[nodiscard]] bool Runnable(not_null<const Plugin*> plugin) {
	return plugin->info.enabled
		&& plugin->state
		&& plugin->info.error.isEmpty();
}

[[nodiscard]] Plugin *FindById(const QString &id) {
	for (const auto &plugin : Data().list) {
		if (plugin->info.id == id) {
			return plugin.get();
		}
	}
	return nullptr;
}

[[nodiscard]] QString ToQString(lua_State *L, int index) {
	auto size = size_t();
	const auto data = luaL_checklstring(L, index, &size);
	return QString::fromUtf8(data, int(std::min(size, size_t(kMaxTextSize * 4))));
}

void PushQString(lua_State *L, const QString &value) {
	const auto utf8 = value.toUtf8();
	lua_pushlstring(L, utf8.constData(), utf8.size());
}

void *Allocate(void *ud, void *ptr, size_t osize, size_t nsize) {
	const auto plugin = static_cast<Plugin*>(ud);
	if (!ptr) {
		osize = 0;
	}
	if (nsize == 0) {
		plugin->memory -= osize;
		free(ptr);
		return nullptr;
	}
	if (plugin->memory - osize + nsize > kMaxMemory) {
		return nullptr;
	}
	const auto result = realloc(ptr, nsize);
	if (result) {
		plugin->memory = plugin->memory - osize + nsize;
	}
	return result;
}

void TimeoutHook(lua_State *L, lua_Debug *) {
	auto plugin = (Plugin*)nullptr;
	lua_getallocf(L, reinterpret_cast<void**>(&plugin));
	if (plugin && plugin->deadline && crl::now() > plugin->deadline) {
		luaL_error(L, "the plugin took too long and was stopped");
	}
}

void Toast(const QString &text) {
	if (const auto window = Core::App().activeWindow()) {
		window->showToast(text);
	}
}

void ReportError(not_null<Plugin*> plugin, const QString &where) {
	const auto L = plugin->state;
	const auto message = lua_isstring(L, -1)
		? QString::fromUtf8(lua_tostring(L, -1))
		: u"unknown error"_q;
	lua_pop(L, 1);
	plugin->info.error = where + u": "_q + message;
	LOG(("nanoGram Plugins: %1 %2").arg(plugin->info.id, plugin->info.error));
}

// Calls the function on the stack below nargs arguments.
[[nodiscard]] bool Call(
		not_null<Plugin*> plugin,
		int nargs,
		int nresults,
		const QString &where,
		crl::time timeout = kCallTimeout) {
	plugin->deadline = crl::now() + timeout;
	const auto result = lua_pcall(plugin->state, nargs, nresults, 0);
	plugin->deadline = 0;
	if (result != LUA_OK) {
		ReportError(plugin, where);
		return false;
	}
	return true;
}

// For callbacks the user triggers: an error is shown, the plugin keeps working.
bool CallSoft(
		not_null<Plugin*> plugin,
		int nargs,
		int nresults,
		const QString &where) {
	if (Call(plugin, nargs, nresults, where)) {
		return true;
	}
	Toast(plugin->info.name + u": "_q + plugin->info.error);
	plugin->info.error = QString();
	return false;
}

[[nodiscard]] Main::Session *ActiveSession() {
	auto &domain = Core::App().domain();
	return (domain.started() && domain.active().sessionExists())
		? &domain.active().session()
		: nullptr;
}

[[nodiscard]] PeerId ParsePeerId(lua_Integer id) {
	constexpr auto kChannelShift = lua_Integer(1000000000000LL);
	if (id > 0) {
		return peerFromUser(UserId(uint64(id)));
	} else if (id < -kChannelShift) {
		return peerFromChannel(ChannelId(uint64(-id - kChannelShift)));
	} else if (id < 0) {
		return peerFromChat(ChatId(uint64(-id)));
	}
	return PeerId();
}

void PushPeer(lua_State *L, not_null<PeerData*> peer) {
	lua_createtable(L, 0, 2);
	lua_pushinteger(L, PeerIdText(peer).toLongLong());
	lua_setfield(L, -2, "id");
	PushQString(L, peer->name());
	lua_setfield(L, -2, "name");
}

void PushMessage(lua_State *L, not_null<HistoryItem*> item) {
	lua_createtable(L, 0, 8);
	lua_pushinteger(L, item->id.bare);
	lua_setfield(L, -2, "id");
	PushQString(L, item->originalText().text);
	lua_setfield(L, -2, "text");
	lua_pushboolean(L, item->out());
	lua_setfield(L, -2, "outgoing");
	PushPeer(L, item->history()->peer);
	lua_setfield(L, -2, "chat");
	PushPeer(L, item->from());
	lua_setfield(L, -2, "from");
	lua_pushinteger(L, lua_Integer(item->date()));
	lua_setfield(L, -2, "date");
}

void SaveStorage(not_null<Plugin*> plugin) {
	QDir().mkpath(PluginsFolder() + u"data"_q);
	auto file = QSaveFile(StoragePath(plugin->info.id));
	if (file.open(QIODevice::WriteOnly)) {
		file.write(QJsonDocument(plugin->storage).toJson());
		file.commit();
	}
}

// --- json ---

QJsonValue ToJson(lua_State *L, int index, int depth) {
	index = lua_absindex(L, index);
	switch (lua_type(L, index)) {
	case LUA_TBOOLEAN: return QJsonValue(bool(lua_toboolean(L, index)));
	case LUA_TNUMBER:
		return lua_isinteger(L, index)
			? QJsonValue(qint64(lua_tointeger(L, index)))
			: QJsonValue(double(lua_tonumber(L, index)));
	case LUA_TSTRING: return QJsonValue(QString::fromUtf8(lua_tostring(L, index)));
	case LUA_TTABLE: {
		if (depth > kMaxJsonDepth || !lua_checkstack(L, 4)) {
			return QJsonValue();
		}
		const auto length = lua_Integer(lua_rawlen(L, index));
		auto count = lua_Integer(0);
		auto array = true;
		lua_pushnil(L);
		while (lua_next(L, index)) {
			++count;
			if (!lua_isinteger(L, -2)
				|| lua_tointeger(L, -2) < 1
				|| lua_tointeger(L, -2) > length) {
				array = false;
			}
			lua_pop(L, 1);
		}
		if (array && count == length && length > 0) {
			auto result = QJsonArray();
			for (auto i = lua_Integer(1); i <= length; ++i) {
				lua_rawgeti(L, index, i);
				result.push_back(ToJson(L, -1, depth + 1));
				lua_pop(L, 1);
			}
			return result;
		}
		auto result = QJsonObject();
		lua_pushnil(L);
		while (lua_next(L, index)) {
			const auto keyType = lua_type(L, -2);
			if (keyType == LUA_TSTRING || keyType == LUA_TNUMBER) {
				lua_pushvalue(L, -2);
				const auto key = QString::fromUtf8(lua_tostring(L, -1));
				lua_pop(L, 1);
				result.insert(key, ToJson(L, -1, depth + 1));
			}
			lua_pop(L, 1);
		}
		return result;
	}
	}
	return QJsonValue();
}

void PushJson(lua_State *L, const QJsonValue &value, int depth) {
	if (depth > kMaxJsonDepth || !lua_checkstack(L, 4)) {
		lua_pushnil(L);
		return;
	}
	switch (value.type()) {
	case QJsonValue::Bool: lua_pushboolean(L, value.toBool()); return;
	case QJsonValue::Double: {
		const auto number = value.toDouble();
		const auto integer = qint64(number);
		if (double(integer) == number && std::abs(number) < 9e15) {
			lua_pushinteger(L, lua_Integer(integer));
		} else {
			lua_pushnumber(L, number);
		}
	} return;
	case QJsonValue::String: PushQString(L, value.toString()); return;
	case QJsonValue::Array: {
		const auto array = value.toArray();
		lua_createtable(L, int(array.size()), 0);
		auto i = lua_Integer(0);
		for (const auto &element : array) {
			PushJson(L, element, depth + 1);
			lua_rawseti(L, -2, ++i);
		}
	} return;
	case QJsonValue::Object: {
		const auto object = value.toObject();
		lua_createtable(L, 0, int(object.size()));
		for (auto i = object.begin(); i != object.end(); ++i) {
			PushJson(L, i.value(), depth + 1);
			lua_setfield(L, -2, i.key().toUtf8().constData());
		}
	} return;
	default: lua_pushnil(L); return;
	}
}

// --- theme ---

[[nodiscard]] std::optional<QColor> ParseColor(const QString &text) {
	auto value = text.trimmed();
	if (!value.startsWith('#')) {
		return std::nullopt;
	}
	value = value.mid(1);
	if (value.size() != 6 && value.size() != 8) {
		return std::nullopt;
	}
	auto ok = false;
	const auto number = value.toUInt(&ok, 16);
	if (!ok) {
		return std::nullopt;
	}
	return (value.size() == 6)
		? QColor((number >> 16) & 0xFF, (number >> 8) & 0xFF, number & 0xFF)
		: QColor(
			(number >> 24) & 0xFF,
			(number >> 16) & 0xFF,
			(number >> 8) & 0xFF,
			number & 0xFF);
}

[[nodiscard]] QString ColorText(const QColor &color) {
	auto result = u"#%1%2%3"_q
		.arg(color.red(), 2, 16, QChar('0'))
		.arg(color.green(), 2, 16, QChar('0'))
		.arg(color.blue(), 2, 16, QChar('0'));
	if (color.alpha() != 255) {
		result += u"%1"_q.arg(color.alpha(), 2, 16, QChar('0'));
	}
	return result;
}

[[nodiscard]] std::optional<QColor> PaletteColor(const QString &name) {
	const auto latin = name.toLatin1();
	const auto index = style::internal::GetPaletteIndex(
		QLatin1String(latin.constData(), latin.size()));
	if (index < 0) {
		return std::nullopt;
	}
	return style::main_palette::get()->colorAtIndex(index)->c;
}

void SetPaletteColor(const QString &name, const QColor &color) {
	const auto latin = name.toLatin1();
	style::main_palette::setColor(
		QLatin1String(latin.constData(), latin.size()),
		uchar(color.red()),
		uchar(color.green()),
		uchar(color.blue()),
		uchar(color.alpha()));
}

void ApplyColorsOverFreshPalette() {
	auto &data = Data();
	data.originalColors.clear();
	for (const auto &plugin : data.list) {
		if (!Runnable(plugin.get())) {
			continue;
		}
		for (const auto &[name, color] : plugin->colors) {
			if (!data.originalColors.contains(name)) {
				if (const auto original = PaletteColor(name)) {
					data.originalColors.emplace(name, *original);
				} else {
					continue;
				}
			}
			SetPaletteColor(name, color);
		}
	}
}

// Puts back the theme colours and applies what plugins want now.
void RefreshColors() {
	auto &data = Data();
	for (const auto &[name, color] : data.originalColors) {
		SetPaletteColor(name, color);
	}
	ApplyColorsOverFreshPalette();
	if (!data.paletteNotifyQueued) {
		data.paletteNotifyQueued = true;
		crl::on_main([] {
			Data().paletteNotifyQueued = false;
			style::NotifyPaletteChanged();
		});
	}
}

// --- the "nano" table ---

int ApiCommand(lua_State *L) {
	const auto plugin = Self(L);
	const auto name = ToQString(L, 1).trimmed().toLower();
	luaL_checktype(L, 2, LUA_TFUNCTION);
	if (name.isEmpty() || name.contains(' ')) {
		return luaL_error(L, "bad command name");
	}
	lua_pushvalue(L, 2);
	plugin->commands[name] = luaL_ref(L, LUA_REGISTRYINDEX);
	return 0;
}

int AddHandler(lua_State *L, std::vector<int> &to) {
	luaL_checktype(L, 1, LUA_TFUNCTION);
	lua_pushvalue(L, 1);
	to.push_back(luaL_ref(L, LUA_REGISTRYINDEX));
	return 0;
}

int ApiOnSend(lua_State *L) {
	return AddHandler(L, Self(L)->onSend);
}

int ApiOnMessage(lua_State *L) {
	return AddHandler(L, Self(L)->onMessage);
}

int ApiOnUnload(lua_State *L) {
	return AddHandler(L, Self(L)->onUnload);
}

int ApiToast(lua_State *L) {
	const auto plugin = Self(L);
	const auto text = ToQString(L, 1).left(kMaxTextSize);
	if (plugin->info.enabled) {
		crl::on_main([=] { Toast(text); });
	}
	return 0;
}

int ApiLog(lua_State *L) {
	const auto plugin = Self(L);
	auto parts = QStringList();
	for (auto i = 1, count = lua_gettop(L); i <= count; ++i) {
		parts.push_back(QString::fromUtf8(luaL_tolstring(L, i, nullptr)));
		lua_pop(L, 1);
	}
	LOG(("nanoGram Plugin %1: %2").arg(plugin->info.id, parts.join(' ')));
	return 0;
}

// Checks shared by nano.send / nano.reply.
[[nodiscard]] PeerData *SendTarget(
		lua_State *L,
		not_null<Plugin*> plugin,
		lua_Integer id) {
	const auto now = crl::now();
	if (!plugin->info.enabled) {
		luaL_error(L, "the plugin is disabled");
	} else if (plugin->lastSend && now - plugin->lastSend < kSendInterval) {
		luaL_error(L, "messages can be sent once in 1.5 seconds");
	}
	const auto session = ActiveSession();
	const auto peerId = ParsePeerId(id);
	const auto peer = (session && peerId)
		? session->data().peerLoaded(peerId)
		: nullptr;
	if (!peer) {
		luaL_error(L, "unknown chat id");
	}
	plugin->lastSend = now;
	return peer;
}

void SendText(
		not_null<PeerData*> peer,
		const QString &text,
		MsgId replyTo) {
	const auto session = &peer->session();
	const auto weak = base::make_weak(session);
	const auto peerId = peer->id;
	crl::on_main([=] {
		const auto strong = weak.get();
		if (!strong) {
			return;
		}
		auto message = Api::MessageToSend(
			Api::SendAction(strong->data().history(peerId)));
		if (replyTo) {
			message.action.replyTo = FullReplyTo{
				.messageId = FullMsgId(peerId, replyTo),
			};
		}
		message.textWithTags = TextWithTags{ text };
		auto &data = Data();
		data.sendingFromPlugin = true;
		strong->api().sendMessage(std::move(message));
		data.sendingFromPlugin = false;
	});
}

int ApiSend(lua_State *L) {
	const auto plugin = Self(L);
	const auto id = luaL_checkinteger(L, 1);
	luaL_checkstring(L, 2);
	if (QString::fromUtf8(lua_tostring(L, 2)).trimmed().isEmpty()) {
		return luaL_error(L, "empty message");
	}
	const auto peer = SendTarget(L, plugin, id);
	SendText(peer, ToQString(L, 2).left(kMaxTextSize), MsgId());
	return 0;
}

int ApiReply(lua_State *L) {
	const auto plugin = Self(L);
	const auto id = luaL_checkinteger(L, 1);
	const auto msgId = luaL_checkinteger(L, 2);
	luaL_checkstring(L, 3);
	if (QString::fromUtf8(lua_tostring(L, 3)).trimmed().isEmpty()) {
		return luaL_error(L, "empty message");
	}
	const auto peer = SendTarget(L, plugin, id);
	SendText(peer, ToQString(L, 3).left(kMaxTextSize), MsgId(msgId));
	return 0;
}

[[nodiscard]] HistoryItem *FindMessage(lua_Integer chat, lua_Integer id) {
	const auto session = ActiveSession();
	const auto peerId = ParsePeerId(chat);
	return (session && peerId)
		? session->data().message(peerId, MsgId(id))
		: nullptr;
}

int ApiEdit(lua_State *L) {
	const auto plugin = Self(L);
	const auto chat = luaL_checkinteger(L, 1);
	const auto id = luaL_checkinteger(L, 2);
	luaL_checkstring(L, 3);
	const auto item = FindMessage(chat, id);
	if (!plugin->info.enabled) {
		return luaL_error(L, "the plugin is disabled");
	} else if (!item) {
		return luaL_error(L, "message not found");
	} else if (!item->allowsEdit(base::unixtime::now())) {
		return luaL_error(L, "this message can't be edited");
	}
	const auto text = ToQString(L, 3).left(kMaxTextSize);
	const auto fullId = item->fullId();
	const auto weak = base::make_weak(&item->history()->session());
	crl::on_main([=] {
		const auto strong = weak.get();
		const auto item = strong ? strong->data().message(fullId) : nullptr;
		if (!item) {
			return;
		}
		Api::EditTextMessage(
			item,
			TextWithEntities{ text },
			Data::WebPageDraft(),
			Api::SendOptions(),
			[](mtpRequestId) {},
			[](const QString &, mtpRequestId) {},
			false);
	});
	return 0;
}

int ApiDelete(lua_State *L) {
	const auto plugin = Self(L);
	const auto chat = luaL_checkinteger(L, 1);
	const auto id = luaL_checkinteger(L, 2);
	const auto revoke = lua_isnoneornil(L, 3) || lua_toboolean(L, 3);
	const auto item = FindMessage(chat, id);
	if (!plugin->info.enabled) {
		return luaL_error(L, "the plugin is disabled");
	} else if (!item) {
		return luaL_error(L, "message not found");
	} else if (!item->canDelete()) {
		return luaL_error(L, "this message can't be deleted");
	}
	const auto fullId = item->fullId();
	const auto weak = base::make_weak(&item->history()->session());
	crl::on_main([=] {
		if (const auto strong = weak.get()) {
			strong->data().histories().deleteMessages({ fullId }, revoke);
			strong->data().sendHistoryChangeNotifications();
		}
	});
	return 0;
}

int ApiCopy(lua_State *L) {
	const auto text = ToQString(L, 1);
	if (Self(L)->info.enabled) {
		QGuiApplication::clipboard()->setText(text);
	}
	return 0;
}

int ApiOpen(lua_State *L) {
	const auto url = ToQString(L, 1).trimmed();
	const auto scheme = QUrl(url).scheme().toLower();
	if (scheme != u"https"_q && scheme != u"http"_q && scheme != u"tg"_q) {
		return luaL_error(L, "only http, https and tg links can be opened");
	}
	if (Self(L)->info.enabled) {
		crl::on_main([=] { UrlClickHandler::Open(url); });
	}
	return 0;
}

int ApiChat(lua_State *L) {
	const auto window = Core::App().activeWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	const auto peer = controller
		? controller->activeChatCurrent().peer()
		: nullptr;
	if (peer) {
		PushPeer(L, peer);
	} else {
		lua_pushnil(L);
	}
	return 1;
}

int ApiMe(lua_State *L) {
	if (const auto session = ActiveSession()) {
		PushPeer(L, session->user());
	} else {
		lua_pushnil(L);
	}
	return 1;
}

int ApiAlert(lua_State *L) {
	const auto plugin = Self(L);
	const auto title = ToQString(L, 1).left(256);
	const auto text = lua_isnoneornil(L, 2)
		? QString()
		: ToQString(L, 2).left(kMaxTextSize);
	auto buttons = QStringList();
	auto callback = 3;
	if (lua_istable(L, 3)) {
		for (auto i = 1; i <= 3; ++i) {
			lua_rawgeti(L, 3, i);
			if (lua_isstring(L, -1)) {
				buttons.push_back(QString::fromUtf8(lua_tostring(L, -1)).left(64));
			}
			lua_pop(L, 1);
		}
		callback = 4;
	}
	if (buttons.isEmpty()) {
		buttons.push_back(u"OK"_q);
	}
	auto ref = LUA_NOREF;
	if (lua_isfunction(L, callback)) {
		lua_pushvalue(L, callback);
		ref = luaL_ref(L, LUA_REGISTRYINDEX);
	}
	const auto window = Core::App().activeWindow();
	if (!plugin->info.enabled || !window) {
		luaL_unref(L, LUA_REGISTRYINDEX, ref);
		return 0;
	}
	const auto alive = Alive(plugin->alive);
	const auto answer = [=](int index) {
		if (!alive.lock() || ref == LUA_NOREF) {
			return;
		}
		const auto L = plugin->state;
		lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
		luaL_unref(L, LUA_REGISTRYINDEX, ref);
		if (!Runnable(plugin) || index < 0) {
			lua_pop(L, 1);
			return;
		}
		lua_pushinteger(L, index);
		CallSoft(plugin, 1, 0, u"alert"_q);
	};
	crl::on_main([=] {
		window->show(Box([=](not_null<Ui::GenericBox*> box) {
			const auto answered = box->lifetime().make_state<bool>(false);
			box->setTitle(rpl::single(title));
			if (!text.isEmpty()) {
				box->addRow(object_ptr<Ui::FlatLabel>(
					box,
					rpl::single(text),
					st::boxLabel));
			}
			for (auto i = 0; i != int(buttons.size()); ++i) {
				box->addButton(rpl::single(buttons[i]), [=] {
					*answered = true;
					box->closeBox();
					answer(i + 1);
				});
			}
			box->boxClosing() | rpl::on_next([=] {
				if (!*answered) {
					*answered = true;
					answer(0);
				}
			}, box->lifetime());
		}));
	});
	return 0;
}

int StartTimer(lua_State *L, bool repeat) {
	const auto plugin = Self(L);
	const auto ms = crl::time(luaL_checkinteger(L, 1));
	luaL_checktype(L, 2, LUA_TFUNCTION);
	if (int(plugin->timers.size()) >= kMaxTimers) {
		return luaL_error(L, "too many timers");
	}
	const auto timeout = std::max(ms, repeat ? kMinInterval : kMinTimeout);
	lua_pushvalue(L, 2);
	const auto id = plugin->nextTimer++;
	auto &timer = plugin->timers[id];
	timer.ref = luaL_ref(L, LUA_REGISTRYINDEX);
	timer.repeat = repeat;
	const auto alive = Alive(plugin->alive);
	timer.timer = std::make_unique<base::Timer>([=] {
		if (!alive.lock()) {
			return;
		}
		const auto i = plugin->timers.find(id);
		if (i == end(plugin->timers)) {
			return;
		}
		const auto L = plugin->state;
		const auto ref = i->second.ref;
		const auto once = !i->second.repeat;
		auto ok = true;
		if (Runnable(plugin)) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
			ok = CallSoft(plugin, 0, 0, u"timer"_q);
		}
		if (once || !ok) {
			// the timer can't be destroyed from its own callback
			crl::on_main([=] {
				if (!alive.lock()) {
					return;
				}
				const auto i = plugin->timers.find(id);
				if (i != end(plugin->timers)) {
					luaL_unref(plugin->state, LUA_REGISTRYINDEX, i->second.ref);
					plugin->timers.erase(i);
				}
			});
			if (!once) {
				plugin->timers[id].timer->cancel();
			}
		}
	});
	if (repeat) {
		timer.timer->callEach(timeout);
	} else {
		timer.timer->callOnce(timeout);
	}
	lua_pushinteger(L, id);
	return 1;
}

int ApiTimer(lua_State *L) {
	return StartTimer(L, false);
}

int ApiEvery(lua_State *L) {
	return StartTimer(L, true);
}

int ApiCancel(lua_State *L) {
	const auto plugin = Self(L);
	const auto id = int(luaL_checkinteger(L, 1));
	const auto i = plugin->timers.find(id);
	if (i != end(plugin->timers)) {
		i->second.timer->cancel();
		const auto alive = Alive(plugin->alive);
		crl::on_main([=] {
			if (!alive.lock()) {
				return;
			}
			const auto i = plugin->timers.find(id);
			if (i != end(plugin->timers)) {
				luaL_unref(plugin->state, LUA_REGISTRYINDEX, i->second.ref);
				plugin->timers.erase(i);
			}
		});
	}
	return 0;
}

int ApiMenuMessage(lua_State *L) {
	const auto plugin = Self(L);
	const auto title = ToQString(L, 1).left(64);
	luaL_checktype(L, 2, LUA_TFUNCTION);
	lua_pushvalue(L, 2);
	plugin->messageMenu.push_back({ title, luaL_ref(L, LUA_REGISTRYINDEX) });
	return 0;
}

int SetThemeColor(lua_State *L, not_null<Plugin*> plugin, int key, int value) {
	const auto name = QString::fromUtf8(luaL_checkstring(L, key));
	const auto text = QString::fromUtf8(luaL_checkstring(L, value));
	const auto color = ParseColor(text);
	if (!color) {
		return luaL_error(L, "bad colour, use #rrggbb or #rrggbbaa");
	} else if (!PaletteColor(name)) {
		return luaL_error(L, "unknown colour name");
	}
	plugin->colors[name] = *color;
	return 0;
}

int ApiThemeSet(lua_State *L) {
	const auto plugin = Self(L);
	if (lua_istable(L, 1)) {
		lua_pushnil(L);
		while (lua_next(L, 1)) {
			SetThemeColor(L, plugin, -2, -1);
			lua_pop(L, 1);
		}
	} else {
		SetThemeColor(L, plugin, 1, 2);
	}
	if (Runnable(plugin)) {
		RefreshColors();
	}
	return 0;
}

int ApiThemeGet(lua_State *L) {
	const auto color = PaletteColor(QString::fromUtf8(luaL_checkstring(L, 1)));
	if (color) {
		PushQString(L, ColorText(*color));
	} else {
		lua_pushnil(L);
	}
	return 1;
}

int ApiThemeReset(lua_State *L) {
	const auto plugin = Self(L);
	if (lua_isnoneornil(L, 1)) {
		plugin->colors.clear();
	} else {
		plugin->colors.remove(QString::fromUtf8(luaL_checkstring(L, 1)));
	}
	RefreshColors();
	return 0;
}

int ApiThemeDark(lua_State *L) {
	lua_pushboolean(L, st::windowBg->c.lightness() < 128);
	return 1;
}

int ApiThemeAccent(lua_State *L) {
	PushQString(L, ColorText(st::windowBgActive->c));
	return 1;
}

[[nodiscard]] QNetworkAccessManager *Network() {
	auto &data = Data();
	if (!data.network) {
		data.network = std::make_unique<QNetworkAccessManager>();
	}
	return data.network.get();
}

int Request(lua_State *L, bool post) {
	const auto plugin = Self(L);
	const auto callback = post ? 3 : 2;
	luaL_checkstring(L, 1);
	auto body = QByteArray();
	if (post) {
		auto size = size_t();
		const auto data = luaL_checklstring(L, 2, &size);
		body = QByteArray(data, int(std::min(size, size_t(kMaxResponse))));
	}
	luaL_checktype(L, callback, LUA_TFUNCTION);
	if (!plugin->info.permissions.contains(u"network"_q)) {
		return luaL_error(L, "add \"network\" to plugin.permissions");
	} else if (!plugin->info.networkAllowed) {
		return luaL_error(L, "internet access is off in the plugin settings");
	} else if (!plugin->info.enabled) {
		return luaL_error(L, "the plugin is disabled");
	} else if (plugin->requests >= kMaxRequests) {
		return luaL_error(L, "too many requests at once");
	}
	const auto url = QUrl(QString::fromUtf8(lua_tostring(L, 1)));
	const auto scheme = url.scheme().toLower();
	if (scheme != u"https"_q && scheme != u"http"_q) {
		return luaL_error(L, "only http and https are allowed");
	}
	const auto type = (post && lua_isstring(L, 4))
		? QString::fromUtf8(lua_tostring(L, 4))
		: u"application/json"_q;
	lua_pushvalue(L, callback);
	const auto ref = luaL_ref(L, LUA_REGISTRYINDEX);

	auto request = QNetworkRequest(url);
	request.setTransferTimeout(kRequestTimeout);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"nanoGram/"_q + QString::fromLatin1(AppVersionStr));
	if (post) {
		request.setHeader(QNetworkRequest::ContentTypeHeader, type);
	}
	const auto reply = post
		? Network()->post(request, body)
		: Network()->get(request);
	++plugin->requests;
	const auto alive = Alive(plugin->alive);
	QObject::connect(reply, &QNetworkReply::downloadProgress, [=](
			qint64 received,
			qint64) {
		if (received > kMaxResponse) {
			reply->abort();
		}
	});
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		reply->deleteLater();
		if (!alive.lock()) {
			return;
		}
		--plugin->requests;
		const auto L = plugin->state;
		lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
		luaL_unref(L, LUA_REGISTRYINDEX, ref);
		if (!Runnable(plugin)) {
			lua_pop(L, 1);
			return;
		}
		const auto status = reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const auto data = reply->readAll().left(kMaxResponse);
		lua_pushboolean(L, reply->error() == QNetworkReply::NoError);
		lua_pushinteger(L, status);
		lua_pushlstring(L, data.constData(), data.size());
		CallSoft(plugin, 3, 0, u"http"_q);
	});
	return 0;
}

int ApiHttpGet(lua_State *L) {
	return Request(L, false);
}

int ApiHttpPost(lua_State *L) {
	return Request(L, true);
}

int ApiJsonEncode(lua_State *L) {
	luaL_checkany(L, 1);
	const auto value = ToJson(L, 1, 0);
	const auto bytes = value.isObject()
		? QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact)
		: value.isArray()
		? QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
		: QJsonDocument(QJsonArray{ value }).toJson(QJsonDocument::Compact)
			.mid(1).chopped(1);
	lua_pushlstring(L, bytes.constData(), bytes.size());
	return 1;
}

int ApiJsonDecode(lua_State *L) {
	auto size = size_t();
	const auto data = luaL_checklstring(L, 1, &size);
	auto error = QJsonParseError();
	const auto wrapped = QByteArray("[") + QByteArray(data, int(size)) + ']';
	const auto document = QJsonDocument::fromJson(wrapped, &error);
	if (error.error != QJsonParseError::NoError || !document.isArray()) {
		lua_pushnil(L);
		return 1;
	}
	PushJson(L, document.array().at(0), 0);
	return 1;
}

int ApiStorageGet(lua_State *L) {
	const auto plugin = Self(L);
	const auto value = plugin->storage.value(ToQString(L, 1));
	if (value.isString()) {
		PushQString(L, value.toString());
	} else {
		lua_pushnil(L);
	}
	return 1;
}

int ApiStorageSet(lua_State *L) {
	const auto plugin = Self(L);
	const auto key = ToQString(L, 1);
	if (lua_isnoneornil(L, 2)) {
		plugin->storage.remove(key);
	} else {
		plugin->storage.insert(key, ToQString(L, 2));
		if (QJsonDocument(plugin->storage).toJson().size() > kMaxStorageSize) {
			plugin->storage.remove(key);
			return luaL_error(L, "plugin storage is full (256 KB)");
		}
	}
	SaveStorage(plugin);
	return 0;
}

[[nodiscard]] QString SettingKey(const QString &key) {
	return u"setting:"_q + key;
}

[[nodiscard]] const PluginSetting *FindSetting(
		not_null<const Plugin*> plugin,
		const QString &key) {
	for (const auto &setting : plugin->info.settings) {
		if (!setting.key.isEmpty() && setting.key == key) {
			return &setting;
		}
	}
	return nullptr;
}

[[nodiscard]] QString SettingValue(
		not_null<const Plugin*> plugin,
		const QString &key) {
	const auto value = plugin->storage.value(SettingKey(key));
	if (value.isString()) {
		return value.toString();
	}
	const auto setting = FindSetting(plugin, key);
	return setting ? setting->defaultValue : QString();
}

void PushSettingValue(
		lua_State *L,
		not_null<const Plugin*> plugin,
		const QString &key) {
	const auto setting = FindSetting(plugin, key);
	const auto value = SettingValue(plugin, key);
	if (!setting) {
		if (plugin->storage.contains(SettingKey(key))) {
			PushQString(L, value);
		} else {
			lua_pushnil(L);
		}
	} else if (setting->type == PluginSetting::Type::Switch) {
		lua_pushboolean(L, value == u"1"_q);
	} else if (setting->type == PluginSetting::Type::Choice) {
		lua_pushinteger(L, std::max(value.toInt(), 1));
	} else {
		PushQString(L, value);
	}
}

int ApiSettingsGet(lua_State *L) {
	const auto plugin = Self(L);
	PushSettingValue(L, plugin, ToQString(L, 1));
	return 1;
}

int ApiSettingsSet(lua_State *L) {
	const auto plugin = Self(L);
	const auto key = ToQString(L, 1);
	const auto value = lua_isboolean(L, 2)
		? QString(lua_toboolean(L, 2) ? u"1"_q : u"0"_q)
		: ToQString(L, 2).left(kMaxTextSize);
	plugin->storage.insert(SettingKey(key), value);
	SaveStorage(plugin);
	Data().changes.fire({});
	return 0;
}

int ApiTime(lua_State *L) {
	lua_pushinteger(L, lua_Integer(base::unixtime::now()));
	return 1;
}

int ApiLang(lua_State *L) {
	PushQString(L, Lang::Id());
	return 1;
}

void RegisterApi(not_null<Plugin*> plugin) {
	const auto L = plugin->state;
	const auto add = [&](const char *name, lua_CFunction function) {
		lua_pushlightuserdata(L, plugin.get());
		lua_pushcclosure(L, function, 1);
		lua_setfield(L, -2, name);
	};
	lua_newtable(L);
	add("command", ApiCommand);
	add("on_send", ApiOnSend);
	add("on_message", ApiOnMessage);
	add("on_unload", ApiOnUnload);
	add("toast", ApiToast);
	add("alert", ApiAlert);
	add("log", ApiLog);
	add("send", ApiSend);
	add("reply", ApiReply);
	add("edit", ApiEdit);
	add("delete", ApiDelete);
	add("copy", ApiCopy);
	add("open", ApiOpen);
	add("chat", ApiChat);
	add("me", ApiMe);
	add("timer", ApiTimer);
	add("every", ApiEvery);
	add("cancel", ApiCancel);
	add("time", ApiTime);
	add("lang", ApiLang);
	lua_pushstring(L, AppVersionStr);
	lua_setfield(L, -2, "version");

	lua_newtable(L);
	add("get", ApiStorageGet);
	add("set", ApiStorageSet);
	lua_setfield(L, -2, "storage");

	lua_newtable(L);
	add("get", ApiSettingsGet);
	add("set", ApiSettingsSet);
	lua_setfield(L, -2, "settings");

	lua_newtable(L);
	add("message", ApiMenuMessage);
	lua_setfield(L, -2, "menu");

	lua_newtable(L);
	add("set", ApiThemeSet);
	add("get", ApiThemeGet);
	add("reset", ApiThemeReset);
	add("dark", ApiThemeDark);
	add("accent", ApiThemeAccent);
	lua_setfield(L, -2, "theme");

	lua_newtable(L);
	add("get", ApiHttpGet);
	add("post", ApiHttpPost);
	lua_setfield(L, -2, "http");

	lua_newtable(L);
	add("encode", ApiJsonEncode);
	add("decode", ApiJsonDecode);
	lua_setfield(L, -2, "json");

	lua_setglobal(L, "nano");

	// print goes to the log as well.
	lua_pushlightuserdata(L, plugin.get());
	lua_pushcclosure(L, ApiLog, 1);
	lua_setglobal(L, "print");
}

void OpenSafeLibraries(lua_State *L) {
	static const luaL_Reg libraries[] = {
		{ LUA_GNAME, luaopen_base },
		{ LUA_COLIBNAME, luaopen_coroutine },
		{ LUA_TABLIBNAME, luaopen_table },
		{ LUA_STRLIBNAME, luaopen_string },
		{ LUA_MATHLIBNAME, luaopen_math },
		{ LUA_UTF8LIBNAME, luaopen_utf8 },
		{ nullptr, nullptr },
	};
	for (auto library = libraries; library->func; ++library) {
		luaL_requiref(L, library->name, library->func, 1);
		lua_pop(L, 1);
	}
	// No files, no loading of other code, no bytecode.
	for (const auto name : { "dofile", "loadfile", "load", "collectgarbage" }) {
		lua_pushnil(L);
		lua_setglobal(L, name);
	}
	lua_getglobal(L, LUA_STRLIBNAME);
	lua_pushnil(L);
	lua_setfield(L, -2, "dump");
	lua_pop(L, 1);
}

[[nodiscard]] QString FieldString(lua_State *L, const char *name, int limit = 256) {
	lua_getfield(L, -1, name);
	const auto result = lua_isstring(L, -1)
		? QString::fromUtf8(lua_tostring(L, -1)).left(limit)
		: QString();
	lua_pop(L, 1);
	return result;
}

[[nodiscard]] QStringList FieldStrings(lua_State *L, const char *name) {
	auto result = QStringList();
	lua_getfield(L, -1, name);
	if (lua_istable(L, -1)) {
		const auto count = std::min(int(lua_rawlen(L, -1)), 32);
		for (auto i = 1; i <= count; ++i) {
			lua_rawgeti(L, -1, i);
			if (lua_isstring(L, -1)) {
				result.push_back(QString::fromUtf8(lua_tostring(L, -1)).left(128));
			}
			lua_pop(L, 1);
		}
	}
	lua_pop(L, 1);
	return result;
}

[[nodiscard]] int FieldFunction(lua_State *L, const char *name) {
	lua_getfield(L, -1, name);
	if (lua_isfunction(L, -1)) {
		return luaL_ref(L, LUA_REGISTRYINDEX);
	}
	lua_pop(L, 1);
	return LUA_NOREF;
}

// Reads plugin.settings, the table on the top of the stack is "plugin".
void ReadSettings(not_null<Plugin*> plugin) {
	const auto L = plugin->state;
	lua_getfield(L, -1, "settings");
	if (!lua_istable(L, -1)) {
		lua_pop(L, 1);
		return;
	}
	const auto count = std::min(int(lua_rawlen(L, -1)), 64);
	for (auto i = 1; i <= count; ++i) {
		lua_rawgeti(L, -1, i);
		if (!lua_istable(L, -1)) {
			lua_pop(L, 1);
			continue;
		}
		using Type = PluginSetting::Type;
		auto setting = PluginSetting();
		const auto type = FieldString(L, "type").toLower();
		setting.type = (type == u"header"_q)
			? Type::Header
			: (type == u"switch"_q)
			? Type::Switch
			: (type == u"input"_q)
			? Type::Input
			: (type == u"choice"_q || type == u"selector"_q)
			? Type::Choice
			: (type == u"button"_q)
			? Type::Button
			: Type::Text;
		setting.key = FieldString(L, "key", 64);
		setting.title = FieldString(L, "title");
		if (setting.title.isEmpty()) {
			setting.title = FieldString(L, "text", 1024);
		}
		setting.subtitle = FieldString(L, "subtitle", 512);
		setting.options = FieldStrings(L, "options");
		lua_getfield(L, -1, "default");
		if (lua_isboolean(L, -1)) {
			setting.defaultValue = lua_toboolean(L, -1) ? u"1"_q : u"0"_q;
		} else if (lua_isstring(L, -1)) {
			setting.defaultValue = QString::fromUtf8(lua_tostring(L, -1)).left(kMaxTextSize);
		}
		lua_pop(L, 1);
		if (setting.type == Type::Switch && setting.defaultValue.isEmpty()) {
			setting.defaultValue = u"0"_q;
		} else if (setting.type == Type::Choice && setting.defaultValue.isEmpty()) {
			setting.defaultValue = u"1"_q;
		}
		auto ref = FieldFunction(L, "on_click");
		if (ref == LUA_NOREF) {
			ref = FieldFunction(L, "on_change");
		}
		plugin->info.settings.push_back(std::move(setting));
		plugin->settingRefs.push_back(ref);
		lua_pop(L, 1);
	}
	lua_pop(L, 1);
}

// Reads the global "plugin" table, returns the icon file name if there is one.
[[nodiscard]] QString ReadMetadata(not_null<Plugin*> plugin) {
	const auto L = plugin->state;
	auto result = QString();
	lua_getglobal(L, "plugin");
	if (lua_istable(L, -1)) {
		const auto id = FieldString(L, "id", 64);
		if (!id.isEmpty() && !id.contains('/') && !id.contains('\\')) {
			plugin->info.id = id;
		}
		const auto name = FieldString(L, "name");
		if (!name.isEmpty()) {
			plugin->info.name = name;
		}
		plugin->info.description = FieldString(L, "description", 1024);
		plugin->info.version = FieldString(L, "version", 32);
		plugin->info.author = FieldString(L, "author");
		plugin->info.permissions = FieldStrings(L, "permissions");
		const auto icon = FieldString(L, "icon", 128);
		const auto lower = icon.toLower();
		if (lower.endsWith(u".png"_q)
			|| lower.endsWith(u".jpg"_q)
			|| lower.endsWith(u".jpeg"_q)
			|| lower.endsWith(u".webp"_q)) {
			if (!icon.contains('/') && !icon.contains('\\')) {
				result = icon;
			}
		} else {
			plugin->info.icon = icon.left(16);
		}
		ReadSettings(plugin);
	}
	lua_pop(L, 1);
	return result;
}

int DummyReturnSelf(lua_State *L) {
	lua_getglobal(L, "nano");
	return 1;
}

int DummyReturnEmpty(lua_State *L) {
	lua_pushliteral(L, "");
	return 1;
}

int DummyReturnZero(lua_State *L) {
	lua_pushinteger(L, 0);
	return 1;
}

int DummyReturnNothing(lua_State *L) {
	return 0;
}

// "nano" for InspectPlugin: any field, call or operation gives a harmless
// value, so the code gets to its "plugin" table without reaching anything.
void RegisterDummyApi(lua_State *L) {
	lua_newtable(L);
	lua_newtable(L);
	const auto add = [&](const char *name, lua_CFunction function) {
		lua_pushcfunction(L, function);
		lua_setfield(L, -2, name);
	};
	add("__index", DummyReturnSelf);
	add("__call", DummyReturnSelf);
	add("__newindex", DummyReturnNothing);
	add("__concat", DummyReturnEmpty);
	add("__tostring", DummyReturnEmpty);
	add("__len", DummyReturnZero);
	for (const auto name : { "__add", "__sub", "__mul", "__div", "__mod", "__unm", "__idiv" }) {
		add(name, DummyReturnZero);
	}
	lua_setmetatable(L, -2);
	lua_setglobal(L, "nano");
	lua_pushcfunction(L, DummyReturnNothing);
	lua_setglobal(L, "print");
}

[[nodiscard]] QString SafeBaseName(const QString &fileName) {
	auto result = QString();
	for (const auto ch : QFileInfo(fileName).completeBaseName()) {
		result.append((ch.isLetterOrNumber()
			|| ch == '_'
			|| ch == '-'
			|| ch == ' ') ? ch : QChar('_'));
	}
	result = result.trimmed().left(64);
	return result.isEmpty() ? u"plugin"_q : result;
}

[[nodiscard]] std::unique_ptr<Plugin> Load(
		const QString &path,
		const QStringList &disabled,
		const QStringList &network) {
	auto result = std::make_unique<Plugin>();
	const auto plugin = result.get();
	const auto info = QFileInfo(path);
	const auto base = info.completeBaseName();
	plugin->info.file = path;
	plugin->info.id = base;
	plugin->info.name = base;
	plugin->info.enabled = !disabled.contains(base);

	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		plugin->info.error = u"can't read the file"_q;
		return result;
	}
	const auto code = file.read(1024 * 1024);

	plugin->state = lua_newstate(Allocate, plugin);
	if (!plugin->state) {
		plugin->info.error = u"out of memory"_q;
		return result;
	}
	const auto L = plugin->state;
	lua_sethook(L, TimeoutHook, LUA_MASKCOUNT, 10000);
	OpenSafeLibraries(L);
	RegisterApi(plugin);

	// The metadata is read before the code runs, so permissions
	// and the "enabled" state are known to the handlers it calls.
	const auto chunk = (u"@"_q + info.fileName()).toUtf8();
	if (luaL_loadbufferx(L, code.constData(), code.size(), chunk.constData(), "t")
		!= LUA_OK) {
		ReportError(plugin, u"syntax"_q);
		return result;
	}
	if (!Call(plugin, 0, 0, u"load"_q, kLoadTimeout)) {
		// It won't run, but its page should show who it is and what it has.
		const auto error = plugin->info.error;
		[[maybe_unused]] const auto icon = ReadMetadata(plugin);
		plugin->info.error = error;
		plugin->info.enabled = !disabled.contains(plugin->info.id);
		plugin->info.networkAllowed = network.contains(plugin->info.id);
		return result;
	}
	const auto icon = ReadMetadata(plugin);
	if (!icon.isEmpty()) {
		plugin->info.iconPath = info.absolutePath() + '/' + icon;
	}
	if (plugin->info.iconPath.isEmpty()) {
		const auto same = info.absolutePath() + '/' + base + u".png"_q;
		if (QFile::exists(same)) {
			plugin->info.iconPath = same;
		}
	}
	if (!plugin->info.iconPath.isEmpty()
		&& !QFile::exists(plugin->info.iconPath)) {
		plugin->info.iconPath = QString();
	}
	plugin->info.enabled = !disabled.contains(plugin->info.id);
	plugin->info.networkAllowed = network.contains(plugin->info.id);

	auto storage = QFile(StoragePath(plugin->info.id));
	if (storage.open(QIODevice::ReadOnly)) {
		plugin->storage = QJsonDocument::fromJson(storage.readAll()).object();
	}
	return result;
}

void Unload(not_null<Plugin*> plugin) {
	if (!plugin->state || !plugin->info.enabled) {
		return;
	}
	const auto L = plugin->state;
	for (const auto ref : plugin->onUnload) {
		lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
		[[maybe_unused]] const auto ok = Call(plugin, 0, 0, u"on_unload"_q);
	}
}

void HandleNewMessage(not_null<HistoryItem*> item) {
	if (item->isService() || !item->isRegular()) {
		return;
	}
	for (const auto &plugin : Data().list) {
		if (!Runnable(plugin.get())) {
			continue;
		}
		const auto L = plugin->state;
		for (const auto ref : plugin->onMessage) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
			PushMessage(L, item);
			if (!Call(plugin.get(), 1, 0, u"on_message"_q)) {
				break;
			}
		}
	}
}

void LoadAll() {
	auto &data = Data();
	for (const auto &plugin : data.list) {
		Unload(plugin.get());
	}
	data.list.clear();
	const auto folder = PluginsFolder();
	QDir().mkpath(folder);
	if (!QFile::exists(folder + u"README.txt"_q)) {
		auto readme = QFile(folder + u"README.txt"_q);
		if (readme.open(QIODevice::WriteOnly)) {
			readme.write(
				"nanoGram plugins: put .nano files (Lua code) here and reload them in\n"
				"Settings > nanoGram > Plugins.\n\n"
				"How to write one:\n"
				"https://nano.idelta.xyz/plugins\n");
		}
	}
	const auto disabled = ReadList(DisabledPath());
	const auto network = ReadList(NetworkPath());
	const auto files = QDir(folder).entryList(
		{ u"*.nano"_q },
		QDir::Files,
		QDir::Name);
	for (const auto &name : files) {
		data.list.push_back(Load(folder + name, disabled, network));
	}
	// Access is given by id, so nobody runs under an id used twice.
	auto counts = base::flat_map<QString, int>();
	for (const auto &plugin : data.list) {
		++counts[plugin->info.id];
	}
	for (const auto &plugin : data.list) {
		if (counts[plugin->info.id] > 1) {
			// Their pages and "Delete" have to tell them apart.
			plugin->info.id = QFileInfo(plugin->info.file).fileName();
			plugin->info.networkAllowed = false;
			plugin->info.error = Text(
				"есть другой плагин с таким же id, удали один из них",
				"another plugin has the same id, delete one of them");
		}
	}
	LOG(("nanoGram Plugins: %1 loaded").arg(data.list.size()));
	RefreshColors();
	data.changes.fire({});
}

[[nodiscard]] PluginInfo Snapshot(not_null<const Plugin*> plugin) {
	auto result = plugin->info;
	result.commands = int(plugin->commands.size());
	result.menuItems = int(plugin->messageMenu.size());
	result.themes = !plugin->colors.empty();
	return result;
}

} // namespace

QString PluginsFolder() {
	return cWorkingDir() + u"plugins/"_q;
}

void StartPlugins() {
	auto &data = Data();
	if (data.started) {
		return;
	}
	data.started = true;
	QDir().mkpath(PluginsFolder());

	// Safe mode starts nanoGram without running any plugin code:
	// asked for in the settings (once), with -safemode, or by itself
	// when the last start with plugins didn't get through.
	const auto requested = QFile::exists(SafeModeRequestPath());
	const auto argument = SafeModeArgument;
	const auto crashed = QFile::exists(CrashMarkerPath());
	QFile::remove(SafeModeRequestPath());
	if (requested || argument || crashed) {
		data.safeMode = true;
		data.safeReason = crashed
			? Text(
				"Прошлый запуск с плагинами не удался, поэтому они выключены.",
				"The last start with plugins failed, so they are off.")
			: Text(
				"Плагины не запущены.",
				"Plugins are not running.");
		QFile::remove(CrashMarkerPath());
		LOG(("nanoGram Plugins: safe mode (%1)").arg(crashed
			? "crash"
			: "requested"));
		data.changes.fire({});
		return;
	}
	{
		auto marker = QFile(CrashMarkerPath());
		if (marker.open(QIODevice::WriteOnly)) {
			marker.write("1");
		}
	}
	QObject::connect(
		QCoreApplication::instance(),
		&QCoreApplication::aboutToQuit,
		[] { QFile::remove(CrashMarkerPath()); });
	LoadAll();
	// Running for half a minute with plugins means they are fine.
	data.crashGuard = std::make_unique<base::Timer>([] {
		QFile::remove(CrashMarkerPath());
	});
	data.crashGuard->callOnce(30 * crl::time(1000));
	Core::App().domain().activeSessionValue(
	) | rpl::on_next([=](Main::Session *session) {
		auto &data = Data();
		data.sessionLifetime.destroy();
		if (!session) {
			return;
		}
		session->data().newItemAdded(
		) | rpl::on_next([](not_null<HistoryItem*> item) {
			HandleNewMessage(item);
		}, data.sessionLifetime);
	}, data.lifetime);
}

void ReloadPlugins() {
	if (!Data().safeMode) {
		LoadAll();
	}
}

void SetSafeModeArgument(bool safe) {
	SafeModeArgument = safe;
}

bool SafeMode() {
	return Data().safeMode;
}

QString SafeModeReason() {
	return Data().safeReason;
}

void RestartInSafeMode(bool safe) {
	const auto path = SafeModeRequestPath();
	if (safe) {
		auto file = QFile(path);
		if (file.open(QIODevice::WriteOnly)) {
			file.write("1");
		}
	} else {
		QFile::remove(path);
		QFile::remove(CrashMarkerPath());
	}
	Core::Restart();
}

std::vector<PluginInfo> Plugins() {
	auto result = std::vector<PluginInfo>();
	for (const auto &plugin : Data().list) {
		result.push_back(Snapshot(plugin.get()));
	}
	return result;
}

std::optional<PluginInfo> FindPlugin(const QString &id) {
	if (const auto plugin = FindById(id)) {
		return Snapshot(plugin);
	}
	return std::nullopt;
}

rpl::producer<> PluginsChanged() {
	return Data().changes.events();
}

void SetPluginEnabled(const QString &id, bool enabled) {
	auto disabled = ReadList(DisabledPath());
	disabled.removeAll(id);
	if (!enabled) {
		disabled.push_back(id);
	}
	WriteList(DisabledPath(), disabled);
	if (const auto plugin = FindById(id)) {
		if (!enabled) {
			Unload(plugin);
		}
		plugin->info.enabled = enabled;
	}
	RefreshColors();
	Data().changes.fire({});
}

void SetPluginNetworkAllowed(const QString &id, bool allowed) {
	auto list = ReadList(NetworkPath());
	list.removeAll(id);
	if (allowed) {
		list.push_back(id);
	}
	WriteList(NetworkPath(), list);
	if (const auto plugin = FindById(id)) {
		plugin->info.networkAllowed = allowed;
	}
	Data().changes.fire({});
}

void DeletePlugin(const QString &id) {
	const auto plugin = FindById(id);
	if (!plugin) {
		return;
	}
	Unload(plugin);
	QFile::remove(plugin->info.file);
	QFile::remove(StoragePath(id));
	SetPluginNetworkAllowed(id, false);
	auto disabled = ReadList(DisabledPath());
	disabled.removeAll(id);
	WriteList(DisabledPath(), disabled);
	LoadAll();
}

PluginInfo InspectPlugin(
		const QByteArray &code,
		const QString &fileName) {
	auto holder = std::make_unique<Plugin>();
	const auto plugin = holder.get();
	const auto base = SafeBaseName(fileName);
	plugin->info.id = base;
	plugin->info.name = base;
	plugin->state = lua_newstate(Allocate, plugin);
	if (!plugin->state) {
		plugin->info.error = u"out of memory"_q;
		return plugin->info;
	}
	const auto L = plugin->state;
	lua_sethook(L, TimeoutHook, LUA_MASKCOUNT, 10000);
	OpenSafeLibraries(L);
	RegisterDummyApi(L);
	const auto chunk = (u"@"_q + base).toUtf8();
	if (luaL_loadbufferx(L, code.constData(), code.size(), chunk.constData(), "t")
		!= LUA_OK) {
		ReportError(plugin, u"syntax"_q);
		return plugin->info;
	}
	const auto finished = Call(plugin, 0, 0, u"load"_q, kLoadTimeout);
	[[maybe_unused]] const auto icon = ReadMetadata(plugin);
	if (!finished && plugin->info.name != base) {
		// It stopped on the dummy "nano", but has already told about itself.
		plugin->info.error = QString();
	}
	return plugin->info;
}

QString InstallPlugin(
		const QByteArray &code,
		const QString &fileName,
		bool allowNetwork) {
	const auto folder = PluginsFolder();
	QDir().mkpath(folder);
	const auto base = SafeBaseName(fileName);
	const auto id = InspectPlugin(code, fileName).id;
	const auto named = (id != base);
	const auto existing = FindById(id);
	auto path = existing ? existing->info.file : (folder + base + u".nano"_q);
	for (auto i = 2; !existing && QFile::exists(path); ++i) {
		path = folder + base + u"_%1.nano"_q.arg(i);
	}
	const auto expected = named ? id : QFileInfo(path).completeBaseName();

	auto previous = QByteArray();
	if (existing) {
		auto old = QFile(path);
		if (old.open(QIODevice::ReadOnly)) {
			previous = old.readAll();
		}
	}
	const auto write = [&](const QByteArray &bytes) {
		auto file = QSaveFile(path);
		return file.open(QIODevice::WriteOnly)
			&& (file.write(bytes) == bytes.size())
			&& file.commit();
	};
	if (!write(code)) {
		return Text(
			"Не получилось сохранить плагин.",
			"Could not save the plugin.");
	}
	const auto setNetwork = [&](bool allowed) {
		auto network = ReadList(NetworkPath());
		network.removeAll(expected);
		if (allowed) {
			network.push_back(expected);
		}
		WriteList(NetworkPath(), network);
	};
	setNetwork(allowNetwork);
	auto disabled = ReadList(DisabledPath());
	disabled.removeAll(expected);
	WriteList(DisabledPath(), disabled);
	if (Data().safeMode) {
		return QString();
	}
	LoadAll();
	for (const auto &plugin : Data().list) {
		if (plugin->info.file != path) {
			continue;
		} else if (!plugin->info.error.isEmpty()
			&& (plugin->info.id == expected
				|| plugin->info.id == QFileInfo(path).completeBaseName())) {
			return Text(
				"Плагин установлен, но не запустился: ",
				"The plugin is installed, but didn't start: ")
				+ plugin->info.error;
		} else if (plugin->info.id == expected) {
			continue;
		}
		// Told one id in the preview and another one when it runs: it could
		// get the access given to some other plugin.
		if (previous.isEmpty()) {
			QFile::remove(path);
		} else {
			[[maybe_unused]] const auto restored = write(previous);
		}
		setNetwork(false);
		LoadAll();
		return Text(
			"Плагин выдаёт себя за другой, он не установлен.",
			"The plugin pretends to be another one, it was not installed.");
	}
	return QString();
}

QString PluginSettingValue(const QString &id, const QString &key) {
	const auto plugin = FindById(id);
	return plugin ? SettingValue(plugin, key) : QString();
}

void SetPluginSettingValue(
		const QString &id,
		const QString &key,
		const QString &value) {
	const auto plugin = FindById(id);
	if (!plugin) {
		return;
	}
	plugin->storage.insert(SettingKey(key), value.left(kMaxTextSize));
	SaveStorage(plugin);
	const auto &settings = plugin->info.settings;
	for (auto i = 0; i != int(settings.size()); ++i) {
		if (settings[i].key != key) {
			continue;
		}
		const auto ref = plugin->settingRefs[i];
		if (ref != LUA_NOREF && Runnable(plugin)) {
			const auto L = plugin->state;
			lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
			PushSettingValue(L, plugin, key);
			CallSoft(plugin, 1, 0, u"on_change"_q);
		}
		break;
	}
}

void PluginSettingClicked(const QString &id, int index) {
	const auto plugin = FindById(id);
	if (!plugin
		|| index < 0
		|| index >= int(plugin->settingRefs.size())
		|| plugin->settingRefs[index] == LUA_NOREF
		|| !Runnable(plugin)) {
		return;
	}
	const auto L = plugin->state;
	lua_rawgeti(L, LUA_REGISTRYINDEX, plugin->settingRefs[index]);
	CallSoft(plugin, 0, 0, u"on_click"_q);
}

bool ProcessOutgoing(not_null<PeerData*> peer, TextWithTags &text) {
	auto &data = Data();
	if (data.sendingFromPlugin || data.list.empty()) {
		return true;
	}
	const auto original = text.text;
	auto current = original;

	// ".command args" goes to the plugin that registered the command.
	if (current.startsWith('.') && current.size() > 1) {
		const auto space = current.indexOf(' ');
		const auto name = current.mid(1, (space < 0) ? -1 : (space - 1)).toLower();
		const auto args = (space < 0) ? QString() : current.mid(space + 1);
		for (const auto &plugin : data.list) {
			if (!Runnable(plugin.get())) {
				continue;
			}
			const auto i = plugin->commands.find(name);
			if (i == end(plugin->commands)) {
				continue;
			}
			const auto L = plugin->state;
			lua_rawgeti(L, LUA_REGISTRYINDEX, i->second);
			PushQString(L, args);
			PushPeer(L, peer);
			if (!CallSoft(plugin.get(), 2, 1, u".%1"_q.arg(name))) {
				return false;
			}
			const auto replaced = lua_isstring(L, -1)
				? QString::fromUtf8(lua_tostring(L, -1)).left(kMaxTextSize)
				: QString();
			lua_pop(L, 1);
			if (replaced.trimmed().isEmpty()) {
				return false; // the command did its job, nothing to send
			}
			current = replaced;
			break;
		}
	}

	for (const auto &plugin : data.list) {
		if (!Runnable(plugin.get())) {
			continue;
		}
		const auto L = plugin->state;
		for (const auto ref : plugin->onSend) {
			lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
			PushQString(L, current);
			PushPeer(L, peer);
			if (!Call(plugin.get(), 2, 1, u"on_send"_q)) {
				break;
			}
			if (lua_isboolean(L, -1) && !lua_toboolean(L, -1)) {
				lua_pop(L, 1);
				return false;
			} else if (lua_isstring(L, -1)) {
				current = QString::fromUtf8(lua_tostring(L, -1)).left(kMaxTextSize);
			}
			lua_pop(L, 1);
		}
	}
	if (current != original) {
		text = TextWithTags{ current };
	}
	return !current.trimmed().isEmpty();
}

void AddPluginMessageActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	if (item->isService() || !item->isRegular()) {
		return;
	}
	const auto fullId = item->fullId();
	const auto session = base::make_weak(&controller->session());
	for (const auto &plugin : Data().list) {
		if (!Runnable(plugin.get())) {
			continue;
		}
		const auto raw = plugin.get();
		const auto alive = Alive(plugin->alive);
		for (const auto &entry : plugin->messageMenu) {
			const auto ref = entry.ref;
			menu->addAction(entry.title, [=] {
				const auto strong = session.get();
				const auto item = strong ? strong->data().message(fullId) : nullptr;
				if (!alive.lock() || !item || !Runnable(raw)) {
					return;
				}
				const auto L = raw->state;
				lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
				PushMessage(L, item);
				CallSoft(raw, 1, 0, u"menu"_q);
			}, &st::menuIconCustomize);
		}
	}
}

void ApplyPluginColors() {
	ApplyColorsOverFreshPalette();
}

} // namespace Nano
