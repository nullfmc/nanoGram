/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "nano/nano_glass_render.h"

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Nano {
enum class Design;
} // namespace Nano

namespace Nano::Glass {

// Bars and capsules over the chat.
[[nodiscard]] Material BarMaterial();

// One wallpaper for the whole window: p is in the coordinates of the widget.
void PaintWallpaper(
	QPainter &p,
	not_null<Window::SessionController*> controller,
	not_null<QWidget*> widget,
	QRect area);

// A host knows what lies behind its bars (messages scrolled out of view).
// The callback paints it to an image that covers the area of the host.
void RegisterHost(
	not_null<Ui::RpWidget*> host,
	not_null<Window::SessionController*> controller,
	Fn<void(QImage &image, QRect area)> paint);
[[nodiscard]] QImage Backdrop(not_null<QWidget*> widget, QRect area);
[[nodiscard]] QImage Backdrop(
	not_null<Window::SessionController*> controller,
	not_null<QWidget*> widget,
	QRect area);

// Shapes are in the coordinates of the backdrop, p starts at its corner.
void PaintGlass(
	QPainter &p,
	const QImage &backdrop,
	const std::vector<QRectF> &shapes,
	const Material &material);

// A capsule across the area, for the buttons below the chat.
void PaintBar(
	QPainter &p,
	not_null<Window::SessionController*> controller,
	not_null<QWidget*> widget,
	QRect area);

// Pages: the blurred wallpaper of the window under milky glass.
bool PaintFrosted(QPainter &p, not_null<QWidget*> widget, QRect area);
bool PaintFrostedBar(QPainter &p, not_null<QWidget*> widget, QRect area);

[[nodiscard]] int HeaderHeight();
[[nodiscard]] int TabBarHeight();
[[nodiscard]] int CardMargin();
[[nodiscard]] int CardRadius();

[[nodiscard]] not_null<Ui::RpWidget*> CreateHeader(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller,
	Fn<void()> compose);
[[nodiscard]] not_null<Ui::RpWidget*> CreateTabBar(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller);

// The wallpaper around the rounded card of the chat list.
[[nodiscard]] not_null<Ui::RpWidget*> CreateCardFrame(
	not_null<QWidget*> parent,
	not_null<Window::SessionController*> controller);

// Loading: iOS petals with the glass, a Material 3 shape otherwise.
void PaintSpinner(
	QPainter &p,
	QPointF center,
	double size,
	QColor color,
	crl::time now,
	bool glass);
[[nodiscard]] QRect LoadingRect(QRect inside);
void PaintLoading(
	QPainter &p,
	not_null<Window::SessionController*> controller,
	not_null<QWidget*> widget,
	QRect inside,
	crl::time since);

// Hides the change under a blurred window with a spinner on top.
void SwitchDesign(
	not_null<Window::SessionController*> controller,
	Design design);

} // namespace Nano::Glass
