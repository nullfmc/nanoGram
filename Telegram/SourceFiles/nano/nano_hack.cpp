/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_hack.h"

#include "base/unixtime.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "nano/nano_options.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/vertical_list.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

namespace Nano {
namespace {

constexpr auto kMaxEdits = 20;

struct Edit {
	TextWithEntities text;
	TimeId date = 0;
};

struct State {
	base::flat_set<FullMsgId> deleted;
	base::flat_map<FullMsgId, std::vector<Edit>> edits;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

} // namespace

bool KeepDeleted() {
	return Enabled(Option::KeepDeleted);
}

bool KeepEdits() {
	return Enabled(Option::KeepEdits);
}

bool KeepDeletedItem(not_null<HistoryItem*> item) {
	if (!KeepDeleted() || item->isService() || !item->isRegular()) {
		return false;
	}
	const auto id = item->fullId();
	if (Data().deleted.contains(id)) {
		return true;
	}
	Data().deleted.emplace(id);
	item->history()->owner().requestItemViewRefresh(item);
	return true;
}

bool IsDeletedItem(not_null<const HistoryItem*> item) {
	const auto &deleted = Data().deleted;
	return !deleted.empty() && deleted.contains(item->fullId());
}

void RememberEdit(
		not_null<HistoryItem*> item,
		const TextWithEntities &was,
		const TextWithEntities &now) {
	if (!KeepEdits()
		|| item->isService()
		|| was.text.isEmpty()
		|| was.text == now.text) {
		return;
	}
	auto &list = Data().edits[item->fullId()];
	list.push_back({ .text = was, .date = base::unixtime::now() });
	if (list.size() > kMaxEdits) {
		list.erase(list.begin());
	}
}

void AddEditHistoryAction(
		not_null<Ui::PopupMenu*> menu,
		not_null<Window::SessionController*> controller,
		not_null<HistoryItem*> item) {
	const auto &edits = Data().edits;
	const auto i = edits.find(item->fullId());
	if (i == end(edits) || i->second.empty()) {
		return;
	}
	auto versions = i->second;
	const auto current = item->originalText();
	const auto count = int(versions.size());
	menu->addAction(
		Text("История изменений", "Edit history")
			+ u" ("_q + QString::number(count) + ')',
		[=] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(
					Text("История изменений", "Edit history")));
				box->setWidth(st::boxWideWidth);
				const auto add = [&](
						const QString &label,
						const TextWithEntities &text) {
					Ui::AddSubsectionTitle(
						box->verticalLayout(),
						rpl::single(label));
					const auto body = box->addRow(
						object_ptr<Ui::FlatLabel>(
							box,
							rpl::single(text),
							st::boxLabel));
					body->setSelectable(true);
					Ui::AddSkip(box->verticalLayout());
				};
				for (auto n = 0; n != count; ++n) {
					const auto &edit = versions[n];
					const auto time = base::unixtime::parse(edit.date);
					add(
						Text("Версия ", "Version ")
							+ QString::number(n + 1)
							+ Text(", заменена в ", ", replaced at ")
							+ QLocale().toString(time.time(), u"HH:mm:ss"_q),
						edit.text);
				}
				add(Text("Сейчас", "Now"), current);
				box->addButton(tr::lng_close(), [=] { box->closeBox(); });
			}));
		},
		&st::menuIconEdit);
}

} // namespace Nano
