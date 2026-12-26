/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_demo.h"

#include "data/data_chat_filters.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_media_types.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mtproto/mtproto_dc_options.h"
#include "mtproto/mtp_instance.h"

namespace Nano {

void StartDemo(not_null<Main::Account*> account) {
	const auto path = qEnvironmentVariable("NANOGRAM_DEMO");
	if (path.isEmpty() || account->sessionExists()) {
		return;
	}
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		LOG(("nanoGram Demo: could not open the file."));
		return;
	}
	const auto bytes = file.readAll();
	auto from = reinterpret_cast<const mtpPrime*>(bytes.constData());
	const auto till = from + bytes.size() / sizeof(mtpPrime);

	auto lists = MTPmessages_Dialogs();
	auto messages = MTPmessages_Dialogs();
	if (!lists.read(from, till)
		|| !messages.read(from, till)
		|| from == till
		|| lists.type() != mtpc_messages_dialogs
		|| messages.type() != mtpc_messages_dialogs) {
		LOG(("nanoGram Demo: bad file."));
		return;
	}
	auto filters = QVector<MTPDialogFilter>();
	for (auto left = int(*from++); left > 0; --left) {
		auto filter = MTPDialogFilter();
		if (!filter.read(from, till)) {
			LOG(("nanoGram Demo: bad folders."));
			return;
		}
		filters.push_back(filter);
	}

	// A test server on this computer: "endpoints" file and its public key.
	const auto endpoints = qEnvironmentVariable("NANOGRAM_DEMO_ENDPOINTS");
	auto key = QFile(qEnvironmentVariable("NANOGRAM_DEMO_KEY"));
	if (!endpoints.isEmpty()) {
		auto &options = account->mtp().dcOptions();
		if (!key.open(QIODevice::ReadOnly)
			|| !options.replacePublicKey(key.readAll())
			|| !options.loadFromFile(endpoints)) {
			LOG(("nanoGram Demo: bad test server."));
			return;
		}
		account->mtp().restart();
	}

	const auto &data = lists.c_messages_dialogs();
	auto settings = std::make_unique<Main::SessionSettings>();
	settings->setDialogsFiltersEnabled(true);
	account->createSession(data.vusers().v.front(), std::move(settings));

	auto &owner = account->session().data();
	owner.chatsFilters().setPreloaded(filters, false);
	owner.processUsers(data.vusers());
	owner.processChats(data.vchats());
	owner.applyDialogs(nullptr, data.vmessages().v, data.vdialogs().v);
	owner.chatsListDone(nullptr);

	auto slices = base::flat_map<PeerId, QVector<MTPMessage>>();
	for (const auto &message : messages.c_messages_dialogs().vmessages().v) {
		slices[PeerFromMessage(message)].push_front(message);
	}
	for (const auto &[peerId, slice] : slices) {
		const auto history = owner.history(peerId);
		history->clear(History::ClearType::Unload);
		history->addOlderSlice(slice);
		history->addOlderSlice({});
		history->addNewerSlice({});
		for (const auto &message : slice) {
			// There is no network here, so files come from the "files" folder.
			const auto item = owner.message(peerId, IdFromMessage(message));
			const auto media = item ? item->media() : nullptr;
			const auto document = media ? media->document() : nullptr;
			if (!document || document->filename().isEmpty()) {
				continue;
			}
			auto local = QFile(QFileInfo(file.fileName()).absolutePath()
				+ u"/files/"_q
				+ document->filename());
			if (local.open(QIODevice::ReadOnly)) {
				static auto Keep = std::vector<
					std::shared_ptr<Data::DocumentMedia>>();
				Keep.push_back(document->createMediaView());
				document->setDataAndCache(local.readAll());
			}
		}
	}
}

} // namespace Nano
