/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_settings.h"

#include "settings/settings_common_session.h"

#include "api/api_user_privacy.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "core/version.h"
#include "main/main_session.h"
#include "media/audio/media_audio_track.h"
#include "nano/nano_app_icon.h"
#include "nano/nano_appearance.h"
#include "nano/nano_glass.h"
#include "nano/nano_icon_picker.h"
#include "nano/nano_options.h"
#include "nano/nano_plugins.h"
#include "nano/nano_plugins_ui.h"
#include "ui/text/text_utilities.h"
#include "styles/style_menu_icons.h"

#include <QtGui/QDesktopServices>
#include "settings/settings_common.h"
#include "ui/abstract_button.h"
#include "ui/effects/animations.h"
#include "ui/rp_widget.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/themes/window_theme.h"
#include "window/window_session_controller.h"
#include "styles/style_basic.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

namespace Nano {
namespace {

constexpr auto kSecretTaps = 5;
constexpr auto kSecretTapsWindow = crl::time(700);

class SettingsSection : public ::Settings::Section<SettingsSection> {
public:
	SettingsSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

};

class WaffleSection : public ::Settings::Section<WaffleSection> {
public:
	WaffleSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

};

void AddOption(
		not_null<Ui::VerticalLayout*> container,
		const QString &title,
		Option option) {
	const auto button = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(title),
		st::settingsButtonNoIcon);
	button->toggleOn(rpl::single(Enabled(option)));
	button->toggledChanges(
	) | rpl::on_next([=](bool enabled) {
		SetEnabled(option, enabled);
	}, button->lifetime());
}

void AddLogo(
		not_null<Ui::VerticalLayout*> container,
		Fn<void()> secret) {
	const auto size = style::ConvertScale(96);
	const auto height = size + style::ConvertScale(92);
	const auto logo = container->add(object_ptr<Ui::AbstractButton>(container));
	logo->resize(logo->width(), height);
	logo->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(logo);
		auto hq = PainterHighQualityEnabler(p);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		const auto left = (logo->width() - size) / 2;
		const auto top = style::ConvertScale(16);
		p.drawImage(
			QRect(left, top, size, size),
			AppIconImage(CurrentAppIcon()));
		p.setPen(st::windowBoldFg);
		p.setFont(st::semiboldFont->f);
		auto name = st::semiboldFont->f;
		name.setPixelSize(style::ConvertScale(24));
		p.setFont(name);
		const auto nameTop = top + size + style::ConvertScale(10);
		p.drawText(
			QRect(0, nameTop, logo->width(), style::ConvertScale(32)),
			Qt::AlignCenter,
			u"nanoGram"_q);
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont->f);
		p.drawText(
			QRect(0, nameTop + style::ConvertScale(32), logo->width(), style::ConvertScale(24)),
			Qt::AlignCenter,
			u"alpha · "_q + QString::fromLatin1(AppVersionStr));
	}, logo->lifetime());

	struct State {
		int taps = 0;
		crl::time last = 0;
	};
	const auto state = logo->lifetime().make_state<State>();
	logo->setClickedCallback([=] {
		const auto now = crl::now();
		state->taps = (now - state->last < kSecretTapsWindow)
			? (state->taps + 1)
			: 1;
		state->last = now;
		if (state->taps >= kSecretTaps) {
			state->taps = 0;
			secret();
		}
	});
}

void AddDarkTheme(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	const auto button = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(Text("Тёмная тема", "Dark theme")),
		st::settingsButtonNoIcon);
	button->toggleOn(Window::Theme::IsNightModeValue());
	button->toggledChanges(
	) | rpl::filter([](bool dark) {
		return dark != Window::Theme::IsNightMode();
	}) | rpl::on_next([=] {
		ToggleDarkThemeSmooth(&controller->window());
	}, button->lifetime());
}

void AddAccents(not_null<Ui::VerticalLayout*> container) {
	const auto colors = MaterialAccents();
	const auto size = style::ConvertScale(40);
	const auto skip = style::ConvertScale(22);
	const auto row = container->add(object_ptr<Ui::FixedHeightWidget>(
		container,
		size + style::ConvertScale(16)));
	auto buttons = std::vector<Ui::AbstractButton*>();
	for (const auto &color : colors) {
		const auto button = Ui::CreateChild<Ui::AbstractButton>(row);
		button->resize(size, size);
		button->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(button);
			auto hq = PainterHighQualityEnabler(p);
			const auto line = style::ConvertScale(3);
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			if (CurrentAccent() == color) {
				p.drawEllipse(button->rect());
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(st::windowBg->c, line));
				p.drawEllipse(QRectF(button->rect()).adjusted(
					line * 1.5,
					line * 1.5,
					-line * 1.5,
					-line * 1.5));
			} else {
				p.drawEllipse(QRectF(button->rect()).adjusted(
					line,
					line,
					-line,
					-line));
			}
		}, button->lifetime());
		button->setClickedCallback([=] {
			SetAccent(color);
		});
		button->show();
		buttons.push_back(button);
	}
	style::PaletteChanged(
	) | rpl::on_next([=] {
		row->update();
		for (const auto button : buttons) {
			button->update();
		}
	}, row->lifetime());
	row->widthValue(
	) | rpl::on_next([=](int width) {
		const auto padding = st::boxRowPadding.left();
		const auto step = std::min(
			(width - 2 * padding - size) / int(buttons.size() - 1),
			size + skip);
		auto left = padding;
		for (const auto button : buttons) {
			button->moveToLeft(left, style::ConvertScale(8), width);
			left += step;
		}
	}, row->lifetime());
}

void AddShapes(not_null<Ui::VerticalLayout*> container) {
	const auto size = style::ConvertScale(54);
	const auto row = container->add(object_ptr<Ui::FixedHeightWidget>(
		container,
		size + style::ConvertScale(16)));
	auto buttons = std::vector<Ui::AbstractButton*>();
	for (auto i = 0; i != kUserpicShapesCount; ++i) {
		const auto shape = UserpicShape(i);
		const auto button = Ui::CreateChild<Ui::AbstractButton>(row);
		button->resize(size, size);
		button->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(button);
			auto hq = PainterHighQualityEnabler(p);
			const auto chosen = (CurrentUserpicShape() == shape);
			const auto inner = QRectF(button->rect()).adjusted(
				size * 0.12,
				size * 0.12,
				-size * 0.12,
				-size * 0.12);
			if (chosen) {
				p.setPen(QPen(st::windowBgActive->c, style::ConvertScale(2)));
				p.setBrush(Qt::NoBrush);
				p.drawRoundedRect(
					QRectF(button->rect()).adjusted(1, 1, -1, -1),
					size * 0.28,
					size * 0.28);
			}
			p.setPen(Qt::NoPen);
			p.setBrush(chosen ? st::windowBgActive->c : st::windowSubTextFg->c);
			p.drawPath(UserpicShapePath(inner, shape));
		}, button->lifetime());
		button->setClickedCallback([=] {
			SetUserpicShape(shape);
			for (const auto other : row->children()) {
				if (other->isWidgetType()) {
					static_cast<QWidget*>(other)->update();
				}
			}
		});
		button->show();
		buttons.push_back(button);
	}
	row->widthValue(
	) | rpl::on_next([=](int width) {
		const auto padding = st::boxRowPadding.left();
		auto left = padding;
		for (const auto button : buttons) {
			button->moveToLeft(left, style::ConvertScale(8), width);
			left += size + style::ConvertScale(18);
		}
	}, row->lifetime());
}

void AddToggle(
		not_null<Ui::VerticalLayout*> container,
		const QString &title,
		bool value,
		Fn<void(bool)> changed) {
	const auto button = ::Settings::AddButtonWithIcon(
		container,
		rpl::single(title),
		st::settingsButtonNoIcon);
	button->toggleOn(rpl::single(value));
	button->toggledChanges(
	) | rpl::on_next(std::move(changed), button->lifetime());
}

// A row that goes to the next value on every click.
void AddChoice(
		not_null<Ui::VerticalLayout*> container,
		const QString &title,
		std::vector<QString> names,
		int current,
		Fn<void(int)> changed) {
	const auto index = container->lifetime().make_state<rpl::variable<int>>(
		current);
	const auto button = ::Settings::AddButtonWithLabel(
		container,
		rpl::single(title),
		index->value() | rpl::map([=](int value) { return names[value]; }),
		st::settingsButtonNoIcon);
	button->setClickedCallback([=] {
		*index = (index->current() + 1) % int(names.size());
		changed(index->current());
	});
}

void AddBubbles(not_null<Ui::VerticalLayout*> container) {
	const auto radii = BubbleRadii();
	const auto current = int(ranges::find(radii, BubbleRadius()) - begin(radii));
	AddChoice(
		container,
		Text("Скругление пузырей", "Bubble corners"),
		{
			Text("Обычное", "Default"),
			Text("Острое", "Sharp"),
			Text("Мягкое", "Soft"),
			Text("Круглое", "Round"),
		},
		current,
		[=](int index) { SetBubbleRadius(radii[index]); });
	AddToggle(
		container,
		Text("Хвостики у пузырей", "Bubble tails"),
		BubbleTails(),
		[](bool enabled) { SetBubbleTails(enabled); });
	AddToggle(
		container,
		Text("Тень под пузырями", "Bubble shadow"),
		BubbleShadow(),
		[](bool enabled) { SetBubbleShadow(enabled); });
}

void AddAnimations(not_null<Ui::VerticalLayout*> container) {
	AddChoice(
		container,
		Text("Анимации", "Animations"),
		{
			Text("Обычные", "Default"),
			Text("Плавные", "Smooth"),
			Text("Очень плавные", "Extra smooth"),
			Text("Выключены", "Off"),
		},
		int(CurrentAnimationMode()),
		[](int index) { SetAnimationMode(AnimationMode(index)); });
}

void AddRingtones(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	struct State {
		std::unique_ptr<Media::Audio::Track> track;
		rpl::variable<bool> playing = false;
		rpl::variable<QString> own;
		base::Timer timer;
	};
	const auto state = container->lifetime().make_state<State>();
	const auto group = std::make_shared<Ui::RadiobuttonGroup>(
		int(CurrentRingtone()));

	const auto stop = [=] {
		state->timer.cancel();
		state->track = nullptr;
		state->playing = false;
	};
	const auto play = [=] {
		stop();
		const auto path = Core::App().settings().getSoundPath(
			u"call_incoming"_q);
		state->track = Media::Audio::Current().createTrack();
		state->track->fillFromFile(path);
		if (state->track->failed()) {
			state->track = nullptr;
			controller->showToast(Text(
				"Не получилось проиграть этот файл",
				"Could not play this file"));
			return;
		}
		state->track->playOnce();
		state->playing = true;
		state->timer.callEach(crl::time(200));
	};
	state->timer.setCallback([=] {
		if (!state->track || !state->track->isActive()) {
			stop();
		}
	});
	const auto refreshOwn = [=] {
		const auto name = OwnRingtoneName();
		state->own = name.isEmpty()
			? Text("Выбрать...", "Choose...")
			: name;
	};
	refreshOwn();

	const auto choose = [=] {
		const auto weak = base::make_weak(container.get());
		FileDialog::GetOpenPath(
			container.get(),
			Text("Выбери рингтон", "Choose a ringtone"),
			Text("Музыка", "Audio files")
				+ u" (*.mp3 *.wav *.ogg *.opus *.m4a *.flac);;"_q
				+ FileDialog::AllFilesFilter(),
			[=](const FileDialog::OpenResult &result) {
				if (!weak || result.paths.isEmpty()) {
					return;
				}
				const auto path = result.paths.front();
				if (QFileInfo(path).size() > 10 * 1024 * 1024) {
					controller->showToast(Text(
						"Файл больше 10 МБ, выбери покороче",
						"The file is over 10 MB, choose a shorter one"));
					return;
				}
				const auto check = Media::Audio::Current().createTrack();
				check->fillFromFile(path);
				if (check->failed()) {
					controller->showToast(Text(
						"Это не похоже на музыку",
						"This doesn't look like an audio file"));
					return;
				}
				if (!SetOwnRingtone(path)) {
					controller->showToast(Text(
						"Не получилось сохранить рингтон",
						"Could not save the ringtone"));
					return;
				}
				refreshOwn();
				group->setValue(int(Ringtone::Own));
				play();
			});
	};

	const auto add = [&](Ringtone value, const QString &name) {
		container->add(
			object_ptr<Ui::Radiobutton>(
				container,
				group,
				int(value),
				name,
				st::settingsSendType),
			st::settingsSendTypePadding);
	};
	add(Ringtone::Default, Text("Стандартный", "Default"));
	add(Ringtone::Nano, u"nanoGram"_q);
	add(Ringtone::Own, Text("Свой файл", "Own file"));
	group->setChangedCallback([=](int value) {
		if (Ringtone(value) == CurrentRingtone()) {
			return;
		} else if (Ringtone(value) == Ringtone::Own
			&& OwnRingtoneName().isEmpty()) {
			group->setValue(int(CurrentRingtone()));
			choose();
			return;
		}
		SetRingtone(Ringtone(value));
		if (state->playing.current()) {
			play();
		}
	});

	Ui::AddSkip(container);
	::Settings::AddButtonWithLabel(
		container,
		rpl::single(Text("Файл", "File")),
		state->own.value(),
		st::settingsButtonNoIcon
	)->setClickedCallback(choose);
	::Settings::AddButtonWithIcon(
		container,
		state->playing.value() | rpl::map([](bool playing) {
			return playing
				? Text("Остановить", "Stop")
				: Text("Прослушать", "Listen");
		}),
		st::settingsButtonLightNoIcon
	)->setClickedCallback([=] {
		if (state->playing.current()) {
			stop();
		} else {
			play();
		}
	});
}

void AddPrivacy(
		not_null<Ui::VerticalLayout*> container,
		not_null<Main::Session*> session) {
	using Privacy = Api::UserPrivacy;
	const auto privacy = &session->api().userPrivacy();
	const auto name = [](Privacy::Option option) {
		switch (option) {
		case Privacy::Option::Everyone: return Text("Все", "Everybody");
		case Privacy::Option::Contacts: return Text("Контакты", "Contacts");
		case Privacy::Option::CloseFriends:
			return Text("Близкие друзья", "Close friends");
		case Privacy::Option::Nobody: return Text("Никто", "Nobody");
		}
		return QString();
	};
	const auto add = [&](Privacy::Key key, const QString &title) {
		privacy->reload(key);
		const auto current = container->lifetime().make_state<
			rpl::variable<Privacy::Rule>>(privacy->value(key));
		const auto button = ::Settings::AddButtonWithLabel(
			container,
			rpl::single(title),
			current->value() | rpl::map([=](const Privacy::Rule &rule) {
				return name(rule.option);
			}),
			st::settingsButtonNoIcon);
		button->setClickedCallback([=] {
			// change only the main option, keep the exceptions
			auto rule = current->current();
			rule.option = (rule.option == Privacy::Option::Everyone)
				? Privacy::Option::Contacts
				: (rule.option == Privacy::Option::Contacts)
				? Privacy::Option::Nobody
				: Privacy::Option::Everyone;
			privacy->save(key, rule);
		});
	};
	add(Privacy::Key::LastSeen, Text("Время захода", "Last seen"));
	add(Privacy::Key::ProfilePhoto, Text("Фото профиля", "Profile photo"));
	add(Privacy::Key::PhoneNumber, Text("Номер телефона", "Phone number"));
	add(Privacy::Key::Forwards, Text("Пересылка сообщений", "Forwarded messages"));
	add(Privacy::Key::Calls, Text("Звонки", "Calls"));
}

// The nanoCord window: servers, channels and rows of messages.
void PaintCordCard(QPainter &p, QRectF view, double at) {
	const auto unit = style::Scale() / 100.;
	const auto c = CordPalette();
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	p.fillRect(view, c.chat);
	const auto rail = 21 * unit;
	const auto list = view.width() * 0.34;
	p.fillRect(QRectF(view.x(), view.y(), rail, view.height()), c.lowest);
	p.fillRect(
		QRectF(view.x() + rail, view.y(), list, view.height()),
		c.lower);
	const auto chosen = std::clamp(int(at * 4), 0, 3);
	const auto colors = std::array{
		c.accent,
		QColor(0x3d, 0x9e, 0x60),
		QColor(0xe9, 0x8a, 0x3a),
		QColor(0xd6, 0x4b, 0x8a),
	};
	for (auto i = 0; i != 4; ++i) {
		const auto top = view.y() + (9 + i * 19) * unit;
		p.setBrush(colors[i]);
		p.drawRoundedRect(
			QRectF(view.x() + 4.5 * unit, top, 13 * unit, 13 * unit),
			4 * unit,
			4 * unit);
		if (i == chosen) {
			p.setBrush(c.strong);
			p.drawRoundedRect(
				QRectF(
					view.x() - 2 * unit,
					top + 1.5 * unit,
					4 * unit,
					10 * unit),
				2 * unit,
				2 * unit);
		}
	}
	const auto bar = [&](double x, double y, double width, QColor color) {
		p.setBrush(color);
		p.drawRoundedRect(
			QRectF(x, y, width, 3.2 * unit),
			1.6 * unit,
			1.6 * unit);
	};
	auto text = c.text;
	text.setAlphaF(0.5);
	auto muted = c.muted;
	muted.setAlphaF(0.6);
	const auto left = view.x() + rail;
	bar(left + 7 * unit, view.y() + 9 * unit, list * 0.6, c.strong);
	for (auto i = 0; i != 6; ++i) {
		const auto top = view.y() + (22 + i * 14) * unit;
		if (i == chosen) {
			auto back = c.muted;
			back.setAlphaF(0.2);
			p.setBrush(back);
			p.drawRoundedRect(
				QRectF(left + 3 * unit, top, list - 6 * unit, 12 * unit),
				3 * unit,
				3 * unit);
		}
		bar(
			left + 8 * unit,
			top + 4.4 * unit,
			(list - 18 * unit) * (0.55 + 0.15 * ((i * 2) % 3)),
			(i == chosen) ? c.strong : muted);
	}
	const auto chat = left + list + 7 * unit;
	const auto width = view.right() - chat - 7 * unit;
	for (auto i = 0; i != 3; ++i) {
		const auto top = view.y() + (12 + i * 33) * unit;
		p.setBrush(colors[(i + 1) % 4]);
		p.drawEllipse(QRectF(chat, top, 12 * unit, 12 * unit));
		bar(chat + 16 * unit, top + 1 * unit, width * 0.28, colors[(i + 1) % 4]);
		bar(chat + 16 * unit, top + 9 * unit, (width - 16 * unit) * 0.9, text);
		bar(
			chat + 16 * unit,
			top + 16 * unit,
			(width - 16 * unit) * (0.4 + 0.15 * i),
			text);
	}
	p.setBrush(c.field);
	p.drawRoundedRect(
		QRectF(chat, view.bottom() - 21 * unit, width, 14 * unit),
		4 * unit,
		4 * unit);
}

// Four circles with the themes of nanoCord.
void AddCordThemes(not_null<Ui::VerticalLayout*> container) {
	const auto size = style::ConvertScale(44);
	const auto label = st::normalFont->height + style::ConvertScale(8);
	const auto row = container->add(
		object_ptr<Ui::RpWidget>(container),
		style::margins(0, style::ConvertScale(8), 0, style::ConvertScale(4)));
	row->resize(row->width(), size + label);
	const auto names = std::array{
		Text("Пепел", "Ash"),
		Text("Тёмная", "Dark"),
		Text("Оникс", "Onyx"),
		Text("Светлая", "Light"),
	};
	const auto order = std::array{
		CordTheme::Light,
		CordTheme::Ash,
		CordTheme::Dark,
		CordTheme::Onyx,
	};
	auto buttons = std::vector<Ui::AbstractButton*>();
	for (const auto theme : order) {
		const auto name = names[int(theme)];
		const auto button = Ui::CreateChild<Ui::AbstractButton>(row);
		button->setPointerCursor(true);
		button->setAccessibleName(name);
		button->setClickedCallback([=] { SetCordTheme(theme); });
		button->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(button);
			auto hq = PainterHighQualityEnabler(p);
			const auto unit = style::Scale() / 100.;
			const auto c = CordPalette(theme);
			const auto circle = QRectF(
				(button->width() - size) / 2. + 3 * unit,
				3 * unit,
				size - 6 * unit,
				size - 6 * unit);
			const auto chosen = (CurrentCordTheme() == theme);
			auto path = QPainterPath();
			path.addEllipse(circle);
			p.fillPath(path, c.chat);
			p.save();
			p.setClipPath(path);
			p.fillRect(
				QRectF(
					circle.x(),
					circle.y(),
					circle.width() * 0.4,
					circle.height()),
				c.lowest);
			p.restore();
			p.setBrush(Qt::NoBrush);
			p.setPen(QPen(
				chosen ? c.accent : QColor(0x97, 0x97, 0x9f, 110),
				(chosen ? 2.5 : 1.) * unit));
			p.drawEllipse(circle);
			p.setPen(chosen ? st::windowBoldFg : st::windowSubTextFg);
			p.setFont(st::normalFont);
			p.drawText(
				QRectF(0, size, button->width(), label),
				Qt::AlignCenter,
				name);
		}, button->lifetime());
		button->show();
		buttons.push_back(button);
	}
	style::PaletteChanged() | rpl::on_next([=] {
		for (const auto button : buttons) {
			button->update();
		}
	}, row->lifetime());
	row->widthValue() | rpl::on_next([=](int width) {
		const auto one = std::min(
			style::ConvertScale(92),
			width / int(buttons.size()));
		auto left = (width - one * int(buttons.size())) / 2;
		for (const auto button : buttons) {
			button->setGeometry(left, 0, one, size + label);
			left += one;
		}
	}, row->lifetime());
}

// Three small living windows, a click switches the whole app.
void AddDesigns(
		not_null<Ui::VerticalLayout*> container,
		not_null<Window::SessionController*> controller) {
	struct State {
		std::array<QImage, 2> walls;
		Glass::LensMotion lens;
		Ui::Animations::Basic animation;
		crl::time last = 0;
		crl::time nextMove = 0;
		int tab = 2;
		int width = 0;
	};
	const auto label = st::semiboldFont->height + style::ConvertScale(16);
	const auto height = style::ConvertScale(150) + label;
	const auto row = container->add(
		object_ptr<Ui::RpWidget>(container),
		style::margins(0, style::ConvertScale(12), 0, 0));
	row->resize(row->width(), height);
	const auto state = row->lifetime().make_state<State>();
	auto cards = std::array<Ui::AbstractButton*, 3>();
	const auto invalidate = [=] {
		state->walls = {};
		row->update();
	};
	rpl::merge(
		style::PaletteChanged(),
		GlassModeChanges() | rpl::to_empty
	) | rpl::on_next(invalidate, row->lifetime());

	for (auto index = 0; index != 3; ++index) {
		const auto design = Design(index);
		const auto glass = (design == Design::Glass);
		const auto name = glass
			? u"Liquid Glass"_q
			: (design == Design::Cord)
			? u"nanoCord"_q
			: u"Material You"_q;
		const auto card = Ui::CreateChild<Ui::AbstractButton>(row);
		cards[index] = card;
		card->setPointerCursor(true);
		card->setAccessibleName(name);
		card->setClickedCallback([=] {
			Glass::SwitchDesign(controller, design);
		});
		card->paintRequest() | rpl::on_next([=] {
			const auto unit = style::Scale() / 100.;
			const auto ratio = style::DevicePixelRatio();
			const auto view = QRectF(
				3,
				3,
				card->width() - 6,
				card->height() - label - 6);
			const auto accent = st::windowBgActive->c;
			auto gray = st::windowSubTextFg->c;
			gray.setAlphaF(0.45);
			const auto finish = [&](const QImage &scene) {
				auto p = QPainter(card);
				auto hq = PainterHighQualityEnabler(p);
				const auto radius = 14 * unit;
				auto path = QPainterPath();
				path.addRoundedRect(view, radius, radius);
				auto brush = QBrush(scene);
				brush.setTransform(
					QTransform::fromScale(1. / ratio, 1. / ratio));
				p.fillPath(path, brush);
				const auto chosen = (CurrentDesign() == design);
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(
					chosen ? accent : gray,
					(chosen ? 2.5 : 1.) * unit));
				p.drawRoundedRect(view, radius, radius);
				p.setPen(chosen ? accent : st::windowFg->c);
				p.setFont(st::semiboldFont);
				p.drawText(
					QRectF(0, card->height() - label, card->width(), label),
					Qt::AlignCenter,
					name);
			};
			if (design == Design::Cord) {
				auto scene = QImage(
					card->size() * ratio,
					QImage::Format_ARGB32_Premultiplied);
				scene.setDevicePixelRatio(ratio);
				scene.fill(Qt::transparent);
				{
					auto q = QPainter(&scene);
					PaintCordCard(
						q,
						view,
						state->lens.rect().center().x()
							/ std::max(state->width, 1));
				}
				finish(scene);
				return;
			}
			const auto dark = st::windowBg->c.lightness() < 128;
			auto &wall = state->walls[index];
			if (wall.isNull()) {
				wall = QImage(
					card->size() * ratio,
					QImage::Format_ARGB32_Premultiplied);
				wall.setDevicePixelRatio(ratio);
				wall.fill(st::windowBg->c);
				auto q = QPainter(&wall);
				q.setRenderHint(QPainter::SmoothPixmapTransform);
				const auto image = DesignWallpaper(glass, dark);
				const auto k = std::min(
					image.width() / view.width(),
					image.height() / view.height());
				const auto part = QSizeF(view.width() * k, view.height() * k);
				q.drawImage(
					view,
					image,
					QRectF(QPointF(
						(image.width() - part.width()) / 2.,
						(image.height() - part.height()) / 2.), part));
			}
			const auto surface = glass
				? (dark ? QColor(0x1c, 0x24, 0x2d) : QColor(0xf7, 0xf9, 0xfb))
				: st::windowBg->c;

			// everything that lies below the glass
			auto scene = wall;
			{
				auto q = QPainter(&scene);
				auto hq = PainterHighQualityEnabler(q);
				q.setPen(Qt::NoPen);
				const auto list = glass
					? QRectF(
						view.x() + 5 * unit,
						view.y() + 5 * unit,
						view.width() * 0.44,
						view.height() - 10 * unit)
					: QRectF(
						view.x(),
						view.y(),
						view.width() * 0.5,
						view.height());
				q.setBrush(surface);
				q.drawRoundedRect(
					list,
					glass ? 10 * unit : 0.,
					glass ? 10 * unit : 0.);
				const auto rail = glass ? 0. : 20 * unit;
				auto y = list.y() + 24 * unit;
				if (glass) {
					const auto lights = std::array{
						QColor(0xff, 0x4b, 0x5a),
						QColor(0xff, 0xbd, 0x03),
						QColor(0x06, 0xc8, 0x44),
					};
					for (auto i = 0; i != 3; ++i) {
						q.setBrush(lights[i]);
						q.drawEllipse(
							QPointF(
								list.x() + (9 + i * 7) * unit,
								list.y() + 9 * unit),
							2.4 * unit,
							2.4 * unit);
					}
				} else {
					q.setBrush(gray);
					for (auto i = 0; i != 4; ++i) {
						q.drawEllipse(
							QPointF(
								list.x() + rail / 2.,
								list.y() + (24 + i * 22) * unit),
							3.4 * unit,
							3.4 * unit);
					}
				}
				for (auto i = 0; i != 4; ++i, y += 21 * unit) {
					const auto line = QRectF(
						list.x() + rail + 4 * unit,
						y,
						list.width() - rail - 8 * unit,
						19 * unit);
					if (i == 1) {
						auto tonal = accent;
						tonal.setAlphaF(glass ? 0.95 : 0.24);
						q.setBrush(tonal);
						q.drawRoundedRect(
							line,
							(glass ? 5 : 9.5) * unit,
							(glass ? 5 : 9.5) * unit);
					}
					q.setBrush(QColor::fromHsl(
						(std::max(accent.hslHue(), 0) + i * 50) % 360,
						140,
						150));
					q.drawEllipse(
						QPointF(line.x() + 9.5 * unit, line.center().y()),
						6 * unit,
						6 * unit);
					q.setBrush((glass && i == 1)
						? QColor(255, 255, 255, 200)
						: gray);
					q.drawRoundedRect(
						QRectF(
							line.x() + 20 * unit,
							line.center().y() - 4 * unit,
							(line.width() - 26 * unit) * (0.5 + 0.12 * (i % 3)),
							3 * unit),
						1.5 * unit,
						1.5 * unit);
					q.drawRoundedRect(
						QRectF(
							line.x() + 20 * unit,
							line.center().y() + 2 * unit,
							(line.width() - 26 * unit) * 0.85,
							2.4 * unit),
						1.2 * unit,
						1.2 * unit);
				}
				const auto chat = QRectF(
					list.right() + 6 * unit,
					view.y() + 6 * unit,
					view.right() - list.right() - 12 * unit,
					view.height() - 12 * unit);
				for (auto i = 0; i != 4; ++i) {
					const auto out = (i % 2) == 1;
					const auto w = chat.width() * (0.72 - 0.08 * i);
					q.setBrush(out ? accent : surface);
					q.drawRoundedRect(
						QRectF(
							out ? (chat.right() - w) : chat.x(),
							chat.y() + (14 + i * 27) * unit,
							w,
							22 * unit),
						8 * unit,
						8 * unit);
				}
				if (!glass) {
					q.setBrush(surface);
					q.drawRect(QRectF(
						list.right(),
						view.y(),
						view.right() - list.right(),
						17 * unit));
					q.drawRoundedRect(
						QRectF(
							chat.x(),
							view.bottom() - 21 * unit,
							chat.width(),
							15 * unit),
						7.5 * unit,
						7.5 * unit);
					auto tonal = accent;
					tonal.setAlphaF(0.32);
					q.setBrush(surface);
					const auto fab = QRectF(
						list.right() - 26 * unit,
						view.bottom() - 26 * unit,
						20 * unit,
						20 * unit);
					q.drawRoundedRect(fab, 6 * unit, 6 * unit);
					q.setBrush(tonal);
					q.drawRoundedRect(fab, 6 * unit, 6 * unit);
					// the pill of the rail
					const auto at = state->lens.rect().center().x()
						/ std::max(state->width, 1);
					q.drawRoundedRect(
						QRectF(
							list.x() + 2 * unit,
							list.y() + (15.5 + std::clamp(at, 0., 1.) * 66) * unit,
							rail - 4 * unit,
							17 * unit),
						7 * unit,
						7 * unit);
				} else {
					const auto part = list.width() / 4.;
					for (auto i = 0; i != 4; ++i) {
						q.setBrush(i == state->tab ? accent : gray);
						q.drawEllipse(
							QPointF(
								list.x() + part * (i + 0.5),
								list.bottom() - 12 * unit),
							4.6 * unit,
							4.6 * unit);
					}
				}
			}
			if (glass) {
				const auto listLeft = view.x() + 5 * unit;
				const auto listWidth = view.width() * 0.44;
				const auto chatLeft = listLeft + listWidth + 6 * unit;
				const auto chatRight = view.right() - 6 * unit;
				auto q = QPainter(&scene);
				auto material = Glass::BarMaterial();
				material.band = 6 * unit;
				material.shift = 9 * unit;
				material.blur = 1.5;
				Glass::PaintGlass(q, scene.copy(), {
					QRectF(
						chatLeft,
						view.y() + 7 * unit,
						chatRight - chatLeft - 21 * unit,
						16 * unit),
					QRectF(
						chatRight - 16 * unit,
						view.y() + 7 * unit,
						16 * unit,
						16 * unit),
					QRectF(
						chatLeft,
						view.bottom() - 23 * unit,
						chatRight - chatLeft - 21 * unit,
						16 * unit),
					QRectF(
						chatRight - 16 * unit,
						view.bottom() - 23 * unit,
						16 * unit,
						16 * unit),
				}, material);
				const auto lens = state->lens.rect();
				const auto lift = state->lens.lifted();
				auto drop = Glass::Material();
				drop.blur = 0.;
				drop.band = 6 * unit;
				drop.shift = 8 * unit * lift;
				drop.magnify = 1. + 0.15 * lift;
				drop.dispersion = 0.08 * lift;
				drop.saturation = 1.;
				drop.rim = 0.5 + 0.4 * lift;
				drop.tint = dark
					? QColor(255, 255, 255, 26)
					: QColor(20, 40, 70, 18);
				const auto k = listWidth / std::max(state->width, 1);
				Glass::PaintGlass(q, scene.copy(), { QRectF(
					listLeft + lens.center().x() * k - 11 * unit,
					view.bottom() - (17 + 9) * unit,
					lens.width() * 22 * unit / 66.,
					18 * unit) }, drop);
			}

			finish(scene);
		}, card->lifetime());
		card->show();
	}

	row->widthValue() | rpl::on_next([=](int width) {
		const auto padding = st::boxRowPadding.left();
		const auto gap = style::ConvertScale(12);
		const auto one = std::min(
			(width - 2 * padding - 2 * gap) / 3,
			style::ConvertScale(230));
		if (one <= 0) {
			return;
		}
		auto left = (width - 3 * one - 2 * gap) / 2;
		for (const auto card : cards) {
			card->setGeometry(left, 0, one, height);
			left += one + gap;
		}
		invalidate();
	}, row->lifetime());

	// the lens walks along the tabs, like somebody uses the app
	const auto place = [](int tab) {
		return QRectF(tab * 80 + 7, 5, 66, 42);
	};
	state->width = 320;
	state->lens.jump(place(state->tab));
	state->animation.init([=](crl::time now) {
		if (now >= state->nextMove) {
			state->nextMove = now + 2200;
			state->tab = (state->tab + 1) % 4;
			state->lens.moveTo(place(state->tab));
		}
		const auto passed = state->last ? (now - state->last) : crl::time(8);
		state->last = now;
		if (state->lens.step(passed / 1000.)) {
			for (const auto card : cards) {
				card->update();
			}
		}
		return true;
	});
	row->shownValue() | rpl::on_next([=](bool shown) {
		if (shown) {
			state->last = 0;
			state->nextMove = crl::now() + 1200;
			state->animation.start();
		} else {
			state->animation.stop();
		}
	}, row->lifetime());
}

SettingsSection::SettingsSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	setupContent();
}

rpl::producer<QString> SettingsSection::title() {
	return rpl::single(Text("Настройки nanoGram", "nanoGram settings"));
}

void SettingsSection::setupContent() {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);

	// some options mean nothing for other designs
	const auto addTo = [](
			not_null<Ui::VerticalLayout*> parent,
			base::flat_set<Design> designs) {
		const auto wrap = parent->add(
			object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
				parent,
				object_ptr<Ui::VerticalLayout>(parent)));
		const auto refresh = [=](anim::type animated) {
			wrap->toggle(designs.contains(CurrentDesign()), animated);
		};
		refresh(anim::type::instant);
		GlassModeChanges() | rpl::on_next([=] {
			refresh(anim::type::normal);
		}, wrap->lifetime());
		return wrap->entity();
	};
	const auto addFor = [=](base::flat_set<Design> designs) {
		return addTo(content, std::move(designs));
	};
	const auto addMaterialOnly = [=] {
		return addFor({ Design::Material });
	};

	AddLogo(content, [=] { showOther(WaffleSection::Id()); });
	AddDesigns(content, controller());
	AddCordThemes(addFor({ Design::Cord }));
	{
		const auto restart = ::Settings::AddButtonWithIcon(
			content,
			rpl::single(Text("Перезапустить nanoGram", "Restart nanoGram")),
			st::settingsButtonActive);
		restart->setClickedCallback([] { Core::Restart(); });
	}
	Ui::AddDivider(content);

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Оформление", "Appearance")));
	AddDarkTheme(content, controller());
	const auto accents = addFor({ Design::Material, Design::Glass });
	Ui::AddSkip(accents);
	Ui::AddSubsectionTitle(
		accents,
		rpl::single(Text("Акцент", "Accent")));
	AddAccents(accents);
	AddToggle(
		accents,
		Text("Обои под цвет акцента", "Wallpaper for the accent"),
		AccentWallpapers(),
		[](bool enabled) { SetAccentWallpapers(enabled); });
	{
		const auto material = addMaterialOnly();
		AddToggle(
			material,
			Text("Цвета из обоев (Material You)", "Colors from wallpaper (Material You)"),
			DynamicColor(),
			[](bool enabled) { SetDynamicColor(enabled); });
		Ui::AddSkip(material);
		Ui::AddSubsectionTitle(
			material,
			rpl::single(Text("Форма аватарок", "Profile photo shape")));
		AddShapes(material);
		AddToggle(
			material,
			Text("Группы и каналы в форме печенья", "Cookie shape for groups and channels"),
			CookieGroups(),
			[](bool enabled) { SetCookieGroups(enabled); });
	}
	Ui::AddSkip(content);
	AddIconPicker(content);

	// there are no bubbles at all in the nanoCord design
	const auto bubbles = addFor({ Design::Material, Design::Glass });
	Ui::AddSkip(bubbles);
	Ui::AddSubsectionTitle(
		bubbles,
		rpl::single(Text("Переписка", "Chat")));
	AddChoice(
		bubbles,
		Text("Стиль переписки", "Chat style"),
		{ Text("Телефон", "Phone"), Text("Концепт", "Concept") },
		int(CurrentChatStyle()),
		[](int index) { SetChatStyle(ChatStyle(index)); });
	{
		const auto material = addTo(bubbles, { Design::Material });
		AddToggle(
			material,
			Text("Панель навигации слева", "Navigation side bar"),
			NavigationRail(),
			[](bool enabled) { SetNavigationRail(enabled); });
	}
	Ui::AddSkip(bubbles);
	Ui::AddDividerText(bubbles, rpl::single(Text(
		"Концепт: круглые пузыри без хвостиков и теней и поле ввода-пилюля. "
		"Телефон: как в Telegram на телефоне. Стиль и панель применятся после перезапуска.",
		"Concept: round bubbles without tails and shadows, a pill shaped field. "
		"Phone: like Telegram on phones. Applies after a restart.")));
	Ui::AddSkip(bubbles);
	Ui::AddSubsectionTitle(
		bubbles,
		rpl::single(Text("Пузыри сообщений", "Message bubbles")));
	AddBubbles(bubbles);
	Ui::AddSkip(bubbles);
	Ui::AddDividerText(bubbles, rpl::single(Text(
		"Скругление и хвостики применятся после перезапуска.",
		"Corners and tails apply after a restart.")));

	Ui::AddSkip(content);
	AddAnimations(content);
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Плавные анимации идут медленнее обычных.",
		"Smooth animations are slower than the default ones.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Рингтон звонка", "Call ringtone")));
	AddRingtones(content, controller());
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Играет, когда звонят тебе. Рингтон nanoGram собран из нот трека "
		"«Последний снег». Свой файл: до 10 МБ.",
		"Plays when someone calls you. The nanoGram ringtone is made from the "
		"notes of the track \"Last Snow\". Own file: up to 10 MB.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Режим стримера", "Streamer mode")));
	const auto session = &controller()->session();
	AddToggle(
		content,
		Text("Режим стримера", "Streamer mode"),
		StreamerMode(),
		[=](bool enabled) { SetStreamerMode(enabled, session); });
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Для записи экрана и стримов: прячет текст сообщений в списке чатов, "
		"имена и текст в уведомлениях и твой номер телефона. "
		"Открытые чаты он не прячет.",
		"For screen recording: hides message previews in the chat list, "
		"names and texts in notifications and your phone number. "
		"Opened chats stay visible.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Приватность в один клик", "One-click privacy")));
	AddPrivacy(content, &controller()->session());
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Это настоящие настройки Telegram, они меняются на всех устройствах. "
		"Если скрыть время захода от всех, ты тоже не увидишь его у других.",
		"These are real Telegram settings, they change on all devices. "
		"If you hide your last seen time, you won't see it for others.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Функции", "Features")));
	AddOption(
		content,
		Text("Секунды во времени сообщений", "Seconds in message time"),
		Option::MessageSeconds);
	AddOption(
		content,
		Text("ID в профиле", "ID in profiles"),
		Option::ProfileId);
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Открой чат или профиль заново, чтобы увидеть изменения. "
		"В уже загруженных сообщениях они появятся после перезапуска.",
		"Reopen a chat or profile to see the changes. "
		"Loaded messages will update after a restart.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(content, rpl::single(u"nanoHack"_q));
	AddOption(
		content,
		Text("Сохранять удалённые сообщения", "Keep deleted messages"),
		Option::KeepDeleted);
	AddOption(
		content,
		Text("Сохранять историю изменений", "Keep edit history"),
		Option::KeepEdits);
	Ui::AddSkip(content);
	Ui::AddDividerText(content, rpl::single(Text(
		"Удалённые собеседником сообщения остаются в чате с пометкой "
		"«удалено», а у изменённых в меню появляется «История изменений». "
		"Всё хранится только до закрытия nanoGram и только у тебя.",
		"Messages deleted by others stay in the chat marked \"deleted\", "
		"edited ones get \"Edit history\" in the menu. "
		"Kept only until nanoGram is closed and only on this device.")));

	Ui::AddSkip(content);
	Ui::AddSubsectionTitle(
		content,
		rpl::single(Text("Плагины", "Plugins")));
	AddPluginsButton(content, showOtherMethod());
	Ui::AddSkip(content);

	Ui::ResizeFitChild(this, content);
}

WaffleSection::WaffleSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller) {
	const auto content = Ui::CreateChild<Ui::RpWidget>(this);
	content->resize(width(), style::ConvertScale(560));
	content->paintRequest(
	) | rpl::on_next([=] {
		auto p = QPainter(content);
		auto hq = PainterHighQualityEnabler(p);
		const auto side = std::min(
			content->width() - style::ConvertScale(80),
			style::ConvertScale(400));
		const auto left = (content->width() - side) / 2.;
		const auto top = style::ConvertScale(36);
		const auto rect = QRectF(left, top, side, side);
		const auto radius = side * 0.12;

		// a huge waffle
		auto shadow = QColor(0x7a, 0x4a, 0x10, 60);
		p.setPen(Qt::NoPen);
		p.setBrush(shadow);
		p.drawRoundedRect(rect.translated(0, side * 0.04), radius, radius);
		auto gradient = QLinearGradient(rect.topLeft(), rect.bottomRight());
		gradient.setColorAt(0., QColor(0xf6, 0xc9, 0x6a));
		gradient.setColorAt(1., QColor(0xd8, 0x93, 0x34));
		p.setBrush(gradient);
		p.drawRoundedRect(rect, radius, radius);

		constexpr auto kCells = 5;
		const auto border = side * 0.07;
		const auto gap = side * 0.05;
		const auto cell = (side - 2 * border - (kCells - 1) * gap) / kCells;
		for (auto row = 0; row != kCells; ++row) {
			for (auto column = 0; column != kCells; ++column) {
				const auto pit = QRectF(
					left + border + column * (cell + gap),
					top + border + row * (cell + gap),
					cell,
					cell);
				auto inner = QLinearGradient(pit.topLeft(), pit.bottomLeft());
				inner.setColorAt(0., QColor(0xb0, 0x6c, 0x1c));
				inner.setColorAt(1., QColor(0xd9, 0x9a, 0x3e));
				p.setBrush(inner);
				p.drawRoundedRect(pit, cell * 0.22, cell * 0.22);
			}
		}

		auto font = st::semiboldFont->f;
		font.setPixelSize(style::ConvertScale(44));
		p.setFont(font);
		p.setPen(st::windowBoldFg);
		p.drawText(
			QRectF(0, top + side + style::ConvertScale(30), content->width(), style::ConvertScale(70)),
			Qt::AlignCenter,
			QString::fromUtf8("фривафлЭ"));
	}, content->lifetime());
	widthValue(
	) | rpl::on_next([=](int width) {
		content->resize(width, content->height());
	}, content->lifetime());
	Ui::ResizeFitChild(this, content);
}

rpl::producer<QString> WaffleSection::title() {
	return rpl::single(QString::fromUtf8("Вафельность"));
}

} // namespace

::Settings::Type SettingsId() {
	return SettingsSection::Id();
}

} // namespace Nano
