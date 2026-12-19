/*
This file is part of nanoGram, an unofficial Telegram Desktop fork.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class PeerData;

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Nano {

// Badges are given out on nano.idelta.xyz and fetched from
// https://nano.idelta.xyz/badges.json, keyed by the Bot API style peer id.
// A badge is an emoji or an uploaded image.
struct Badge {
	QString id;
	QString emoji;
	QString image;
	QString title;
	QString description;
};

void StartBadges();

// Shows a small "Loading badges" window with a skip button and waits
// until the badge list and images are loaded, skipped or timed out.
void RunBadgesSplash();

[[nodiscard]] std::vector<Badge> BadgesFor(not_null<PeerData*> peer);

// "🛠 Developer · Tester" or empty, follows badge list updates.
[[nodiscard]] rpl::producer<TextWithEntities> BadgeTitlesValue(
	not_null<PeerData*> peer);

// A row of badge pictures of the given height, zero width without badges.
[[nodiscard]] not_null<Ui::RpWidget*> CreateBadgesRow(
	not_null<QWidget*> parent,
	not_null<PeerData*> peer,
	int size);

} // namespace Nano
