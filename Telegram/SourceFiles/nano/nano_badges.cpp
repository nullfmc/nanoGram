/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nano/nano_badges.h"

#include "nano/nano_options.h"
#include "base/timer.h"
#include "ui/emoji_config.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/widgets/buttons.h"
#include "settings.h"
#include "styles/palette.h"
#include "styles/style_basic.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Nano {
namespace {

constexpr auto kRefreshInterval = 3 * 60 * 60 * crl::time(1000);
constexpr auto kSplashTimeout = 15 * crl::time(1000);
constexpr auto kMaxJsonSize = 2 * 1024 * 1024;
constexpr auto kMaxImageSize = 512 * 1024;
constexpr auto kMaxBadgesShown = 8;

[[nodiscard]] QString BadgesUrl() {
	// NANOGRAM_BADGES_URL points a test build at a local copy of the site.
	const auto custom = qEnvironmentVariable("NANOGRAM_BADGES_URL");
	return custom.isEmpty()
		? u"https://nano.idelta.xyz/badges.json"_q
		: custom;
}

struct State {
	base::flat_map<QString, Badge> badges;
	base::flat_map<QString, std::vector<QString>> users;
	base::flat_map<QString, QImage> images; // by image url
	rpl::variable<int> version = 0;
	rpl::event_stream<> finished;
	bool done = false;
	int pending = 0;
	int total = 0;
	rpl::event_stream<> progress;
	std::unique_ptr<QNetworkAccessManager> manager;
	std::unique_ptr<base::Timer> timer;
};

[[nodiscard]] State &Data() {
	static auto result = State();
	return result;
}

[[nodiscard]] QString CachePath() {
	return cWorkingDir() + u"tdata/nanogram_badges.json"_q;
}

[[nodiscard]] QString ImagePath(const QString &url) {
	const auto hash = QCryptographicHash::hash(
		url.toUtf8(),
		QCryptographicHash::Sha1).toHex();
	return cWorkingDir()
		+ u"tdata/nanogram_badges/"_q
		+ QString::fromLatin1(hash);
}

[[nodiscard]] bool SafeImageUrl(const QString &url) {
	const auto base = QUrl(BadgesUrl());
	const auto checked = QUrl(url);
	return checked.isValid()
		&& (checked.scheme() == base.scheme())
		&& (checked.host() == base.host())
		&& (checked.port() == base.port());
}

void Finish() {
	auto &data = Data();
	data.done = true;
	data.version = data.version.current() + 1;
	data.finished.fire({});
}

bool Apply(const QByteArray &json) {
	auto error = QJsonParseError();
	const auto document = QJsonDocument::fromJson(json, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject()) {
		return false;
	}
	const auto root = document.object();
	auto badges = base::flat_map<QString, Badge>();
	const auto list = root.value(u"badges"_q).toObject();
	for (auto i = list.begin(); i != list.end(); ++i) {
		const auto object = i.value().toObject();
		auto badge = Badge{
			.id = i.key(),
			.emoji = object.value(u"emoji"_q).toString().left(16),
			.image = object.value(u"image"_q).toString().left(512),
			.title = object.value(u"title"_q).toString().left(64),
			.description = object.value(u"desc"_q).toString().left(256),
		};
		if (!SafeImageUrl(badge.image)) {
			badge.image = QString();
		}
		if (!badge.emoji.isEmpty() || !badge.image.isEmpty()) {
			const auto key = badge.id;
			badges.emplace(key, std::move(badge));
		}
	}
	auto users = base::flat_map<QString, std::vector<QString>>();
	const auto given = root.value(u"users"_q).toObject();
	for (auto i = given.begin(); i != given.end(); ++i) {
		auto ids = std::vector<QString>();
		for (const auto &id : i.value().toArray()) {
			const auto key = id.toString();
			if (badges.contains(key) && ids.size() < kMaxBadgesShown) {
				ids.push_back(key);
			}
		}
		if (!ids.empty()) {
			users.emplace(i.key(), std::move(ids));
		}
	}
	auto &data = Data();
	data.badges = std::move(badges);
	data.users = std::move(users);
	for (const auto &[id, badge] : data.badges) {
		if (!badge.image.isEmpty() && !data.images.contains(badge.image)) {
			auto file = QFile(ImagePath(badge.image));
			if (file.open(QIODevice::ReadOnly)) {
				auto image = QImage::fromData(file.read(kMaxImageSize));
				if (!image.isNull()) {
					data.images.emplace(badge.image, std::move(image));
				}
			}
		}
	}
	data.version = data.version.current() + 1;
	return true;
}

void ImageLoaded() {
	auto &data = Data();
	data.progress.fire({});
	if (--data.pending <= 0) {
		data.pending = 0;
		Finish();
	}
}

void FetchImages() {
	auto &data = Data();
	auto missing = std::vector<QString>();
	for (const auto &[id, badge] : data.badges) {
		if (!badge.image.isEmpty()
			&& !data.images.contains(badge.image)
			&& !ranges::contains(missing, badge.image)) {
			missing.push_back(badge.image);
		}
	}
	LOG(("nanoGram Badges: %1 badges, %2 images to load"
		).arg(data.badges.size()).arg(missing.size()));
	data.total = int(missing.size());
	data.pending = data.total;
	data.progress.fire({});
	if (missing.empty()) {
		Finish();
		return;
	}
	QDir().mkpath(cWorkingDir() + u"tdata/nanogram_badges"_q);
	for (const auto &url : missing) {
		auto request = QNetworkRequest(QUrl(url));
		request.setTransferTimeout(30000);
		const auto reply = data.manager->get(request);
		QObject::connect(reply, &QNetworkReply::finished, [=] {
			reply->deleteLater();
			if (reply->error() != QNetworkReply::NoError) {
				LOG(("nanoGram Badges: image %1 failed: %2"
					).arg(url, reply->errorString()));
			} else {
				const auto bytes = reply->read(kMaxImageSize);
				auto image = QImage::fromData(bytes);
				if (image.isNull()) {
					LOG(("nanoGram Badges: bad image %1, %2 bytes"
						).arg(url).arg(bytes.size()));
				}
				if (!image.isNull()) {
					auto file = QSaveFile(ImagePath(url));
					if (file.open(QIODevice::WriteOnly)) {
						file.write(bytes);
						file.commit();
					}
					Data().images[url] = std::move(image);
				}
			}
			ImageLoaded();
		});
	}
}

void Fetch() {
	auto &data = Data();
	if (!data.manager) {
		data.manager = std::make_unique<QNetworkAccessManager>();
	}
	auto request = QNetworkRequest(QUrl(BadgesUrl()));
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setTransferTimeout(15000);
	const auto reply = data.manager->get(request);
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError) {
			LOG(("nanoGram Badges: list failed: %1").arg(reply->errorString()));
			Finish();
			return;
		}
		const auto json = reply->read(kMaxJsonSize);
		if (Apply(json)) {
			auto file = QSaveFile(CachePath());
			if (file.open(QIODevice::WriteOnly)) {
				file.write(json);
				file.commit();
			}
			FetchImages();
		} else {
			Finish();
		}
	});
}

[[nodiscard]] QImage EmojiImage(const QString &text) {
	static auto cache = base::flat_map<QString, QImage>();
	if (const auto i = cache.find(text); i != end(cache)) {
		return i->second;
	}
	auto result = QImage();
	if (const auto emoji = Ui::Emoji::Find(text)) {
		const auto size = Ui::Emoji::GetSizeLarge();
		result = QImage(size, size, QImage::Format_ARGB32_Premultiplied);
		result.fill(Qt::transparent);
		{
			auto p = QPainter(&result);
			Ui::Emoji::Draw(p, emoji, size, 0, 0);
		}
	}
	cache.emplace(text, result);
	return result;
}

[[nodiscard]] QImage BadgeImage(const Badge &badge) {
	if (!badge.image.isEmpty()) {
		const auto &images = Data().images;
		if (const auto i = images.find(badge.image); i != end(images)) {
			return i->second;
		}
	}
	return badge.emoji.isEmpty() ? QImage() : EmojiImage(badge.emoji);
}

} // namespace

void StartBadges() {
	auto &data = Data();
	if (data.timer) {
		return;
	}
	auto file = QFile(CachePath());
	if (file.open(QIODevice::ReadOnly)) {
		Apply(file.read(kMaxJsonSize));
	}
	data.timer = std::make_unique<base::Timer>(Fetch);
	data.timer->callEach(kRefreshInterval);
	Fetch();
}

void RunBadgesSplash() {
	auto &data = Data();
	if (data.done
		|| cStartMinimized()
		|| cLaunchMode() == LaunchModeAutoStart) {
		return;
	}
	auto window = std::make_unique<Ui::RpWidget>();
	const auto raw = window.get();
	raw->setWindowFlags(Qt::FramelessWindowHint
		| Qt::WindowStaysOnTopHint
		| Qt::SplashScreen);
	raw->setAttribute(Qt::WA_TranslucentBackground);
	raw->setWindowTitle(u"nanoGram"_q);
	const auto width = style::ConvertScale(360);
	const auto height = style::ConvertScale(168);
	const auto padding = style::ConvertScale(24);
	raw->resize(width, height);

	auto elapsed = QElapsedTimer();
	elapsed.start();
	auto loop = QEventLoop();
	const auto quit = [&] { loop.quit(); };

	const auto skip = Ui::CreateChild<Ui::RoundButton>(
		raw,
		rpl::single(Text("Пропустить", "Skip")),
		st::defaultBoxButton);
	skip->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
	skip->moveToRight(
		padding - style::ConvertScale(12),
		height - padding + style::ConvertScale(4) - skip->height());
	skip->setClickedCallback(quit);

	raw->paintRequest() | rpl::on_next([=, &elapsed] {
		auto p = QPainter(raw);
		auto hq = PainterHighQualityEnabler(p);
		const auto radius = style::ConvertScale(28);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBg);
		p.drawRoundedRect(raw->rect(), radius, radius);

		auto title = st::boxTitleFont->f;
		p.setFont(title);
		p.setPen(st::windowFg);
		p.drawText(
			QRect(padding, padding, width - 2 * padding, title.pixelSize() * 2),
			Qt::AlignLeft | Qt::AlignTop,
			Text("Загрузка бейджей", "Loading badges"));

		const auto &state = Data();
		const auto status = state.total
			? (Text("Картинки: ", "Images: ")
				+ QString::number(state.total - state.pending)
				+ u" / "_q
				+ QString::number(state.total))
			: Text("Список с nano.idelta.xyz", "List from nano.idelta.xyz");
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		const auto statusTop = padding + style::ConvertScale(40);
		p.drawText(
			QRect(padding, statusTop, width - 2 * padding, st::normalFont->height),
			Qt::AlignLeft | Qt::AlignVCenter,
			status);

		// Material linear progress indicator: 4px track, rounded.
		const auto barTop = statusTop + st::normalFont->height + style::ConvertScale(14);
		const auto barHeight = style::ConvertScale(4);
		const auto barWidth = width - 2 * padding;
		const auto bar = QRectF(padding, barTop, barWidth, barHeight);
		auto track = st::windowBgActive->c;
		track.setAlphaF(0.24);
		p.setBrush(track);
		p.drawRoundedRect(bar, barHeight / 2., barHeight / 2.);
		p.setBrush(st::windowBgActive);
		if (state.total) {
			const auto part = (state.total - state.pending) / float64(state.total);
			p.drawRoundedRect(
				QRectF(bar.x(), bar.y(), std::max(barHeight * 1., bar.width() * part), barHeight),
				barHeight / 2.,
				barHeight / 2.);
		} else {
			const auto phase = (elapsed.elapsed() % 1400) / 1400.;
			const auto from = bar.x() + (bar.width() * 1.4 * phase) - bar.width() * 0.4;
			const auto segment = QRectF(from, bar.y(), bar.width() * 0.4, barHeight)
				.intersected(bar);
			if (!segment.isEmpty()) {
				p.drawRoundedRect(segment, barHeight / 2., barHeight / 2.);
			}
		}
	}, raw->lifetime());

	auto animation = base::Timer([=] { raw->update(); });
	animation.callEach(16);
	auto timeout = base::Timer(quit);
	timeout.callOnce(kSplashTimeout);

	auto lifetime = rpl::lifetime();
	data.finished.events() | rpl::on_next(quit, lifetime);

	if (const auto screen = QGuiApplication::primaryScreen()) {
		const auto geometry = screen->availableGeometry();
		raw->move(geometry.center() - QPoint(width / 2, height / 2));
	}
	raw->show();
	loop.exec();
	window = nullptr;
}

std::vector<Badge> BadgesFor(not_null<PeerData*> peer) {
	const auto &data = Data();
	const auto i = data.users.find(PeerIdText(peer));
	if (i == end(data.users)) {
		return {};
	}
	auto result = std::vector<Badge>();
	for (const auto &id : i->second) {
		const auto j = data.badges.find(id);
		if (j != end(data.badges)) {
			result.push_back(j->second);
		}
	}
	return result;
}

rpl::producer<TextWithEntities> BadgeTitlesValue(not_null<PeerData*> peer) {
	return Data().version.value() | rpl::map([=] {
		auto parts = QStringList();
		for (const auto &badge : BadgesFor(peer)) {
			const auto icon = badge.image.isEmpty() ? badge.emoji : QString();
			parts.push_back((icon + ' ' + badge.title).trimmed());
		}
		return TextWithEntities{ parts.join(u" · "_q) };
	});
}

not_null<Ui::RpWidget*> CreateBadgesRow(
		not_null<QWidget*> parent,
		not_null<PeerData*> peer,
		int size) {
	const auto result = Ui::CreateChild<Ui::RpWidget>(parent.get());
	const auto gap = style::ConvertScale(4);
	const auto badges = result->lifetime().make_state<std::vector<Badge>>();
	Data().version.value() | rpl::on_next([=] {
		*badges = BadgesFor(peer);
		const auto count = int(badges->size());
		result->resize(count ? (gap + count * (size + gap)) : 0, size);
		auto tooltip = QStringList();
		for (const auto &badge : *badges) {
			tooltip.push_back(badge.description.isEmpty()
				? badge.title
				: (badge.title + u" — "_q + badge.description));
		}
		result->setToolTip(tooltip.join('\n'));
		result->update();
	}, result->lifetime());
	result->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(result);
		auto hq = PainterHighQualityEnabler(p);
		auto x = gap;
		for (const auto &badge : *badges) {
			const auto image = BadgeImage(badge);
			if (!image.isNull()) {
				const auto fit = image.size().scaled(
					size,
					size,
					Qt::KeepAspectRatio);
				p.drawImage(
					QRect(
						x + (size - fit.width()) / 2,
						(size - fit.height()) / 2,
						fit.width(),
						fit.height()),
					image);
			}
			x += size + gap;
		}
	}, result->lifetime());
	result->show();
	return result;
}

} // namespace Nano
