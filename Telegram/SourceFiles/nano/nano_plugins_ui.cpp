/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_plugins_ui.h"

#include "settings/settings_common_session.h"

#include "core/application.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "nano/nano_options.h"
#include "nano/nano_plugins.h"
#include "settings/settings_common.h"
#include "ui/boxes/confirm_box.h"
#include "ui/emoji_config.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/text.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtGui/QDesktopServices>

namespace Nano {
namespace {

QString CurrentPluginId;

[[nodiscard]] int Px(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] QImage LoadIcon(const PluginInfo &info, int size) {
	if (info.iconPath.isEmpty()) {
		return QImage();
	}
	auto image = QImage(info.iconPath);
	if (image.isNull()) {
		return image;
	}
	const auto ratio = style::DevicePixelRatio();
	image = image.scaled(
		size * ratio,
		size * ratio,
		Qt::KeepAspectRatioByExpanding,
		Qt::SmoothTransformation);
	image.setDevicePixelRatio(ratio);
	return image;
}

void PaintIcon(
		QPainter &p,
		QRect rect,
		const PluginInfo &info,
		const QImage &image) {
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = rect.width() * 0.3;
	auto path = QPainterPath();
	path.addRoundedRect(QRectF(rect), radius, radius);
	if (!image.isNull()) {
		p.save();
		p.setClipPath(path);
		const auto size = image.size() / image.devicePixelRatio();
		p.drawImage(
			QRect(
				rect.x() + (rect.width() - size.width()) / 2,
				rect.y() + (rect.height() - size.height()) / 2,
				size.width(),
				size.height()),
			image);
		p.restore();
		return;
	}
	auto background = st::windowBgActive->c;
	background.setAlphaF(0.16);
	p.fillPath(path, background);
	if (!info.icon.isEmpty()) {
		auto length = 0;
		if (const auto emoji = Ui::Emoji::Find(info.icon, &length)) {
			const auto size = Ui::Emoji::GetSizeLarge();
			const auto logical = size / float64(style::DevicePixelRatio());
			const auto scale = (rect.width() * 0.56) / logical;
			p.save();
			p.translate(QRectF(rect).center());
			p.scale(scale, scale);
			Ui::Emoji::Draw(p, emoji, size, -logical / 2., -logical / 2.);
			p.restore();
			return;
		}
	}
	auto font = st::semiboldFont->f;
	font.setPixelSize(std::max(rect.height() * 42 / 100, 1));
	p.setFont(font);
	p.setPen(st::windowActiveTextFg);
	const auto letter = info.name.isEmpty()
		? u"?"_q
		: info.name.left(1).toUpper();
	p.drawText(rect, Qt::AlignCenter, letter);
}

[[nodiscard]] QString Capabilities(const PluginInfo &info) {
	auto parts = QStringList();
	if (info.commands) {
		parts.push_back(Text("команды: ", "commands: ")
			+ QString::number(info.commands));
	}
	if (info.menuItems) {
		parts.push_back(Text("пункты в меню", "menu items"));
	}
	if (info.themes) {
		parts.push_back(Text("меняет оформление", "changes colours"));
	}
	if (info.permissions.contains(u"network"_q)) {
		parts.push_back(Text("интернет", "internet"));
	}
	if (!info.settings.empty()) {
		parts.push_back(Text("есть настройки", "has settings"));
	}
	return parts.join(u" · "_q);
}

[[nodiscard]] QString MetaLine(const PluginInfo &info) {
	auto parts = QStringList();
	if (!info.version.isEmpty()) {
		parts.push_back(info.version.startsWith('v')
			? info.version
			: (u"v"_q + info.version));
	}
	if (!info.author.isEmpty()) {
		parts.push_back(info.author);
	}
	return parts.join(u" · "_q);
}

// Changes rebuild the lists, so they run after the click is handled.
void Later(Fn<void()> callback) {
	crl::on_main(std::move(callback));
}

class PluginCard final : public Ui::RippleButton {
public:
	PluginCard(QWidget *parent, const PluginInfo &info);

protected:
	int resizeGetHeight(int newWidth) override;
	void paintEvent(QPaintEvent *e) override;

private:
	[[nodiscard]] int textLeft() const;
	[[nodiscard]] int textWidth(int outer) const;

	PluginInfo _info;
	QImage _icon;
	Ui::Text::String _name;
	Ui::Text::String _about;
	QString _meta;
	std::unique_ptr<Ui::ToggleView> _toggle;
	Ui::AbstractButton *_toggleArea = nullptr;

};

PluginCard::PluginCard(QWidget *parent, const PluginInfo &info)
: RippleButton(parent, st::defaultRippleAnimation)
, _info(info)
, _icon(LoadIcon(info, Px(48))) {
	_name.setText(st::semiboldTextStyle, info.name);
	_about.setText(
		st::defaultTextStyle,
		info.error.isEmpty() ? info.description : info.error);
	_meta = MetaLine(info);
	const auto id = info.id;
	_toggle = std::make_unique<Ui::ToggleView>(
		st::settingsButton.toggle,
		info.enabled,
		[=] { if (_toggleArea) _toggleArea->update(); });
	_toggleArea = Ui::CreateChild<Ui::AbstractButton>(this);
	const auto size = _toggle->getSize();
	_toggleArea->resize(size.width() + Px(24), size.height() + Px(24));
	_toggleArea->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(_toggleArea);
		_toggle->paint(p, Px(12), Px(12), _toggleArea->width());
	}, _toggleArea->lifetime());
	_toggleArea->setClickedCallback([=] {
		const auto enabled = !_toggle->checked();
		_toggle->setChecked(enabled, anim::type::normal);
		Later([=] { SetPluginEnabled(id, enabled); });
	});
	_toggleArea->show();
}

int PluginCard::textLeft() const {
	return st::boxRowPadding.left() + Px(48) + Px(16);
}

int PluginCard::textWidth(int outer) const {
	return std::max(
		outer - textLeft() - _toggleArea->width() - Px(8),
		Px(40));
}

int PluginCard::resizeGetHeight(int newWidth) {
	const auto lines = _about.isEmpty()
		? 0
		: std::min(_about.countHeight(textWidth(newWidth)), st::normalFont->height * 2);
	const auto text = st::semiboldFont->height
		+ (_meta.isEmpty() ? 0 : st::normalFont->height)
		+ (lines ? (Px(4) + lines) : 0);
	const auto height = Px(14) * 2 + std::max(Px(48), text);
	_toggleArea->moveToRight(
		st::boxRowPadding.right() - Px(12),
		(height - _toggleArea->height()) / 2,
		newWidth);
	return height;
}

void PluginCard::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	if (isOver() || isDown()) {
		p.fillRect(rect(), st::windowBgOver);
	}
	paintRipple(p, 0, 0);

	const auto icon = QRect(
		st::boxRowPadding.left(),
		(height() - Px(48)) / 2,
		Px(48),
		Px(48));
	PaintIcon(p, icon, _info, _icon);

	const auto left = textLeft();
	const auto available = textWidth(width());
	auto top = Px(14);
	p.setPen(_info.enabled ? st::windowBoldFg : st::windowSubTextFg);
	_name.drawLeftElided(p, left, top, available, width());
	top += st::semiboldFont->height;
	if (!_meta.isEmpty()) {
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawTextLeft(
			left,
			top,
			width(),
			st::normalFont->elided(_meta, available));
		top += st::normalFont->height;
	}
	if (!_about.isEmpty()) {
		top += Px(4);
		p.setPen(_info.error.isEmpty()
			? st::windowSubTextFg
			: st::attentionButtonFg);
		_about.drawLeftElided(p, left, top, available, width(), 2);
	}
}

void AddActions(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	Ui::AddSkip(container);
	const auto open = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Открыть папку плагинов", "Open plugins folder")),
		st::settingsButton,
		{ &st::menuIconFile });
	open->setClickedCallback([] {
		QDesktopServices::openUrl(QUrl::fromLocalFile(PluginsFolder()));
	});
	const auto reload = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Перезагрузить плагины", "Reload plugins")),
		st::settingsButton,
		{ &st::menuIconRestore });
	reload->setClickedCallback([=] {
		Later([=] {
			ReloadPlugins();
			controller->showToast(Text("Плагины перезагружены", "Plugins reloaded"));
		});
	});
	const auto guide = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Как писать плагины", "How to make plugins")),
		st::settingsButton,
		{ &st::menuIconInfo });
	guide->setClickedCallback([] {
		QDesktopServices::openUrl(QUrl(u"https://nano.idelta.xyz/plugins"_q));
	});
	const auto port = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Конвертер плагинов exteraGram", "exteraGram plugin converter")),
		st::settingsButton,
		{ &st::menuIconCustomize });
	port->setClickedCallback([] {
		QDesktopServices::openUrl(QUrl(u"https://nano.idelta.xyz/port"_q));
	});
	const auto safe = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Перезапустить без плагинов", "Restart without plugins")),
		st::settingsButton,
		{ &st::menuIconBlock });
	safe->setClickedCallback([] { RestartInSafeMode(true); });
	Ui::AddSkip(container);
	Ui::AddDividerText(container, rpl::single(Text(
		"Плагин это файл .nano с кодом на Lua. Нажми на него в чате или положи в папку плагинов "
		"и нажми «Перезагрузить». Иконка берётся из plugin.icon или из "
		"картинки .png с тем же именем, что у плагина.",
		"A plugin is a .nano file with Lua code. Click it in a chat or put it into the plugins "
		"folder and press Reload. The icon comes from plugin.icon or from "
		"a .png picture with the same name as the plugin.")));
}

// Rebuilds only when something besides switches changed.
[[nodiscard]] QString Signature(const std::vector<PluginInfo> &list) {
	auto result = QString();
	for (const auto &info : list) {
		result += info.id + '\n' + info.name + '\n' + info.version + '\n'
			+ info.author + '\n' + info.description + '\n' + info.error + '\n'
			+ info.icon + '\n' + info.iconPath + '\n'
			+ Capabilities(info) + '\n'
			+ QString::number(info.settings.size()) + '\n';
	}
	return result;
}

class PluginsSection : public ::Settings::Section<PluginsSection> {
public:
	PluginsSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void fill(not_null<Ui::VerticalLayout*> list);

};

class PluginSection : public ::Settings::Section<PluginSection> {
public:
	PluginSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;
	[[nodiscard]] rpl::producer<> sectionShowBack() override;

private:
	void fill(not_null<Ui::VerticalLayout*> content, const PluginInfo &info);
	void addSettings(
		not_null<Ui::VerticalLayout*> content,
		const PluginInfo &info);

	QString _id;
	rpl::variable<QString> _title;
	rpl::event_stream<> _back;

};

PluginsSection::PluginsSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	const auto list = content->add(object_ptr<Ui::VerticalLayout>(content));
	const auto signature = content->lifetime().make_state<QString>();
	*signature = Signature(Plugins());
	fill(list);
	PluginsChanged() | rpl::on_next([=] {
		const auto now = Signature(Plugins());
		if (now != *signature) {
			*signature = now;
			fill(list);
		}
	}, list->lifetime());
	if (!SafeMode()) {
		AddActions(content, controller);
	}
	Ui::ResizeFitChild(this, content);
}

rpl::producer<QString> PluginsSection::title() {
	return rpl::single(Text("Плагины", "Plugins"));
}

void PluginsSection::fill(not_null<Ui::VerticalLayout*> list) {
	list->clear();
	if (SafeMode()) {
		const auto run = ::Settings::AddButtonWithIcon(
			list,
			rpl::single(Text("Перезапустить с плагинами", "Restart with plugins")),
			st::settingsButtonActive);
		run->setClickedCallback([] { RestartInSafeMode(false); });
		Ui::AddSkip(list);
		Ui::AddDividerText(list, rpl::single(Text(
			"Безопасный режим. ",
			"Safe mode. ") + SafeModeReason()));
		list->resizeToWidth(list->width());
		return;
	}
	const auto plugins = Plugins();
	Ui::AddSkip(list);
	Ui::AddSubsectionTitle(list, rpl::single(plugins.empty()
		? Text("Плагинов пока нет", "No plugins yet")
		: (Text("Установлено: ", "Installed: ")
			+ QString::number(plugins.size()))));
	if (plugins.empty()) {
		list->add(
			object_ptr<Ui::FlatLabel>(
				list,
				rpl::single(Text(
					"Скачай плагин или напиши свой и положи его в папку плагинов.",
					"Download a plugin or write one and put it into the plugins folder.")),
				st::boxDividerLabel),
			st::boxRowPadding);
		Ui::AddSkip(list);
	}
	for (const auto &info : plugins) {
		const auto card = list->add(object_ptr<PluginCard>(list, info));
		const auto id = info.id;
		card->setClickedCallback([=] {
			CurrentPluginId = id;
			showOther(PluginSection::Id());
		});
	}
	Ui::AddSkip(list);
	list->resizeToWidth(list->width());
}

class PluginHeader final : public Ui::RpWidget {
public:
	PluginHeader(QWidget *parent, const PluginInfo &info)
	: RpWidget(parent)
	, _info(info)
	, _icon(LoadIcon(info, Px(88))) {
		resize(width(), Px(20) + Px(88) + Px(14) + Px(30) + Px(22) + Px(12));
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		const auto size = Px(88);
		const auto top = Px(20);
		PaintIcon(p, QRect((width() - size) / 2, top, size, size), _info, _icon);
		auto font = st::semiboldFont->f;
		font.setPixelSize(Px(22));
		p.setFont(font);
		p.setPen(st::windowBoldFg);
		const auto nameTop = top + size + Px(14);
		p.drawText(
			QRect(Px(16), nameTop, width() - Px(32), Px(30)),
			Qt::AlignCenter,
			QFontMetrics(font).elidedText(_info.name, Qt::ElideRight, width() - Px(32)));
		const auto meta = MetaLine(_info);
		if (!meta.isEmpty()) {
			p.setFont(st::normalFont->f);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				QRect(Px(16), nameTop + Px(30), width() - Px(32), Px(22)),
				Qt::AlignCenter,
				st::normalFont->elided(meta, width() - Px(32)));
		}
	}

private:
	PluginInfo _info;
	QImage _icon;

};

PluginSection::PluginSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller)
, _id(CurrentPluginId) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	const auto signature = content->lifetime().make_state<QString>();
	const auto rebuild = [=] {
		const auto info = FindPlugin(_id);
		if (!info) {
			_back.fire({});
			return;
		}
		const auto now = Signature({ *info });
		if (now == *signature) {
			return;
		}
		*signature = now;
		_title = info->name;
		fill(content, *info);
	};
	rebuild();
	PluginsChanged() | rpl::on_next(rebuild, content->lifetime());
	Ui::ResizeFitChild(this, content);
}

rpl::producer<QString> PluginSection::title() {
	return _title.value();
}

rpl::producer<> PluginSection::sectionShowBack() {
	return _back.events();
}

void PluginSection::fill(
		not_null<Ui::VerticalLayout*> content,
		const PluginInfo &info) {
	content->clear();
	const auto id = info.id;
	content->add(object_ptr<PluginHeader>(content, info));
	if (!info.description.isEmpty()) {
		content->add(
			object_ptr<Ui::FlatLabel>(
				content,
				rpl::single(info.description),
				st::boxDividerLabel),
			st::boxRowPadding);
	}
	Ui::AddSkip(content);
	Ui::AddDivider(content);
	Ui::AddSkip(content);

	const auto enabled = ::Settings::AddButtonWithIcon(
		content,
		rpl::single(Text("Включён", "Enabled")),
		st::settingsButtonNoIcon);
	enabled->toggleOn(rpl::single(info.enabled));
	enabled->toggledChanges(
	) | rpl::on_next([=](bool value) {
		Later([=] { SetPluginEnabled(id, value); });
	}, enabled->lifetime());

	if (info.permissions.contains(u"network"_q)) {
		const auto network = ::Settings::AddButtonWithIcon(
			content,
			rpl::single(Text("Доступ в интернет", "Internet access")),
			st::settingsButtonNoIcon);
		network->toggleOn(rpl::single(info.networkAllowed));
		network->toggledChanges(
		) | rpl::on_next([=](bool value) {
			Later([=] { SetPluginNetworkAllowed(id, value); });
		}, network->lifetime());
	}
	Ui::AddSkip(content);
	auto about = QStringList();
	if (!info.error.isEmpty()) {
		about.push_back(Text("Ошибка: ", "Error: ") + info.error);
	}
	const auto capabilities = Capabilities(info);
	if (!capabilities.isEmpty()) {
		about.push_back(Text("Что умеет: ", "Can do: ") + capabilities + '.');
	}
	if (info.permissions.contains(u"network"_q)) {
		about.push_back(Text(
			"Плагин просит доступ в интернет. Включай его, только если "
			"доверяешь автору: плагин сможет отправлять запросы на любые сайты.",
			"The plugin asks for internet access. Turn it on only if you "
			"trust the author: the plugin will be able to reach any site."));
	}
	about.push_back(Text("Файл: ", "File: ") + QFileInfo(info.file).fileName());
	Ui::AddDividerText(content, rpl::single(about.join(u"\n\n"_q)));

	addSettings(content, info);

	Ui::AddSkip(content);
	const auto file = info.file;
	const auto open = ::Settings::AddButtonWithIcon(
		content,
		rpl::single(Text("Открыть файл плагина", "Open the plugin file")),
		st::settingsButton,
		{ &st::menuIconFile });
	open->setClickedCallback([=] {
		QDesktopServices::openUrl(QUrl::fromLocalFile(file));
	});
	const auto remove = ::Settings::AddButtonWithIcon(
		content,
		rpl::single(Text("Удалить плагин", "Delete the plugin")),
		st::settingsAttentionButtonWithIcon,
		{ &st::menuIconDeleteAttention });
	const auto name = info.name;
	const auto controller = this->controller();
	remove->setClickedCallback([=] {
		controller->show(Ui::MakeConfirmBox({
			.text = Text(
				"Удалить плагин «%1»? Файл и данные плагина будут стёрты.",
				"Delete the plugin \"%1\"? Its file and data will be erased.").arg(name),
			.confirmed = [=](Fn<void()> close) {
				close();
				Later([=] { DeletePlugin(id); });
			},
			.confirmText = tr::lng_box_delete(tr::now),
			.confirmStyle = &st::attentionBoxButton,
		}));
	});
	Ui::AddSkip(content);
	content->resizeToWidth(content->width());
}

void PluginSection::addSettings(
		not_null<Ui::VerticalLayout*> content,
		const PluginInfo &info) {
	if (info.settings.empty()) {
		return;
	}
	using Type = PluginSetting::Type;
	const auto id = info.id;
	const auto controller = this->controller();
	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(content, rpl::single(Text("Настройки плагина", "Plugin settings")));
	for (auto i = 0; i != int(info.settings.size()); ++i) {
		const auto &setting = info.settings[i];
		const auto key = setting.key;
		const auto title = setting.title;
		switch (setting.type) {
		case Type::Header:
			Ui::AddSkip(content);
			Ui::AddSubsectionTitle(content, rpl::single(title));
			break;
		case Type::Text:
			content->add(
				object_ptr<Ui::FlatLabel>(
					content,
					rpl::single(title),
					st::boxDividerLabel),
				st::boxRowPadding);
			Ui::AddSkip(content);
			break;
		case Type::Switch: {
			const auto button = ::Settings::AddButtonWithIcon(
				content,
				rpl::single(title),
				st::settingsButtonNoIcon);
			button->toggleOn(rpl::single(PluginSettingValue(id, key) == u"1"_q));
			button->toggledChanges(
			) | rpl::on_next([=](bool value) {
				Later([=] {
					SetPluginSettingValue(id, key, value ? u"1"_q : u"0"_q);
				});
			}, button->lifetime());
		} break;
		case Type::Input: {
			const auto value = content->lifetime().make_state<
				rpl::variable<QString>>(PluginSettingValue(id, key));
			const auto button = ::Settings::AddButtonWithLabel(
				content,
				rpl::single(title),
				value->value() | rpl::map([](const QString &text) {
					return text.left(24) + (text.size() > 24 ? u"…"_q : QString());
				}),
				st::settingsButtonNoIcon);
			const auto hint = setting.subtitle;
			button->setClickedCallback([=] {
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(title));
					const auto field = box->addRow(object_ptr<Ui::InputField>(
						box,
						st::defaultInputField,
						rpl::single(hint.isEmpty() ? title : hint),
						value->current()));
					box->setFocusCallback([=] { field->setFocusFast(); });
					const auto save = [=] {
						const auto text = field->getLastText();
						*value = text;
						box->closeBox();
						Later([=] { SetPluginSettingValue(id, key, text); });
					};
					field->submits(
					) | rpl::on_next(save, field->lifetime());
					box->addButton(tr::lng_settings_save(), save);
					box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
				}));
			});
		} break;
		case Type::Choice: {
			const auto options = setting.options;
			if (options.isEmpty()) {
				break;
			}
			const auto value = content->lifetime().make_state<
				rpl::variable<int>>(std::clamp(
					PluginSettingValue(id, key).toInt(),
					1,
					int(options.size())));
			const auto button = ::Settings::AddButtonWithLabel(
				content,
				rpl::single(title),
				value->value() | rpl::map([=](int index) {
					return options[index - 1];
				}),
				st::settingsButtonNoIcon);
			button->setClickedCallback([=] {
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(title));
					const auto group = std::make_shared<Ui::RadiobuttonGroup>(
						value->current());
					for (auto j = 0; j != int(options.size()); ++j) {
						box->addRow(
							object_ptr<Ui::Radiobutton>(
								box,
								group,
								j + 1,
								options[j],
								st::defaultBoxCheckbox),
							st::boxRowPadding + QMargins(0, Px(6), 0, Px(6)));
					}
					group->setChangedCallback([=](int index) {
						*value = index;
						box->closeBox();
						Later([=] {
							SetPluginSettingValue(id, key, QString::number(index));
						});
					});
					box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
				}));
			});
		} break;
		case Type::Button: {
			const auto button = ::Settings::AddButtonWithIcon(
				content,
				rpl::single(title),
				st::settingsButtonActive);
			button->setClickedCallback([=] {
				Later([=] { PluginSettingClicked(id, i); });
			});
		} break;
		}
	}
	Ui::AddSkip(content);
	Ui::AddDivider(content);
}

constexpr auto kMaxPluginSize = 1024 * 1024;

void InstallToast(const QString &text) {
	if (const auto window = Core::App().activeWindow()) {
		window->showToast(text);
	}
}

void InstallPluginBox(
		not_null<Ui::GenericBox*> box,
		const QByteArray &code,
		const QString &fileName,
		const PluginInfo &info) {
	const auto existing = FindPlugin(info.id);
	const auto content = box->verticalLayout();
	box->setWidth(st::boxWideWidth);
	box->setTitle(rpl::single(existing
		? Text("Обновить плагин?", "Update the plugin?")
		: Text("Установить плагин?", "Install the plugin?")));
	content->add(object_ptr<PluginHeader>(content, info));
	if (!info.description.isEmpty()) {
		content->add(
			object_ptr<Ui::FlatLabel>(
				content,
				rpl::single(info.description),
				st::boxLabel),
			st::boxRowPadding);
	}
	if (existing) {
		Ui::AddSkip(content);
		const auto was = existing->version;
		const auto now = info.version;
		content->add(
			object_ptr<Ui::FlatLabel>(
				content,
				rpl::single((was.isEmpty() || now.isEmpty() || was == now)
					? Text(
						"Этот плагин уже стоит, файл заменится. Настройки останутся.",
						"This plugin is already installed, its file will be replaced. Settings will stay.")
					: Text(
						"Стоит версия %1, станет %2. Настройки останутся.",
						"Version %1 is installed, it will become %2. Settings will stay.").arg(was, now)),
				st::boxDividerLabel),
			st::boxRowPadding);
	}
	Ui::AddSkip(content);
	Ui::AddDivider(content);
	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Что получит плагин", "What the plugin will get")));
	content->add(
		object_ptr<Ui::FlatLabel>(
			content,
			rpl::single(Text(
				"Сообщения: сможет видеть их и писать от твоего имени. Так работают все плагины.",
				"Messages: it will see them and be able to write as you. All plugins work this way.")),
			st::boxLabel),
		st::boxRowPadding);
	Ui::AddSkip(content);

	const auto network = box->lifetime().make_state<bool>(
		existing && existing->networkAllowed);
	if (info.permissions.contains(u"network"_q)) {
		const auto button = ::Settings::AddButtonWithIcon(
			content,
			rpl::single(Text("Доступ в интернет", "Internet access")),
			st::settingsButtonNoIcon);
		button->toggleOn(rpl::single(*network));
		button->toggledChanges(
		) | rpl::on_next([=](bool value) {
			*network = value;
		}, button->lifetime());
		Ui::AddSkip(content);
		Ui::AddDividerText(content, rpl::single(Text(
			"Плагин просит интернет: с ним он сможет отправлять данные на любые "
			"сайты. Это можно поменять потом на странице плагина.",
			"The plugin asks for the internet: with it, it can send data to any "
			"site. You can change it later on the plugin page.")));
	} else {
		*network = false;
		Ui::AddDividerText(content, rpl::single(Text(
			"Интернет плагину не нужен. Ставь только то, чему доверяешь.",
			"The plugin doesn't need the internet. Install only what you trust.")));
	}
	const auto name = info.name;
	box->addButton(
		rpl::single(existing
			? Text("Обновить", "Update")
			: Text("Установить", "Install")),
		[=] {
			const auto allow = *network;
			box->closeBox();
			Later([=] {
				const auto error = InstallPlugin(code, fileName, allow);
				InstallToast(!error.isEmpty()
					? error
					: SafeMode()
					? Text(
						"«%1» установлен и включится после выхода из безопасного режима.",
						"\"%1\" is installed and will start after the safe mode.").arg(name)
					: Text(
						"Плагин «%1» установлен и работает.",
						"\"%1\" is installed and running.").arg(name));
			});
		});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void ShowInstallPlugin(const QByteArray &code, const QString &fileName) {
	const auto info = InspectPlugin(code, fileName);
	if (!info.error.isEmpty()) {
		InstallToast(Text(
			"В плагине ошибка, поставить не получится: ",
			"The plugin has an error and can't be installed: ") + info.error);
	} else if (const auto window = Core::App().activeWindow()) {
		window->show(Box(InstallPluginBox, code, fileName, info));
	}
}

} // namespace

bool OpenPluginDocument(
		not_null<DocumentData*> document,
		const Data::FileOrigin &origin) {
	const auto fileName = document->filename();
	if (!fileName.endsWith(u".nano"_q, Qt::CaseInsensitive)
		|| document->forbidsFileSave()) {
		return false;
	} else if (document->size > kMaxPluginSize) {
		InstallToast(Text(
			"Файл слишком большой для плагина.",
			"The file is too big for a plugin."));
		return true;
	}
	const auto media = document->createMediaView();
	const auto show = [=] {
		if (!media->loaded(true)) {
			return false;
		}
		auto code = media->bytes();
		if (code.isEmpty()) {
			auto file = QFile(document->filepath(true));
			if (file.open(QIODevice::ReadOnly)) {
				code = file.read(kMaxPluginSize);
			}
		}
		if (code.isEmpty()) {
			InstallToast(Text("Файл не читается.", "Can't read the file."));
		} else {
			ShowInstallPlugin(code, fileName);
		}
		return true;
	};
	if (show()) {
		return true;
	}
	const auto waiting = !document->loading();
	document->save(origin, QString());
	if (waiting) {
		document->session().downloaderTaskFinished(
		) | rpl::filter([=] {
			return !document->loading();
		}) | rpl::take(1) | rpl::on_next([=] {
			if (!show()) {
				InstallToast(Text(
					"Плагин не скачался, попробуй ещё раз.",
					"The plugin was not downloaded, try again."));
			}
		}, document->session().lifetime());
	}
	return true;
}

void AddPluginsButton(
		not_null<Ui::VerticalLayout*> container,
		Fn<void(::Settings::Type)> showOther) {
	auto count = rpl::single(rpl::empty) | rpl::then(
		PluginsChanged()
	) | rpl::map([] {
		if (SafeMode()) {
			return Text("выключены", "off");
		}
		auto enabled = 0;
		for (const auto &info : Plugins()) {
			enabled += info.enabled ? 1 : 0;
		}
		return enabled ? QString::number(enabled) : QString();
	});
	const auto button = ::Settings::AddButtonWithLabel(
		container,
		rpl::single(Text("Плагины", "Plugins")),
		std::move(count),
		st::settingsButton,
		{ &st::menuIconCustomize });
	button->setClickedCallback([=] {
		showOther(PluginsSection::Id());
	});
}

} // namespace Nano
