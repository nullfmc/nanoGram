/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Ui {

// nanoGram: bars above the chat lie on glass. Paint returns false when the
// usual background is needed, skip is the free space at the sides.
struct NanoBarHook {
	Fn<bool(QWidget *bar)> paint;
	Fn<int()> skip;
	Fn<bool(QPainter &p, QWidget *button, QRect circle)> circle;
};
inline NanoBarHook NanoBar;

} // namespace Ui
