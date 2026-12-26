/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Main {
class Session;
} // namespace Main

namespace Window {
class Controller;
} // namespace Window

namespace Nano {

enum class UserpicShape {
	Circle,
	Squircle,
	Flower,
	Drop,
};

inline constexpr auto kUserpicShapesCount = 4;

[[nodiscard]] UserpicShape CurrentUserpicShape();
void SetUserpicShape(UserpicShape shape);

[[nodiscard]] QPainterPath UserpicShapePath(QRectF rect, UserpicShape shape);
[[nodiscard]] QPainterPath UserpicShapePath(QRectF rect);

// Masks a square image with the chosen shape.
[[nodiscard]] QImage ApplyUserpicShape(QImage image);

// Material 3 "cookie" shape for groups and channels.
[[nodiscard]] bool CookieGroups();
void SetCookieGroups(bool enabled);
[[nodiscard]] QImage ApplyCookieShape(QImage image);

// Material You: the accent follows the chat wallpaper.
[[nodiscard]] bool DynamicColor();
void SetDynamicColor(bool enabled);
void ApplyDynamicColor();

[[nodiscard]] std::vector<QColor> MaterialAccents();
[[nodiscard]] QColor CurrentAccent();
void SetAccent(const QColor &color);

void ToggleDarkTheme(not_null<Window::Controller*> window);

// Bubbles: radius 0 means the default one, applied after a restart.
[[nodiscard]] std::vector<int> BubbleRadii();
[[nodiscard]] int BubbleRadius();
void SetBubbleRadius(int radius);
[[nodiscard]] bool BubbleTails();
void SetBubbleTails(bool enabled);
[[nodiscard]] bool BubbleShadow();
void SetBubbleShadow(bool enabled);

// The sound of an incoming call. Own: a copy of the file of the user.
enum class Ringtone {
	Default,
	Nano,
	Own,
};
[[nodiscard]] Ringtone CurrentRingtone();
void SetRingtone(Ringtone value);
[[nodiscard]] QString RingtonePath(); // Empty for the default one.
[[nodiscard]] QString OwnRingtoneName(); // Empty if there is no file.
bool SetOwnRingtone(const QString &path);

// Hides chat previews, notification texts and the phone number.
[[nodiscard]] bool StreamerMode();
void SetStreamerMode(bool enabled, not_null<Main::Session*> session);

// Phone: like Telegram on phones. Concept: like the nanoGram concept,
// round bubbles without tails and shadows, a pill shaped message field.
enum class ChatStyle {
	Phone,
	Concept,
};
[[nodiscard]] ChatStyle CurrentChatStyle();
void SetChatStyle(ChatStyle style);

// Chats, Contacts, Calls, Saved and Settings in the side bar.
[[nodiscard]] bool NavigationRail();
void SetNavigationRail(bool enabled);

// Liquid Glass: a floating chat list and glass capsules like on macOS.
// Otherwise the whole app is painted in Material You tones.
[[nodiscard]] bool GlassMode();
[[nodiscard]] rpl::producer<bool> GlassModeChanges();

// nanoCord: flat rows of messages and calm gray surfaces.
enum class Design {
	Material,
	Glass,
	Cord,
};
[[nodiscard]] Design CurrentDesign();
[[nodiscard]] bool CordMode();
void SetDesign(Design design); // GlassModeChanges() fires on every change.

enum class CordTheme {
	Ash,
	Dark,
	Onyx,
	Light, // The day mode, the others are for the night mode.
};
inline constexpr auto kCordThemesCount = 4;
struct CordColors {
	QColor lowest; // servers
	QColor lower; // channels
	QColor chat;
	QColor highest; // menus
	QColor field;
	QColor text;
	QColor strong;
	QColor subtle;
	QColor muted;
	QColor link;
	QColor online;
	QColor danger;
	QColor accent;
};
[[nodiscard]] CordTheme CurrentCordTheme();
[[nodiscard]] CordColors CordPalette(CordTheme theme);
[[nodiscard]] CordColors CordPalette();
void SetCordTheme(CordTheme theme);
[[nodiscard]] QImage DesignWallpaper(bool glass, bool dark);

// The default wallpaper follows the accent color.
[[nodiscard]] std::vector<QColor> WallpaperColors();
void RefreshDefaultWallpaper();

// Material 3 wallpapers made for every accent, light and dark.
[[nodiscard]] bool AccentWallpapers();
void SetAccentWallpapers(bool enabled);
void ApplyAccentWallpaper();

// Incoming bubbles in a light tone of the accent, called after a palette change.
void AdjustIncomingBubbles();

// Switches the theme under a fading snapshot of the window.
void ToggleDarkThemeSmooth(not_null<Window::Controller*> window);

// The sizes of nanoCord, called when the styles are ready.
void StartCordMetrics();

// Subscriptions that live for the whole app, called once on start.
void StartAppearance();

// Local notes about people and chats, nobody else sees them.
[[nodiscard]] QString Note(uint64 peerId);
void SetNote(uint64 peerId, const QString &text);

enum class AnimationMode {
	Normal,
	Smooth,
	ExtraSmooth,
	Off,
};
inline constexpr auto kAnimationModesCount = 4;
[[nodiscard]] AnimationMode CurrentAnimationMode();
void SetAnimationMode(AnimationMode mode);
void ApplyAnimationMode();

} // namespace Nano
