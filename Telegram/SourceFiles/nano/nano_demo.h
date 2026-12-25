/*
This file is part of nanoGram,
an unofficial fork of Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Main {
class Account;
} // namespace Main

namespace Nano {

// For screenshots and checks: a made up account from the file in
// NANOGRAM_DEMO, it never talks to the servers.
void StartDemo(not_null<Main::Account*> account);

} // namespace Nano
