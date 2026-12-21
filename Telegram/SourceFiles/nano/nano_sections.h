/*
nanoGram: Material 3 list-detail sections. Contacts and calls open on the
right like a chat instead of a box over a dimmed window.
*/
#pragma once

namespace Window {
class SessionController;
} // namespace Window

namespace Nano {

void ShowContactsSection(not_null<Window::SessionController*> controller);
void ShowCallsSection(not_null<Window::SessionController*> controller);

} // namespace Nano
